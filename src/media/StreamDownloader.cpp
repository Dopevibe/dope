#include "StreamDownloader.hpp"
#include "common/Logger.hpp"
#include "common/EventBus.hpp"
#include "db/Database.hpp"
#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QUrl>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <algorithm>
#include <filesystem>

namespace dope {

StreamDownloader::StreamDownloader(QObject* parent) : QObject(parent) {}

StreamDownloader::~StreamDownloader() {
    std::lock_guard<std::mutex> lock(mtx_);
    for (auto& [id, ctx] : activeContexts_) {
        if (ctx->process && ctx->process->state() != QProcess::NotRunning) {
            ctx->process->kill();
            ctx->process->waitForFinished(500);
        }
    }
    activeContexts_.clear();
}

bool StreamDownloader::HasTask(const TaskId& taskId) const {
    std::lock_guard<std::mutex> lock(mtx_);
    return activeContexts_.find(taskId) != activeContexts_.end();
}

bool StreamDownloader::Start(const DownloadTaskPtr& task, const std::string& quality) {
    if (!task) return false;

    std::lock_guard<std::mutex> lock(mtx_);
    TaskId id = task->GetId();

    if (activeContexts_.find(id) != activeContexts_.end()) {
        return Resume(id);
    }

    auto ctx = std::make_shared<ProcessContext>();
    ctx->task = task;
    ctx->quality = quality;
    ctx->process = new QProcess(this);

    // Build format argument (handles both split video+audio and muxed per-resolution formats)
    QString formatArg = QStringLiteral("bestvideo+bestaudio/best");
    std::string qLower = quality;
    std::transform(qLower.begin(), qLower.end(), qLower.begin(), ::tolower);

    if (qLower.find("2160") != std::string::npos || qLower.find("4k") != std::string::npos) {
        formatArg = QStringLiteral("bestvideo[height<=2160]+bestaudio/best[height<=2160]/best");
    } else if (qLower.find("1440") != std::string::npos || qLower.find("2k") != std::string::npos) {
        formatArg = QStringLiteral("bestvideo[height<=1440]+bestaudio/best[height<=1440]/best");
    } else if (qLower.find("1080") != std::string::npos || qLower.find("fhd") != std::string::npos) {
        formatArg = QStringLiteral("bestvideo[height<=1080]+bestaudio/best[height<=1080]/best");
    } else if (qLower.find("720") != std::string::npos || qLower.find("hd") != std::string::npos) {
        formatArg = QStringLiteral("bestvideo[height<=720]+bestaudio/best[height<=720]/best");
    } else if (qLower.find("480") != std::string::npos) {
        formatArg = QStringLiteral("bestvideo[height<=480]+bestaudio/best[height<=480]/best");
    } else if (qLower.find("360") != std::string::npos) {
        formatArg = QStringLiteral("bestvideo[height<=360]+bestaudio/best[height<=360]/best");
    } else if (qLower.find("240") != std::string::npos) {
        formatArg = QStringLiteral("bestvideo[height<=240]+bestaudio/best[height<=240]/best");
    } else if (qLower.find("144") != std::string::npos) {
        formatArg = QStringLiteral("bestvideo[height<=144]+bestaudio/best[height<=144]/best");
    } else if (qLower.find("audio") != std::string::npos || qLower.find("m4a") != std::string::npos) {
        formatArg = QStringLiteral("bestaudio/best");
    }

    ctx->stableTotalBytes = task->GetProgress().totalBytes;
    task->SetStorageMode("Stream Muxer (yt-dlp + FFmpeg)");
    task->SetResumeCapable(1);
    task->SetStreamStage("Connecting to stream...");

    QString targetPath = QString::fromStdString(task->GetTargetPath());
    // Strip accidental double media extensions (e.g., .webm.mp4, .mkv.mp4)
    static const QStringList kBadDoubleExts = {
        QStringLiteral(".webm.mp4"), QStringLiteral(".mkv.mp4"),
        QStringLiteral(".m4a.mp4"),  QStringLiteral(".mp4.mp4"),
        QStringLiteral(".ts.mp4"),   QStringLiteral(".webm.mkv")
    };
    for (const QString& bad : kBadDoubleExts) {
        if (targetPath.endsWith(bad, Qt::CaseInsensitive)) {
            QString finalExt = bad.mid(bad.lastIndexOf('.'));
            targetPath = targetPath.left(targetPath.length() - bad.length()) + finalExt;
            task->SetTargetPath(targetPath.toStdString());
            task->SetFileName(QFileInfo(targetPath).fileName().toStdString());
            break;
        }
    }
    // Guarantee targetPath has a playable media container extension, NEVER .m3u8 or .mpd
    if (targetPath.endsWith(QStringLiteral(".m3u8"), Qt::CaseInsensitive) ||
        targetPath.endsWith(QStringLiteral(".mpd"), Qt::CaseInsensitive) ||
        targetPath.endsWith(QStringLiteral(".ts"), Qt::CaseInsensitive) ||
        targetPath.endsWith(QStringLiteral(".bin"), Qt::CaseInsensitive)) {
        int dot = targetPath.lastIndexOf('.');
        targetPath = targetPath.left(dot) + QStringLiteral(".mp4");
        task->SetTargetPath(targetPath.toStdString());
        task->SetFileName(QFileInfo(targetPath).fileName().toStdString());
    }

    QFileInfo fi(targetPath);
    QDir().mkpath(fi.absolutePath());

    QString effectiveSourceUrl = QString::fromStdString(
        !task->GetMasterUrl().empty() && task->GetSourceUrl().find("youtube.com") == std::string::npos &&
        task->GetSourceUrl().find("dailymotion.com") == std::string::npos
            ? task->GetMasterUrl()
            : task->GetSourceUrl());

    QStringList args;
    args << QStringLiteral("--js-runtimes") << QStringLiteral("node:node");
    args << QStringLiteral("--no-cache-dir");
    args << QStringLiteral("--no-warnings");
    args << QStringLiteral("--no-playlist");
    args << QStringLiteral("--newline");
    args << QStringLiteral("--no-check-certificates");
    args << QStringLiteral("--no-quiet");
    args << QStringLiteral("--progress");
    args << QStringLiteral("--print") << QStringLiteral("after_move:dope_file:%(filepath)s");
    args << QStringLiteral("--progress-template")
         << QStringLiteral("dope:%(progress._percent_str)s|%(progress._speed_str)s|%(progress.total_bytes)s|%(progress.total_bytes_estimate)s|%(progress.downloaded_bytes)s|%(progress._eta_str)s");
    args << QStringLiteral("-f") << formatArg;

    if (effectiveSourceUrl.contains(QStringLiteral("dailymotion.com"), Qt::CaseInsensitive)) {
        args << QStringLiteral("--impersonate") << QStringLiteral("chrome");
    }

    // LinkedIn DASH manifests use video/iso.segment chunks which yt-dlp skips unless allow-unsafe-ext is passed
    // (final file is always remuxed cleanly into .mp4 via --remux-video mp4)
    if (effectiveSourceUrl.contains(QStringLiteral("licdn.com"), Qt::CaseInsensitive) ||
        effectiveSourceUrl.contains(QStringLiteral("/dash/"), Qt::CaseInsensitive) ||
        effectiveSourceUrl.contains(QStringLiteral(".mpd"), Qt::CaseInsensitive)) {
        args << QStringLiteral("--compat-options") << QStringLiteral("allow-unsafe-ext");
    }

    // Use mp4 container if video
    if (formatArg != QStringLiteral("bestaudio/best")) {
        args << QStringLiteral("--merge-output-format") << QStringLiteral("mp4");
        args << QStringLiteral("--remux-video") << QStringLiteral("mp4");
    }

    // Parallel fragment downloading for HLS/DASH streams
    args << QStringLiteral("-N") << QStringLiteral("4");

    uint64_t effLimit = task->GetSpeedLimit();
    if (globalSpeedLimit_ > 0 && (effLimit == 0 || globalSpeedLimit_ < effLimit)) {
        effLimit = globalSpeedLimit_;
    }
    if (effLimit > 0) {
        args << QStringLiteral("-r") << QString::number(effLimit);
    }

    // HTTP Referer and Origin headers
    if (!task->GetReferrer().empty()) {
        QString refStr = QString::fromStdString(task->GetReferrer());
        args << QStringLiteral("--referer") << refStr;
        QUrl refUrl(refStr);
        if (refUrl.isValid() && !refUrl.host().isEmpty()) {
            QString origin = QString("%1://%2").arg(refUrl.scheme(), refUrl.host());
            args << QStringLiteral("--add-header") << QString("Origin: %1").arg(origin);
        }
    }

    // User-Agent
    if (!task->GetUserAgent().empty()) {
        args << QStringLiteral("--user-agent") << QString::fromStdString(task->GetUserAgent());
    }

    // Browser session cookies (written to Netscape cookie jar to avoid yt-dlp --add-header Cookie deprecation/errors;
    // skipped for Dailymotion/YouTube watch URLs where fresh impersonation/session is cleaner)
    if (!task->GetCookies().empty() &&
        !effectiveSourceUrl.contains(QStringLiteral("dailymotion.com"), Qt::CaseInsensitive) &&
        !effectiveSourceUrl.contains(QStringLiteral("youtube.com"), Qt::CaseInsensitive) &&
        !effectiveSourceUrl.contains(QStringLiteral("youtu.be"), Qt::CaseInsensitive)) {
        QString cookiePath = QDir::tempPath() + QStringLiteral("/dope_cookies_%1.txt").arg(QString::fromStdString(id));
        QFile cf(cookiePath);
        if (cf.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            QTextStream out(&cf);
            out << "# Netscape HTTP Cookie File\n";
            QStringList domains;
            QString srcHost = QUrl(effectiveSourceUrl).host();
            if (!srcHost.isEmpty()) domains << srcHost;
            QString refHost = QUrl(QString::fromStdString(task->GetReferrer())).host();
            if (!refHost.isEmpty() && refHost != srcHost) domains << refHost;
            QStringList pairs = QString::fromStdString(task->GetCookies()).split(';', Qt::SkipEmptyParts);
            for (const QString& pair : pairs) {
                int eq = pair.indexOf('=');
                if (eq <= 0) continue;
                QString name = pair.left(eq).trimmed();
                QString val = pair.mid(eq + 1).trimmed();
                if (name.isEmpty()) continue;
                for (const QString& dom : domains) {
                    QString dotDom = dom.startsWith('.') ? dom : (QStringLiteral(".") + dom);
                    out << dotDom << "\tTRUE\t/\tTRUE\t0\t" << name << "\t" << val << "\n";
                }
            }
            cf.close();
            ctx->process->setProperty("cookieFile", cookiePath);
            args << QStringLiteral("--cookies") << cookiePath;
        }
    }

    args << QStringLiteral("-o") << targetPath;
    args << effectiveSourceUrl;

    connect(ctx->process, &QProcess::readyReadStandardOutput, this, [this, id, ctxPtr = ctx.get()]() {
        HandleProcessOutput(id, ctxPtr);
    });

    connect(ctx->process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this, id](int code, QProcess::ExitStatus status) {
        HandleProcessFinished(id, code, status);
    });

