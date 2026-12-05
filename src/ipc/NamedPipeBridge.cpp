#include "NamedPipeBridge.hpp"
#include "common/Logger.hpp"
#include "common/Version.hpp"
#include <algorithm>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>

namespace dope {

NamedPipeBridge::NamedPipeBridge(QObject* parent)
    : QObject(parent), server_(new QLocalServer(this)) {
    connect(server_, &QLocalServer::newConnection, this, &NamedPipeBridge::OnNewConnection);
}

NamedPipeBridge::~NamedPipeBridge() {
    StopListening();
}

bool NamedPipeBridge::StartListening(RequestCallback onDownloadTriggered) {
    onDownloadTriggered_ = std::move(onDownloadTriggered);

    // Remove any stale pipe if previous instance crashed
    QLocalServer::removeServer("dope_ipc");

    server_->setSocketOptions(QLocalServer::WorldAccessOption);

    if (!server_->listen("dope_ipc")) {
        DOPE_LOG_ERROR("BrowserBridge", "Failed to listen on named pipe 'dope_ipc': " + server_->errorString().toStdString());
        listening_ = false;
        return false;
    }

    listening_ = true;
    DOPE_LOG_INFO("BrowserBridge", "Windows Named Pipe listening on '" + server_->fullServerName().toStdString() + "' for Chromium Native Messaging.");
    return true;
}

void NamedPipeBridge::StopListening() {
    if (listening_ && server_) {
        server_->close();
        QLocalServer::removeServer("dope_ipc");
        listening_ = false;
        DOPE_LOG_INFO("BrowserBridge", "Browser bridge stopped listening.");
    }
}

bool NamedPipeBridge::IsConnected() const {
    return listening_ && server_->isListening();
}

void NamedPipeBridge::SetDialogCallback(DialogCallback callback) {
    onDialogRequested_ = std::move(callback);
}

void NamedPipeBridge::SetTorrentCallback(TorrentCallback callback) {
    onTorrentRequested_ = std::move(callback);
}

void NamedPipeBridge::SetShowMainCallback(ShowMainCallback callback) {
    onShowMainRequested_ = std::move(callback);
}

void NamedPipeBridge::OnNewConnection() {
    while (server_->hasPendingConnections()) {
        QLocalSocket* socket = server_->nextPendingConnection();
        connect(socket, &QLocalSocket::readyRead, this, [this, socket]() {
            OnClientReadyRead(socket);
        });
        connect(socket, &QLocalSocket::disconnected, socket, &QLocalSocket::deleteLater);
    }
}

void NamedPipeBridge::OnClientReadyRead(QLocalSocket* socket) {
    if (!socket) return;

    QByteArray buffer = socket->property("rx_buf").toByteArray();
    buffer.append(socket->readAll());

    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(buffer.trimmed(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        // Wait for remaining chunks if newline-delimited payload is still arriving.
        if (!buffer.contains('\n') && buffer.size() < 2 * 1024 * 1024) {
            socket->setProperty("rx_buf", buffer);
            return;
        }
        socket->setProperty("rx_buf", QByteArray());
        QJsonObject errResp;
        errResp["status"] = "error";
        errResp["message"] = "Invalid JSON";
        socket->write(QJsonDocument(errResp).toJson(QJsonDocument::Compact));
        socket->flush();
        return;
    }
    socket->setProperty("rx_buf", QByteArray());

    QJsonObject obj = doc.object();
    QString action = obj.value("action").toString();

    if (action == "ping") {
        QJsonObject resp;
        resp["status"] = "ok";
        resp["app"] = "DOPE";
        resp["version"] = DOPE_VERSION_STR;
        socket->write(QJsonDocument(resp).toJson(QJsonDocument::Compact));
        socket->flush();
        return;
    }

    if (action == "show_main") {
        if (onShowMainRequested_) {
            onShowMainRequested_();
        }
        QJsonObject resp;
        resp["status"] = "ok";
        resp["action"] = "shown";
        socket->write(QJsonDocument(resp).toJson(QJsonDocument::Compact));
        socket->flush();
        return;
    }

    if (action == "download") {
        QString urlStr = obj.value("url").toString().trimmed();
        qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        // Prune and deduplicate identical URLs arriving within 8 seconds
        for (auto it = recentDownloadUrls_.begin(); it != recentDownloadUrls_.end();) {
            if (nowMs - it.value() > 8000) it = recentDownloadUrls_.erase(it);
            else ++it;
        }
        if (!urlStr.isEmpty() && recentDownloadUrls_.contains(urlStr)) {
            QJsonObject resp;
            resp["status"] = "ok";
            resp["action"] = "deduplicated";
            resp["url"] = urlStr;
            socket->write(QJsonDocument(resp).toJson(QJsonDocument::Compact));
            socket->flush();
            return;
        }
        if (!urlStr.isEmpty()) {
            recentDownloadUrls_[urlStr] = nowMs;
        }

        BrowserDownloadRequest req;
        req.url = obj.value("url").toString().toStdString();
        req.masterUrl = obj.value("masterUrl").toString().toStdString();
        req.audioUrl = obj.value("audioUrl").toString().toStdString();
        req.referrer = obj.value("referer").toString().toStdString();
        req.cookies = obj.value("cookies").toString().toStdString();
        req.userAgent = obj.value("userAgent").toString().toStdString();
        req.suggestedFileName = obj.value("fileName").toString().toStdString();
        req.mediaFormat = obj.value("format").toString().toStdString();
        req.pageUrl = obj.value("pageUrl").toString().toStdString();
        req.quality = obj.value("quality").toString().toStdString();
        req.contentLength = static_cast<uint64_t>(std::max(0.0, obj.value("contentLength").toDouble(0.0)));
        req.itag = obj.value("itag").toInt(0);
        req.isYouTube = obj.value("isYouTube").toBool(false);
        req.isMediaStream = obj.value("isMediaStream").toBool(false);
        if (!req.isMediaStream && (req.isYouTube || req.url.find("youtube.com") != std::string::npos || req.url.find("googlevideo.com") != std::string::npos || req.pageUrl.find("youtube.com") != std::string::npos)) {
            req.isYouTube = true;
            req.isMediaStream = true;
        }

        DOPE_LOG_INFO("BrowserBridge", "Received download request from browser: " + req.url + " (" + req.suggestedFileName + ")");

        if (onDownloadTriggered_) {
            onDownloadTriggered_(req);
        }

        QJsonObject resp;
        resp["status"] = "ok";
        resp["action"] = "download_queued";
        resp["url"] = QString::fromStdString(req.url);
        socket->write(QJsonDocument(resp).toJson(QJsonDocument::Compact));
        socket->flush();
        return;
    }

    if (action == "open_dialog") {
        std::string title = obj.value("title").toString().toStdString();
        std::string tabUrl = obj.value("tabUrl").toString().toStdString();
        QJsonArray streamsArray = obj.value("streams").toArray();

        std::vector<MediaStreamCandidate> streams;
        for (const auto& item : streamsArray) {
            if (item.isObject()) {
                QJsonObject sObj = item.toObject();
                MediaStreamCandidate sc;
                sc.url = sObj.value("url").toString().toStdString();
                sc.masterUrl = sObj.value("masterUrl").toString().toStdString();
                sc.audioUrl = sObj.value("audioUrl").toString().toStdString();
                sc.referer = sObj.value("referer").toString().toStdString();
                sc.format = sObj.value("format").toString().toStdString();
                sc.quality = sObj.value("quality").toString().toStdString();
                sc.contentLength = static_cast<uint64_t>(std::max(0.0, sObj.value("contentLength").toDouble(0.0)));
                sc.fileName = sObj.value("fileName").toString().toStdString();
                streams.push_back(std::move(sc));
            }
        }

        DOPE_LOG_INFO("BrowserBridge", "Received open_dialog request with " + std::to_string(streams.size()) + " streams.");

        if (onDialogRequested_) {
            onDialogRequested_(title, tabUrl, streams);
        }

        QJsonObject resp;
        resp["status"] = "ok";
        resp["action"] = "dialog_opened";
        socket->write(QJsonDocument(resp).toJson(QJsonDocument::Compact));
        socket->flush();
        return;
    }

    if (action == "open_torrent") {
        std::string source = obj.value("source").toString().toStdString();
        DOPE_LOG_INFO("BrowserBridge", "Received open_torrent request: " + source);
        if (onTorrentRequested_) {
            onTorrentRequested_(source);
        }
        QJsonObject resp;
        resp["status"] = "ok";
        resp["action"] = "torrent_opened";
        socket->write(QJsonDocument(resp).toJson(QJsonDocument::Compact));
        socket->flush();
        return;
    }

    QJsonObject fallback;
    fallback["status"] = "unknown_action";
    socket->write(QJsonDocument(fallback).toJson(QJsonDocument::Compact));
    socket->flush();
}

} // namespace dope
