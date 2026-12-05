#pragma once

#include "IBrowserBridge.hpp"
#include <QObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QHash>
#include <memory>
#include <functional>

namespace dope {

struct MediaStreamCandidate {
    std::string url;
    std::string format;
    std::string quality;
    uint64_t contentLength{0};
    std::string fileName;
    std::string masterUrl;
    std::string audioUrl;
    std::string referer;
};

class NamedPipeBridge : public QObject, public IBrowserBridge {
    Q_OBJECT

public:
    explicit NamedPipeBridge(QObject* parent = nullptr);
    ~NamedPipeBridge() override;

    using DialogCallback = std::function<void(const std::string& title, const std::string& tabUrl, const std::vector<MediaStreamCandidate>& streams)>;
    using TorrentCallback = std::function<void(const std::string& source)>;
    using ShowMainCallback = std::function<void()>;

    bool StartListening(RequestCallback onDownloadTriggered) override;
    void StopListening() override;
    bool IsConnected() const override;

    void SetDialogCallback(DialogCallback callback);
    void SetTorrentCallback(TorrentCallback callback);
    void SetShowMainCallback(ShowMainCallback callback);

private slots:
    void OnNewConnection();
    void OnClientReadyRead(QLocalSocket* socket);

private:
    QLocalServer* server_{nullptr};
    RequestCallback onDownloadTriggered_;
    DialogCallback onDialogRequested_;
    TorrentCallback onTorrentRequested_;
    ShowMainCallback onShowMainRequested_;
    QHash<QString, qint64> recentDownloadUrls_;
    bool listening_{false};
};

using NamedPipeBridgePtr = std::shared_ptr<NamedPipeBridge>;

} // namespace dope