    task->SetState(DownloadState::Connecting);
    if (Database::Instance().IsOpen()) {
        Database::Instance().UpdateTaskState(id, DownloadState::Connecting);
    }
    EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Queued, DownloadState::Connecting});

    DOPE_LOG_INFO("StreamDownloader", "Launching yt-dlp backend for task [" + id + "]: " + args.join(" ").toStdString());

    QProcessEnvironment procEnv = QProcessEnvironment::systemEnvironment();
    procEnv.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    procEnv.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    ctx->process->setProcessEnvironment(procEnv);

    ctx->process->start(QStringLiteral("yt-dlp"), args);
    activeContexts_[id] = ctx;
    return true;
}

void StreamDownloader::HandleProcessOutput(const TaskId& id, ProcessContext* ctx) {
    if (!ctx || !ctx->process || !ctx->task) return;

    ctx->stdoutBuffer.append(ctx->process->readAllStandardOutput());
    ctx->stdoutBuffer.replace("\r\n", "\n");
    ctx->stdoutBuffer.replace('\r', '\n');

    int nlPos = -1;
    while ((nlPos = ctx->stdoutBuffer.indexOf('\n')) != -1) {
        QByteArray rawLine = ctx->stdoutBuffer.left(nlPos);
        ctx->stdoutBuffer.remove(0, nlPos + 1);
        QString line = QString::fromUtf8(rawLine).trimmed();
        if (line.isEmpty()) continue;

        if (line.startsWith(QStringLiteral("dope_file:"))) {
            QString captured = line.mid(10).trimmed();
            if (!captured.isEmpty()) {
                ctx->finalFilePath = captured;
            }
            continue;
        }

        if (line.startsWith(QStringLiteral("[Merger] Merging formats into \"")) && line.endsWith('"')) {
            QString captured = line.mid(31);
            captured.chop(1);
            if (!captured.isEmpty()) {
                ctx->finalFilePath = captured;
            }
            ctx->isMerging = true;
            ctx->task->SetStreamStage("Merging audio & video (FFmpeg)...");
            TaskProgress mergeProg = ctx->task->GetProgress();
            mergeProg.progressPercent = 99.5;
            mergeProg.downloadSpeedBytesPerSec = 0;
            mergeProg.etaSeconds = 0;
            ctx->task->SetProgress(mergeProg);
            EventBus::Instance().Publish(TaskProgressUpdatedEvent{id, mergeProg});
            continue;
        }

        if (line.startsWith(QStringLiteral("[download] Destination:"))) {
            if (ctx->currentStageCompletedBytes > 0) {
                ctx->finishedStagesBytes += std::max(ctx->currentStageCompletedBytes, ctx->currentStageTotalBytes);
                ctx->currentStageCompletedBytes = 0;
                ctx->currentStageTotalBytes = 0;
                ctx->lastStagePercent = 0.0;
                ctx->emaEtaSec = -1.0;
                ctx->stageIndex++;
            }
            ctx->task->SetStreamStage(ctx->stageIndex == 0 ? "Downloading video stream..." : "Downloading audio stream...");
            continue;
        }

        if (line.startsWith(QStringLiteral("dope:"))) {
            QString payload = line.mid(5);
            QStringList parts = payload.split('|');
            if (parts.size() >= 6) {
                QString pctStr = parts[0].trimmed().remove('%');
                QString speedStr = parts[1].trimmed();
                QString totalBytesStr = parts[2].trimmed();
                QString estBytesStr = parts[3].trimmed();
                QString dlBytesStr = parts[4].trimmed();
                QString etaStr = parts[5].trimmed();

                bool pctOk = false;
                double stagePct = pctStr.toDouble(&pctOk);
                if (!pctOk) stagePct = 0.0;
                stagePct = std::clamp(stagePct, 0.0, 100.0);

                auto parseNumBytes = [](const QString& s) -> uint64_t {
                    if (s.isEmpty() || s == QStringLiteral("NA")) return 0;
                    bool ok = false;
                    double val = s.toDouble(&ok);
                    if (!ok || val <= 0.0) return 0;
                    return static_cast<uint64_t>(val);
                };

                bool hasExactTotal = (totalBytesStr != QStringLiteral("NA") && !totalBytesStr.isEmpty());
                uint64_t reportedStageTotal = hasExactTotal
                    ? parseNumBytes(totalBytesStr)
                    : parseNumBytes(estBytesStr);
                if (hasExactTotal && reportedStageTotal == 0) {
                    hasExactTotal = false;
                    reportedStageTotal = parseNumBytes(estBytesStr);
                }

                uint64_t downloadedBytes = parseNumBytes(dlBytesStr);

                // yt-dlp emits initial 1 KB bootstrap progress (NA|1024|1024 -> 100%); ignore percentage spikes on tiny reads
                bool isBootstrapSpike = (!hasExactTotal && downloadedBytes < 131072 && stagePct >= 50.0);
                double effectiveStagePct = isBootstrapSpike ? 0.0 : stagePct;

                // Detect a second stream phase even if [download] Destination line wasn't buffered yet
                if (ctx->stageIndex == 0 && ctx->lastStagePercent >= 90.0 &&
                    downloadedBytes > 0 && ctx->currentStageCompletedBytes > 262144 &&
                    downloadedBytes < ctx->currentStageCompletedBytes / 2) {
                    ctx->finishedStagesBytes += std::max(ctx->currentStageCompletedBytes, ctx->currentStageTotalBytes);
                    ctx->currentStageCompletedBytes = downloadedBytes;
                    ctx->currentStageTotalBytes = (reportedStageTotal >= 65536 || hasExactTotal) ? reportedStageTotal : 0;
                    ctx->lastStagePercent = effectiveStagePct;
                    ctx->stageIndex = 1;
                } else {
                    ctx->currentStageCompletedBytes = std::max(ctx->currentStageCompletedBytes, downloadedBytes);
                    ctx->lastStagePercent = std::max(ctx->lastStagePercent, effectiveStagePct);
                }

                if (hasExactTotal && reportedStageTotal > 0) {
                    ctx->currentStageTotalBytes = std::max(reportedStageTotal, ctx->currentStageCompletedBytes);
                } else if (reportedStageTotal > 0 && !(reportedStageTotal < 65536 && ctx->stableTotalBytes > 65536)) {
                    if (ctx->currentStageTotalBytes == 0) {
                        if (reportedStageTotal >= 65536 || downloadedBytes >= 65536) {
                            ctx->currentStageTotalBytes = std::max(reportedStageTotal, ctx->currentStageCompletedBytes);
                        }
                    } else if (effectiveStagePct >= 3.0) {
                        // Gentle EMA smoothing so HLS fragment estimates never jump backwards/forwards wildly
                        double smoothed = (0.75 * static_cast<double>(ctx->currentStageTotalBytes)) +
                                          (0.25 * static_cast<double>(reportedStageTotal));
                        ctx->currentStageTotalBytes = std::max(static_cast<uint64_t>(smoothed), ctx->currentStageCompletedBytes);
                    }
                }

                if (ctx->currentStageTotalBytes == 0 && ctx->stageIndex == 0 && ctx->stableTotalBytes > 0) {
                    ctx->currentStageTotalBytes = std::max(ctx->stableTotalBytes, ctx->currentStageCompletedBytes);
                } else if (ctx->currentStageTotalBytes == 0 && effectiveStagePct >= 2.0 && ctx->currentStageCompletedBytes > 100000) {
                    ctx->currentStageTotalBytes = static_cast<uint64_t>(ctx->currentStageCompletedBytes / (effectiveStagePct / 100.0));
                }

                uint64_t totalCompleted = ctx->finishedStagesBytes + ctx->currentStageCompletedBytes;
                uint64_t totalExpected = ctx->finishedStagesBytes + std::max(ctx->currentStageTotalBytes, ctx->currentStageCompletedBytes);
                if (ctx->stageIndex == 0 && ctx->stableTotalBytes > 0 && !hasExactTotal && effectiveStagePct < 8.0) {
                    totalExpected = std::max(ctx->stableTotalBytes, totalCompleted);
                } else if (totalExpected > 0) {
                    ctx->stableTotalBytes = totalExpected;
                }

                // Always keep displayed percentage mathematically locked to completedBytes / totalBytes
                double exactPct = (totalExpected > 0)
                    ? (static_cast<double>(totalCompleted) * 100.0 / static_cast<double>(totalExpected))
                    : ctx->lastStagePercent;
                double overallPct = std::clamp(exactPct, 0.0, 99.9);
                if (ctx->stageIndex == 0) {
                    overallPct = std::max(ctx->maxProgressPercent, overallPct);
                }
                ctx->maxProgressPercent = overallPct;

                uint64_t rawSpeed = ParseSpeedString(speedStr);
                if (rawSpeed > 0) {
                    ctx->emaSpeedBps = (ctx->emaSpeedBps <= 0.0)
                        ? static_cast<double>(rawSpeed)
                        : (0.78 * ctx->emaSpeedBps + 0.22 * static_cast<double>(rawSpeed));
                }
                uint64_t speedBytes = static_cast<uint64_t>(std::max(0.0, ctx->emaSpeedBps));

                // Synchronized, ceiling-rounded, EMA-smoothed ETA (never shows 0s/"Done" while bytes remain, never spikes wildly upward)
                int64_t etaSec = -1;
                if (ctx->isMerging) {
                    etaSec = 0;
                } else if (speedBytes > 0 && totalExpected > totalCompleted) {
                    uint64_t rem = totalExpected - totalCompleted;
                    double rawEta = static_cast<double>(rem) / static_cast<double>(speedBytes);
                    if (ctx->emaEtaSec < 0.0) {
                        ctx->emaEtaSec = rawEta;
                    } else {
                        // Allow smooth downward tracking; damp brief upward speed jitter
                        double alpha = (rawEta < ctx->emaEtaSec) ? 0.35 : 0.14;
                        ctx->emaEtaSec = (1.0 - alpha) * ctx->emaEtaSec + alpha * rawEta;
                    }
                    etaSec = std::max<int64_t>(1, static_cast<int64_t>(std::ceil(ctx->emaEtaSec)));
                } else if (totalExpected > 0 && totalCompleted >= totalExpected) {
                    etaSec = 0; // Renders "< 1s" while finalizing / moving to next stream
                } else {
                    int64_t parsedEta = ParseEtaString(etaStr);
                    etaSec = (parsedEta > 0) ? parsedEta : -1;
                }
                if (etaSec > 864000) etaSec = -1;

                TaskProgress prog;
                prog.progressPercent = overallPct;
                prog.totalBytes = totalExpected;
                prog.completedBytes = totalCompleted;
                prog.downloadSpeedBytesPerSec = speedBytes;
                prog.etaSeconds = etaSec;
                prog.activeConnections = 4;

                ctx->task->SetProgress(prog);
                EventBus::Instance().Publish(TaskProgressUpdatedEvent{id, prog});
                if (ctx->task->GetStreamStage().empty() || ctx->task->GetStreamStage() == "Connecting to stream...") {
                    ctx->task->SetStreamStage(ctx->stageIndex == 0 ? "Downloading video stream..." : "Downloading audio stream...");
                }
                if (ctx->task->GetState() != DownloadState::Downloading) {
                    ctx->task->SetState(DownloadState::Downloading);
                    if (Database::Instance().IsOpen()) {
                        Database::Instance().UpdateTaskState(id, DownloadState::Downloading);
                    }
                    EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Connecting, DownloadState::Downloading});
                }
            }
        }
    }
}

