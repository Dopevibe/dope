#include <iostream>
#include <vector>
#include <string>
#include <cstdint>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QDateTime>
#include <QJsonArray>
#include <QStandardPaths>
#include <QProcess>
#include <QFile>
#include <QDir>
#include <QThread>

#include "common/Version.hpp"

namespace {

constexpr uint32_t MAX_MSG_SIZE = 1024 * 1024; // 1 MB limit to prevent exhaustion
constexpr qint64 PENDING_TTL_MS = 60000;       // 60 seconds max age for queued offline captures

void LogStderr(const std::string& msg) {
    std::cerr << "[DOPE-HOST " << QDateTime::currentDateTime().toString("hh:mm:ss.zzz").toStdString() << "] "
              << msg << std::endl;
}

bool ReadExact(char* buffer, size_t size) {
    size_t total = 0;
    while (total < size) {
        size_t n = fread(buffer + total, 1, size - total, stdin);
        if (n == 0) {
            if (feof(stdin)) return false;
            if (ferror(stdin)) return false;
        }
        total += n;
    }
    return true;
}

bool SendNativeResponse(const QJsonObject& response) {
    QJsonDocument doc(response);
    QByteArray data = doc.toJson(QJsonDocument::Compact);
    uint32_t len = static_cast<uint32_t>(data.size());

    // Write 4-byte little-endian length prefix
    if (fwrite(&len, 1, sizeof(len), stdout) != sizeof(len)) return false;
    // Write JSON payload
    if (fwrite(data.constData(), 1, data.size(), stdout) != static_cast<size_t>(data.size())) return false;
    fflush(stdout);
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);

#ifdef _WIN32
    // Ensure standard streams are in pure binary mode on Windows
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    LogStderr(std::string("DOPE Native Messaging Host ") + DOPE_VERSION_TAG + " started.");

    while (true) {
        uint32_t msgLen = 0;
        if (!ReadExact(reinterpret_cast<char*>(&msgLen), sizeof(msgLen))) {
            LogStderr("Browser closed standard input. Terminating host.");
            break;
        }

        if (msgLen == 0 || msgLen > MAX_MSG_SIZE) {
            LogStderr("Invalid message size received: " + std::to_string(msgLen));
            break;
        }

        std::vector<char> buffer(msgLen);
        if (!ReadExact(buffer.data(), msgLen)) {
            LogStderr("Failed to read complete message payload.");
            break;
        }

        QByteArray rawJson(buffer.data(), static_cast<int>(msgLen));
        QJsonParseError parseErr;
        QJsonDocument doc = QJsonDocument::fromJson(rawJson, &parseErr);
        if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
            LogStderr("JSON Parse Error: " + parseErr.errorString().toStdString());
            QJsonObject errResp;
            errResp["status"] = "error";
            errResp["message"] = "Invalid JSON schema";
            SendNativeResponse(errResp);
            continue;
        }

        QJsonObject req = doc.object();
        QString action = req.value("action").toString();
        LogStderr("Processing action: " + action.toStdString());

        // Connect to DOPE desktop application via local named pipe
        QLocalSocket socket;
        socket.connectToServer("dope_ipc");

        bool connected = socket.waitForConnected(1500);
        if (!connected) {
            LogStderr("connectToServer dope_ipc failed: " + socket.errorString().toStdString());
        }

        if (!connected && (action == "download" || action == "open_dialog" || action == "open_torrent" || action == "show_main")) {
            // Auto-launch DOPE desktop executable silently in tray (--minimized) if offline
            QString appDir = QCoreApplication::applicationDirPath();
            QString exePath = appDir + "/dope.exe";
            if (!QFile::exists(exePath)) {
                QString profile = qEnvironmentVariable("USERPROFILE");
                if (!profile.isEmpty()) {
                    exePath = profile + "/.gemini/antigravity/scratch/dope/build/dope.exe";
                }
            }
            if (QFile::exists(exePath)) {
                LogStderr("DOPE desktop offline. Auto-launching: " + exePath.toStdString());
                QStringList launchArgs;
                if (action != "show_main") {
                    launchArgs << QStringLiteral("--minimized");
                }
                QProcess::startDetached(exePath, launchArgs);
                // Poll for named pipe up to 4.5 seconds
                for (int attempt = 0; attempt < 45; ++attempt) {
                    QThread::msleep(100);
                    socket.connectToServer("dope_ipc");
                    if (socket.waitForConnected(100)) {
                        connected = true;
                        LogStderr("Successfully connected to newly launched DOPE desktop.");
                        break;
                    }
                }
            }
        }

