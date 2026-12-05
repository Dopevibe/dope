#pragma once

#include "model/DownloadTask.hpp"
#include <QObject>
#include <QProcess>
#include <QByteArray>
#include <unordered_map>
#include <memory>
#include <mutex>

namespace dope {

class StreamDownloader : public QObject {
    Q_OBJECT

public:
    explicit StreamDownloader(QObject* parent = nullptr);
    ~StreamDownloader() override;

    bool Start(const DownloadTaskPtr& task, const std::string& quality = "");
    bool Pause(const TaskId& taskId);
    bool Resume(const TaskId& taskId);
    bool Cancel(const TaskId& taskId);
    bool HasTask(const TaskId& taskId) const;
    void SetGlobalSpeedLimit(uint64_t bytesPerSec) { globalSpeedLimit_ = bytesPerSec; }

private:
    struct ProcessContext {
        DownloadTaskPtr task;
        QProcess* process{nullptr};
        std::string quality;
        bool isPaused{false};
        int stageIndex{0};
        uint64_t finishedStagesBytes{0};
        uint64_t currentStageTotalBytes{0};
        uint64_t currentStageCompletedBytes{0};
        uint64_t stableTotalBytes{0};
        double emaSpeedBps{0.0};
        double emaEtaSec{-1.0};
        bool isMerging{false};
        double maxProgressPercent{0.0};
        double lastStagePercent{0.0};
        QString finalFilePath;
        QByteArray stdoutBuffer;
    };

    void HandleProcessOutput(const TaskId& id, ProcessContext* ctx);
    void HandleProcessFinished(const TaskId& id, int exitCode, QProcess::ExitStatus exitStatus);
    static uint64_t ParseBytesString(const QString& str);
    static uint64_t ParseSpeedString(const QString& str);
    static int64_t ParseEtaString(const QString& str);

    mutable std::mutex mtx_;
    std::unordered_map<TaskId, std::shared_ptr<ProcessContext>> activeContexts_;
    uint64_t globalSpeedLimit_{0};
};

using StreamDownloaderPtr = std::shared_ptr<StreamDownloader>;

} // namespace dope