void StreamDownloader::HandleProcessFinished(const TaskId& id, int exitCode, QProcess::ExitStatus exitStatus) {
    std::shared_ptr<ProcessContext> ctx;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = activeContexts_.find(id);
        if (it == activeContexts_.end()) return;
        ctx = it->second;
        activeContexts_.erase(it);
    }

    if (!ctx || !ctx->task) return;

    if (ctx->process) {
        QString cookiePath = ctx->process->property("cookieFile").toString();
        if (!cookiePath.isEmpty()) {
            QFile::remove(cookiePath);
        }
    }

    if (ctx->isPaused) {
        ctx->task->SetState(DownloadState::Paused);
        if (Database::Instance().IsOpen()) {
            Database::Instance().UpdateTaskState(id, DownloadState::Paused);
        }
        EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Downloading, DownloadState::Paused});
        return;
    }

    if (exitCode == 0 && exitStatus == QProcess::NormalExit) {
        if (!ctx->finalFilePath.isEmpty() && QFileInfo::exists(ctx->finalFilePath)) {
            ctx->task->SetTargetPath(ctx->finalFilePath.toStdString());
            ctx->task->SetFileName(QFileInfo(ctx->finalFilePath).fileName().toStdString());
        }

        // Ensure any .m3u8/.mpd output file is converted/renamed to playable .mp4
        QString currentTarget = QString::fromStdString(ctx->task->GetTargetPath());
        if (currentTarget.endsWith(QStringLiteral(".m3u8"), Qt::CaseInsensitive) ||
            currentTarget.endsWith(QStringLiteral(".mpd"), Qt::CaseInsensitive)) {
            int dot = currentTarget.lastIndexOf('.');
            QString newTarget = currentTarget.left(dot) + QStringLiteral(".mp4");
            if (QFile::exists(currentTarget)) {
                QFile::remove(newTarget);
                if (QFile::rename(currentTarget, newTarget)) {
                    ctx->task->SetTargetPath(newTarget.toStdString());
                    ctx->task->SetFileName(QFileInfo(newTarget).fileName().toStdString());
                }
            } else if (QFile::exists(newTarget)) {
                ctx->task->SetTargetPath(newTarget.toStdString());
                ctx->task->SetFileName(QFileInfo(newTarget).fileName().toStdString());
            }
        }

        // Successful completion!
        QString targetQPath = QString::fromStdString(ctx->task->GetTargetPath());
        QFileInfo targetFi(targetQPath);
        uint64_t size = targetFi.exists() ? static_cast<uint64_t>(targetFi.size()) : 0;
        if (!targetFi.exists()) {
            // Check if yt-dlp appended an extension or changed container
            QString base = targetQPath;
            QFileInfo baseFi(base);
            QString stemPath = baseFi.path() + "/" + baseFi.completeBaseName();
            QStringList candidates = {base + ".mp4", base + ".mkv", base + ".webm", base + ".m4a", base + ".ts",
                                      stemPath + ".mp4", stemPath + ".mkv", stemPath + ".webm", stemPath + ".m4a"};
            for (const auto& cand : candidates) {
                QFileInfo candFi(cand);
                if (candFi.exists()) {
                    ctx->task->SetTargetPath(cand.toStdString());
                    ctx->task->SetFileName(candFi.fileName().toStdString());
                    size = static_cast<uint64_t>(candFi.size());
                    break;
                }
            }
        }

        TaskProgress prog = ctx->task->GetProgress();
        prog.progressPercent = 100.0;
        prog.completedBytes = size > 0 ? size : prog.totalBytes;
        prog.totalBytes = prog.completedBytes;
        prog.downloadSpeedBytesPerSec = 0;
        prog.activeConnections = 0;
        prog.etaSeconds = 0;
        ctx->task->SetProgress(prog);
        ctx->task->SetStreamStage("Completed");

        ctx->task->SetState(DownloadState::Completed);
        if (Database::Instance().IsOpen()) {
            Database::Instance().UpdateTaskState(id, DownloadState::Completed);
            Database::Instance().SaveTask(ctx->task);
        }
        EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Downloading, DownloadState::Completed});
        DOPE_LOG_INFO("StreamDownloader", "Task [" + id + "] completed successfully. Output size: " + std::to_string(prog.totalBytes) + " bytes.");
    } else {
        QString errOutput = QString::fromUtf8(ctx->process->readAllStandardError()).trimmed();
        if (errOutput.isEmpty()) {
            errOutput = QStringLiteral("Stream download process exited with code %1").arg(exitCode);
        } else {
            const QStringList lines = errOutput.split('\n', Qt::SkipEmptyParts);
            QString bestErr;
            for (const QString& ln : lines) {
                QString t = ln.trimmed();
                if (t.contains(QStringLiteral("ERROR:"), Qt::CaseInsensitive)) {
                    bestErr = t;
                }
            }
            if (bestErr.isEmpty()) {
                for (int i = lines.size() - 1; i >= 0; --i) {
                    QString t = lines[i].trimmed();
                    if (!t.startsWith(QStringLiteral("WARNING:"), Qt::CaseInsensitive) &&
                        !t.startsWith(QStringLiteral("Deprecated "), Qt::CaseInsensitive)) {
                        bestErr = t;
                        break;
                    }
                }
            }
            errOutput = bestErr.isEmpty() ? lines.last().trimmed() : bestErr;
        }

        ctx->task->SetErrorMessage(errOutput.toStdString());
        ctx->task->SetState(DownloadState::Error);
        if (Database::Instance().IsOpen()) {
            Database::Instance().UpdateTaskState(id, DownloadState::Error, errOutput.toStdString());
        }
        EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Downloading, DownloadState::Error});
        DOPE_LOG_ERROR("StreamDownloader", "Task [" + id + "] failed: " + errOutput.toStdString());
    }
}