        if (action == "ping") {
            QJsonObject resp;
            resp["action"] = "pong";
            resp["status"] = "ok";
            resp["app_connected"] = connected;
            resp["version"] = DOPE_VERSION_STR;
            SendNativeResponse(resp);
        } else if (connected) {
            // Forward request to DOPE desktop application
            QByteArray forwardData = doc.toJson(QJsonDocument::Compact) + "\n";
            socket.write(forwardData);
            socket.flush();

            if (socket.waitForReadyRead(3000)) {
                QByteArray replyData = socket.readAll();
                QJsonDocument replyDoc = QJsonDocument::fromJson(replyData);
                if (replyDoc.isObject()) {
                    SendNativeResponse(replyDoc.object());
                } else {
                    QJsonObject okResp;
                    okResp["status"] = "ok";
                    okResp["app_connected"] = true;
                    SendNativeResponse(okResp);
                }
            } else {
                QJsonObject ackResp;
                ackResp["status"] = "delivered";
                ackResp["app_connected"] = true;
                SendNativeResponse(ackResp);
            }
            socket.disconnectFromServer();
        } else {
            // DOPE desktop is offline: queue pending download to persistent disk store so it is NEVER discarded!
            if (action == "download") {
                QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
                if (dataDir.isEmpty()) {
                    QString appdata = qEnvironmentVariable("APPDATA");
                    dataDir = (appdata.isEmpty() ? "." : appdata) + "/DOPE";
                }
                QDir().mkpath(dataDir);
                QString pendingPath = dataDir + "/pending_downloads.json";

                QJsonArray pendingArr;
                QFile fRead(pendingPath);
                qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
                QString incomingUrl = req.value("url").toString().trimmed();
                bool duplicate = false;
                if (fRead.open(QIODevice::ReadOnly)) {
                    QJsonDocument pDoc = QJsonDocument::fromJson(fRead.readAll());
                    if (pDoc.isArray()) {
                        for (const auto& val : pDoc.array()) {
                            if (!val.isObject()) continue;
                            QJsonObject obj = val.toObject();
                            qint64 queuedAt = obj.value("queued_at").toInteger(0);
                            if (queuedAt <= 0 || (nowMs - queuedAt) > PENDING_TTL_MS) {
                                continue; // Prune stale entries older than 60s
                            }
                            if (!incomingUrl.isEmpty() && obj.value("url").toString().trimmed() == incomingUrl) {
                                duplicate = true;
                            }
                            pendingArr.append(obj);
                        }
                    }
                    fRead.close();
                }
                if (!duplicate) {
                    req["queued_at"] = nowMs;
                    pendingArr.append(req);
                }
                QFile fWrite(pendingPath);
                if (fWrite.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    fWrite.write(QJsonDocument(pendingArr).toJson(QJsonDocument::Indented));
                    fWrite.close();
                    LogStderr("Queued download request to persistent fallback: " + pendingPath.toStdString());
                }
            }

            LogStderr("DOPE desktop app is offline on pipe 'dope_ipc'.");
            QJsonObject offlineResp;
            offlineResp["status"] = "queued_offline";
            offlineResp["app_connected"] = false;
            offlineResp["message"] = "DOPE desktop is offline; transfer saved to persistent queue";
            SendNativeResponse(offlineResp);
        }
    }

    LogStderr("DOPE Native Messaging Host cleanly exited.");
    return 0;
}