bool StreamDownloader::Pause(const TaskId& taskId) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = activeContexts_.find(taskId);
    if (it != activeContexts_.end() && it->second->process) {
        it->second->isPaused = true;
        it->second->process->kill();
        return true;
    }
    return false;
}

bool StreamDownloader::Resume(const TaskId& taskId) {
    // Re-start
    std::shared_ptr<ProcessContext> ctx;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = activeContexts_.find(taskId);
        if (it != activeContexts_.end()) {
            ctx = it->second;
            activeContexts_.erase(it);
        }
    }
    if (ctx && ctx->task) {
        return Start(ctx->task, ctx->quality);
    }
    return false;
}

bool StreamDownloader::Cancel(const TaskId& taskId) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = activeContexts_.find(taskId);
    if (it != activeContexts_.end()) {
        if (it->second->process && it->second->process->state() != QProcess::NotRunning) {
            it->second->process->kill();
        }
        activeContexts_.erase(it);
        return true;
    }
    return false;
}

uint64_t StreamDownloader::ParseBytesString(const QString& str) {
    if (str.isEmpty() || str == QStringLiteral("NA") || str == QStringLiteral("Unknown")) return 0;
    static const QRegularExpression re(R"(([0-9.]+)\s*([KMGT]?i?B))", QRegularExpression::CaseInsensitiveOption);
    auto m = re.match(str);
    if (!m.hasMatch()) return 0;

    double val = m.captured(1).toDouble();
    QString unit = m.captured(2).toUpper();

    if (unit.contains('K')) val *= 1024.0;
    else if (unit.contains('M')) val *= 1024.0 * 1024.0;
    else if (unit.contains('G')) val *= 1024.0 * 1024.0 * 1024.0;
    else if (unit.contains('T')) val *= 1024.0 * 1024.0 * 1024.0 * 1024.0;

    return static_cast<uint64_t>(val);
}

uint64_t StreamDownloader::ParseSpeedString(const QString& str) {
    if (str.isEmpty() || str == QStringLiteral("NA")) return 0;
    return ParseBytesString(str);
}

int64_t StreamDownloader::ParseEtaString(const QString& str) {
    if (str.isEmpty() || str == QStringLiteral("NA")) return -1;
    QStringList parts = str.split(':');
    int64_t totalSec = 0;
    for (const auto& p : parts) {
        totalSec = totalSec * 60 + p.toLongLong();
    }
    return totalSec;
}

} // namespace dope
