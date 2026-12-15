#include "DownloadManager.hpp"
#include "direct/DirectDownloader.hpp"
#include "torrent/TorrentEngine.hpp"
#include "media/MediaDetector.hpp"
#include "common/Logger.hpp"
#include "common/EventBus.hpp"
#include "common/Config.hpp"
#include <random>
#include <sstream>
#include <iomanip>
#include <filesystem>

namespace dope {

namespace {
std::string GenerateUniqueId() {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::uniform_int_distribution<uint32_t> dis;

    std::stringstream ss;
    ss << std::hex << std::setfill('0') << std::setw(8) << dis(gen);
    return ss.str();
}

std::string NormalizeDuplicateMediaExtension(std::string name) {
    auto endsWithCI = [](const std::string& s, const std::string& suf) -> bool {
        if (s.size() < suf.size()) return false;
        size_t off = s.size() - suf.size();
        for (size_t i = 0; i < suf.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(s[off + i])) !=
                std::tolower(static_cast<unsigned char>(suf[i]))) {
                return false;
            }
        }
        return true;
    };
    const char* badSuffixes[] = {
        ".webm.mp4", ".mkv.mp4", ".m4a.mp4", ".mp4.mp4", ".webm.mkv", ".ts.mp4", ".mp4.webm"
    };
    for (const char* suf : badSuffixes) {
        std::string s(suf);
        if (endsWithCI(name, s)) {
            size_t cut = name.size() - s.size();
            size_t lastDot = s.find_last_of('.');
            name = name.substr(0, cut) + s.substr(lastDot);
            break;
        }
    }
    return name;
}
}

DownloadManager::~DownloadManager() {
    Shutdown();
}

bool DownloadManager::Initialize(const std::string& databasePath) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (initialized_) return true;

    if (!Database::Instance().Open(databasePath)) {
        DOPE_LOG_ERROR("DownloadManager", "Failed to open database at: " + databasePath);
        return false;
    }

    if (!Database::Instance().InitializeSchema()) {
        DOPE_LOG_ERROR("DownloadManager", "Failed to initialize database schema.");
        return false;
    }

    // Hydrate persisted Config entries from SQLite settings table
    {
        auto& cfg = Config::Instance();
        auto& db = Database::Instance();
        auto loadStr = [&](const std::string& key) {
            std::string cur = cfg.GetString(key);
            std::string val = db.GetConfigValue(key, cur);
            if (!val.empty()) cfg.SetString(key, val);
        };
        auto loadInt = [&](const std::string& key, int64_t defVal) {
            std::string val = db.GetConfigValue(key, "");
            if (!val.empty()) {
                try { cfg.SetInt(key, std::stoll(val)); } catch (...) { cfg.SetInt(key, defVal); }
            }
        };
        auto loadBool = [&](const std::string& key, bool defVal) {
            std::string val = db.GetConfigValue(key, "");
            if (!val.empty()) {
                cfg.SetBool(key, val == "1" || val == "true");
            } else if (cfg.GetInt(key, -1) == -1) {
                cfg.SetBool(key, defVal);
            }
        };

        loadStr("downloads.default_path");
        loadStr("downloads.recent_dirs");
        loadStr("downloads.cat_dir.Video");
        loadStr("downloads.cat_dir.Compressed");
        loadStr("downloads.cat_dir.Programs");
        loadStr("downloads.cat_dir.Music");
        loadStr("downloads.cat_dir.Documents");
        loadStr("downloads.cat_dir.Games");
        loadStr("downloads.cat_dir.General");
        loadStr("ui.theme");
        loadStr("ui.language");
        loadInt("network.max_active_tasks", 5);
        loadInt("network.max_connections_per_task", 16);
        loadInt("network.global_download_limit", 0);
        loadInt("network.global_upload_limit", 0);
        loadInt("downloads.auto_verify_max_mb", 512);
        loadInt("torrent.listen_port", 6881);
        loadBool("torrent.enable_dht", true);
        loadBool("torrent.enable_pex", true);
        loadBool("ui.start_minimized", false);
        loadBool("ui.minimize_to_tray", true);
        loadBool("ui.close_to_tray", true);
        loadBool("ui.show_confirm_dialog", true);
        loadBool("ui.show_progress_dialog", true);
        loadBool("ui.auto_sniff_clipboard", true);
        loadBool("ui.confirm_browser_download", true);
        loadBool("ui.show_complete_dialog", true);
        loadBool("ui.minimize_progress_to_tray", true);
        loadBool("ui.floating_button", true);
        loadBool("downloads.auto_verify_hash", true);
    }

    // Load persisted tasks
    auto persisted = Database::Instance().LoadAllTasks();
    for (const auto& task : persisted) {
        tasks_[task->GetId()] = task;
    }

    if (!directDownloader_) {
        directDownloader_ = std::make_shared<DirectDownloader>();
    }
    directDownloader_->SetMaxConnections(static_cast<uint32_t>(Config::Instance().GetInt("network.max_connections_per_task", 16)));
    uint64_t gDl = static_cast<uint64_t>(std::max<int64_t>(0, Config::Instance().GetInt("network.global_download_limit", 0)));
    uint64_t gUl = static_cast<uint64_t>(std::max<int64_t>(0, Config::Instance().GetInt("network.global_upload_limit", 0)));
    directDownloader_->SetGlobalSpeedLimit(gDl);

    if (!torrentEngine_) {
        torrentEngine_ = std::make_shared<TorrentEngine>();
        uint16_t port = static_cast<uint16_t>(Config::Instance().GetInt("torrent.listen_port", 6881));
        bool dht = Config::Instance().GetBool("torrent.enable_dht", true);
        bool pex = Config::Instance().GetBool("torrent.enable_pex", true);
        torrentEngine_->Initialize(port, dht, pex);
    }
    torrentEngine_->SetGlobalLimits(static_cast<int>(gDl), static_cast<int>(gUl));

    if (!mediaDetector_) {
        mediaDetector_ = std::make_shared<MediaDetector>();
    }

    if (!streamDownloader_) {
        streamDownloader_ = std::make_shared<StreamDownloader>();
    }
    streamDownloader_->SetGlobalSpeedLimit(gDl);

    initialized_ = true;
    DOPE_LOG_INFO("DownloadManager", "Initialized successfully with " + std::to_string(tasks_.size()) + " restored tasks.");
    return true;
}

void DownloadManager::Shutdown() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!initialized_) return;

    DOPE_LOG_INFO("DownloadManager", "Shutting down engines and closing database...");
    if (browserBridge_) {
        browserBridge_->StopListening();
        browserBridge_.reset();
    }
    if (torrentEngine_) {
        torrentEngine_->Shutdown();
    }

    Database::Instance().Close();
    initialized_ = false;
}

DownloadTaskPtr DownloadManager::CreateTask(Protocol protocol, const std::string& sourceUrl, const std::string& targetPath) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!initialized_) return nullptr;

    Protocol effProto = protocol;
    if (effProto != Protocol::BitTorrent) {
        if (sourceUrl.find("youtube.com") != std::string::npos ||
            sourceUrl.find("youtu.be") != std::string::npos ||
            sourceUrl.find("googlevideo.com") != std::string::npos ||
            sourceUrl.find("facebook.com/reel") != std::string::npos ||
            sourceUrl.find("facebook.com/watch") != std::string::npos ||
            sourceUrl.find("fb.watch/") != std::string::npos) {
            effProto = Protocol::MediaStream;
        }
    }

    std::string cleanTargetPath = NormalizeDuplicateMediaExtension(targetPath);
    TaskId id = GenerateUniqueId();
    auto task = std::make_shared<DownloadTask>(id, effProto, sourceUrl, cleanTargetPath);

    // Check if targetPath already specifies a valid UTF-8 filename with extension (avoid std::filesystem ANSI ACP conversion on Windows)
    auto pathSlash = cleanTargetPath.find_last_of("/\\");
    std::string tpName = (pathSlash != std::string::npos) ? cleanTargetPath.substr(pathSlash + 1) : cleanTargetPath;
    auto dotPos = tpName.find_last_of('.');
    bool tpHasExt = (dotPos != std::string::npos && dotPos > 0 && dotPos + 1 < tpName.size());
    if (!tpName.empty() && tpHasExt && tpName != "download.bin") {
        task->SetFileName(NormalizeDuplicateMediaExtension(tpName));
    } else {
        // Extract default file name from URL if possible
        auto slashPos = sourceUrl.find_last_of("/\\");
        if (slashPos != std::string::npos && slashPos + 1 < sourceUrl.length()) {
            std::string candidate = sourceUrl.substr(slashPos + 1);
            auto qPos = candidate.find('?');
            if (qPos != std::string::npos) candidate = candidate.substr(0, qPos);
            if (!candidate.empty() && candidate != "videoplayback" && candidate != "__down") {
                task->SetFileName(NormalizeDuplicateMediaExtension(candidate));
            } else if (!tpName.empty() && tpName != "download.bin") {
                task->SetFileName(NormalizeDuplicateMediaExtension(tpName));
            }
        }
    }

    tasks_[id] = task;
    Database::Instance().SaveTask(task);

    EventBus::Instance().Publish(TaskAddedEvent{task});
    DOPE_LOG_INFO("DownloadManager", "Created task [" + id + "] for URL: " + sourceUrl);
    return task;
}

bool DownloadManager::StartTask(const TaskId& taskId) {
    DownloadTaskPtr task;
    DirectDownloaderPtr directDl;
    StreamDownloaderPtr streamDl;
    TorrentEnginePtr torrentEng;
    DownloadState oldState = DownloadState::Queued;

    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = tasks_.find(taskId);
        if (it == tasks_.end()) return false;

        task = it->second;
        oldState = task->GetState();
        if (!task->SetState(DownloadState::Connecting)) {
            DOPE_LOG_WARN("DownloadManager", "Invalid state transition for task: " + taskId);
            return false;
        }
        directDl = directDownloader_;
        streamDl = streamDownloader_;
        torrentEng = torrentEngine_;
    }

    // Release mtx_ BEFORE publishing events or invoking any engine to prevent ABBA / self-reentry deadlocks
    Database::Instance().UpdateTaskState(taskId, DownloadState::Connecting);
    EventBus::Instance().Publish(TaskStateChangedEvent{taskId, oldState, DownloadState::Connecting});

    if (task->GetProtocol() == Protocol::DirectHttp && directDl) {
        directDl->Start(task);
    } else if (task->GetProtocol() == Protocol::MediaStream && streamDl) {
        streamDl->Start(task);
    } else if (task->GetProtocol() == Protocol::BitTorrent && torrentEng) {
        if (torrentEng->HasTask(taskId)) {
            torrentEng->Resume(taskId);
        } else {
            const std::string src = task->GetSourceUrl();
            if (src.rfind("magnet:", 0) == 0) {
                torrentEng->AddMagnetUri(taskId, src, task->GetTargetPath());
            } else {
                torrentEng->AddTorrentFile(taskId, src, task->GetTargetPath());
            }
        }
    }

    return true;
}

bool DownloadManager::PauseTask(const TaskId& taskId) {
    DownloadTaskPtr task;
    DirectDownloaderPtr directDl;
    StreamDownloaderPtr streamDl;
    TorrentEnginePtr torrentEng;
    DownloadState oldState = DownloadState::Queued;

    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = tasks_.find(taskId);
        if (it == tasks_.end()) return false;

        task = it->second;
        oldState = task->GetState();
        if (!task->SetState(DownloadState::Paused)) return false;
        directDl = directDownloader_;
        streamDl = streamDownloader_;
        torrentEng = torrentEngine_;
    }

    Database::Instance().UpdateTaskState(taskId, DownloadState::Paused);
    EventBus::Instance().Publish(TaskStateChangedEvent{taskId, oldState, DownloadState::Paused});

    if (task->GetProtocol() == Protocol::DirectHttp && directDl) {
        directDl->Pause(taskId);
    } else if (task->GetProtocol() == Protocol::MediaStream && streamDl) {
        streamDl->Pause(taskId);
    } else if (task->GetProtocol() == Protocol::BitTorrent && torrentEng) {
        torrentEng->Pause(taskId);
    }

    return true;
}

bool DownloadManager::ResumeTask(const TaskId& taskId) {
    return StartTask(taskId);
}

bool DownloadManager::CancelTask(const TaskId& taskId) {
    DownloadTaskPtr task;
    DirectDownloaderPtr directDl;
    StreamDownloaderPtr streamDl;
    TorrentEnginePtr torrentEng;
    DownloadState oldState = DownloadState::Queued;

    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = tasks_.find(taskId);
        if (it == tasks_.end()) return false;

        task = it->second;
        oldState = task->GetState();
        task->SetState(DownloadState::Paused);
        directDl = directDownloader_;
        streamDl = streamDownloader_;
        torrentEng = torrentEngine_;
    }

    if (task->GetProtocol() == Protocol::DirectHttp && directDl) {
        directDl->Cancel(taskId);
    } else if (task->GetProtocol() == Protocol::MediaStream && streamDl) {
        streamDl->Cancel(taskId);
    } else if (task->GetProtocol() == Protocol::BitTorrent && torrentEng) {
        torrentEng->Cancel(taskId);
    }

    Database::Instance().UpdateTaskState(taskId, DownloadState::Paused);
    EventBus::Instance().Publish(TaskStateChangedEvent{taskId, oldState, DownloadState::Paused});
    return true;
}

bool DownloadManager::DeleteTask(const TaskId& taskId, bool deleteFileFromDisk) {
    DownloadTaskPtr task;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = tasks_.find(taskId);
        if (it == tasks_.end()) return false;
        task = it->second;
    }

    Protocol proto = task->GetProtocol();
    std::string targetPath = task->GetTargetPath();

    if (proto == Protocol::DirectHttp && directDownloader_) {
        directDownloader_->Cancel(taskId);
    } else if (proto == Protocol::MediaStream && streamDownloader_) {
        streamDownloader_->Cancel(taskId);
    } else if (proto == Protocol::BitTorrent && torrentEngine_) {
        torrentEngine_->Cancel(taskId, deleteFileFromDisk);
    }

    if (deleteFileFromDisk && proto != Protocol::BitTorrent && !targetPath.empty()) {
        std::error_code ec;
        std::filesystem::path tp = std::filesystem::u8path(targetPath);
        std::filesystem::remove(tp, ec);
        std::filesystem::remove(std::filesystem::u8path(targetPath + ".dope.part"), ec);
        std::filesystem::remove(std::filesystem::u8path(targetPath + ".part"), ec);
        std::filesystem::remove(std::filesystem::u8path(targetPath + ".ytdl"), ec);

        std::filesystem::path parent = tp.has_parent_path() ? tp.parent_path() : std::filesystem::path(".");
        std::filesystem::path partsRoot = parent / ".dope_parts";
        std::filesystem::path taskSegDir = partsRoot / std::filesystem::u8path(taskId);
        std::filesystem::remove_all(taskSegDir, ec);
        if (std::filesystem::exists(partsRoot, ec) && std::filesystem::is_empty(partsRoot, ec)) {
            std::filesystem::remove(partsRoot, ec);
        }
    }

    Database::Instance().DeleteTorrentResumeData(taskId);
    Database::Instance().ClearSegments(taskId);
    Database::Instance().DeleteTask(taskId);

    {
        std::lock_guard<std::mutex> lock(mtx_);
        tasks_.erase(taskId);
    }

    EventBus::Instance().Publish(TaskRemovedEvent{taskId});
    DOPE_LOG_INFO("DownloadManager", std::string("Deleted task [") + taskId + "]" + (deleteFileFromDisk ? " (and files from disk)" : ""));
    return true;
}

int DownloadManager::DeleteCompletedTasks(bool deleteFilesFromDisk) {
    std::vector<TaskId> ids;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        for (const auto& [id, task] : tasks_) {
            if (task && task->GetState() == DownloadState::Completed) {
                ids.push_back(id);
            }
        }
    }
    int count = 0;
    for (const auto& id : ids) {
        if (DeleteTask(id, deleteFilesFromDisk)) ++count;
    }
    return count;
}

int DownloadManager::DeleteFailedTasks(bool deleteFilesFromDisk) {
    std::vector<TaskId> ids;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        for (const auto& [id, task] : tasks_) {
            if (task && task->GetState() == DownloadState::Error) {
                ids.push_back(id);
            }
        }
    }
    int count = 0;
    for (const auto& id : ids) {
        if (DeleteTask(id, deleteFilesFromDisk)) ++count;
    }
    return count;
}

void DownloadManager::PauseAllTasks() {
    std::vector<TaskId> ids;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        for (const auto& [id, task] : tasks_) {
            if (!task) continue;
            auto st = task->GetState();
            if (st == DownloadState::Downloading || st == DownloadState::Connecting ||
                st == DownloadState::Queued || st == DownloadState::FetchingMetadata ||
                st == DownloadState::Seeding) {
                ids.push_back(id);
            }
        }
    }
    for (const auto& id : ids) {
        PauseTask(id);
    }
}

void DownloadManager::ResumeAllTasks() {
    std::vector<TaskId> ids;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        for (const auto& [id, task] : tasks_) {
            if (!task) continue;
            auto st = task->GetState();
            if (st == DownloadState::Paused || st == DownloadState::Queued || st == DownloadState::Error) {
                ids.push_back(id);
            }
        }
    }
    for (const auto& id : ids) {
        StartTask(id);
    }
}

void DownloadManager::SetGlobalSpeedLimit(uint64_t downloadBps, uint64_t uploadBps) {
    Config::Instance().SetInt("network.global_download_limit", static_cast<int64_t>(downloadBps));
    Config::Instance().SetInt("network.global_upload_limit", static_cast<int64_t>(uploadBps));
    if (Database::Instance().IsOpen()) {
        Database::Instance().SetConfigValue("network.global_download_limit", std::to_string(downloadBps));
        Database::Instance().SetConfigValue("network.global_upload_limit", std::to_string(uploadBps));
    }
    if (directDownloader_) directDownloader_->SetGlobalSpeedLimit(downloadBps);
    if (streamDownloader_) streamDownloader_->SetGlobalSpeedLimit(downloadBps);
    if (torrentEngine_) torrentEngine_->SetGlobalLimits(static_cast<int>(downloadBps), static_cast<int>(uploadBps));
}

void DownloadManager::SetTaskSpeedLimit(const TaskId& taskId, uint64_t downloadBps) {
    auto task = GetTask(taskId);
    if (!task) return;
    task->SetSpeedLimit(downloadBps);
    if (Database::Instance().IsOpen()) {
        Database::Instance().SaveTask(task);
    }
    if (task->GetProtocol() == Protocol::DirectHttp && directDownloader_) {
        directDownloader_->SetTaskSpeedLimit(taskId, downloadBps);
    } else if (task->GetProtocol() == Protocol::BitTorrent && torrentEngine_) {
        torrentEngine_->SetTaskLimits(taskId, static_cast<int>(downloadBps), 0);
    }
}

bool DownloadManager::RefreshTaskUrl(const TaskId& taskId, const std::string& newUrl) {
    auto task = GetTask(taskId);
    if (!task || newUrl.empty()) return false;
    if (task->GetProtocol() == Protocol::DirectHttp && directDownloader_) {
        if (directDownloader_->RefreshUrl(taskId, newUrl)) {
            return true;
        }
    }
    task->SetSourceUrl(newUrl);
    if (Database::Instance().IsOpen()) {
        Database::Instance().UpdateTaskSourceUrl(taskId, newUrl);
    }
    return StartTask(taskId);
}

DownloadTaskPtr DownloadManager::GetTask(const TaskId& taskId) const {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasks_.find(taskId);
    return (it != tasks_.end()) ? it->second : nullptr;
}

std::vector<DownloadTaskPtr> DownloadManager::GetAllTasks() const {
    std::lock_guard<std::mutex> lock(mtx_);
    std::vector<DownloadTaskPtr> res;
    res.reserve(tasks_.size());
    for (const auto& [_, task] : tasks_) {
        res.push_back(task);
    }
    return res;
}

void DownloadManager::SetDirectDownloader(DirectDownloaderPtr downloader) {
    std::lock_guard<std::mutex> lock(mtx_);
    directDownloader_ = std::move(downloader);
}

DirectDownloaderPtr DownloadManager::GetDirectDownloader() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return directDownloader_;
}

void DownloadManager::SetTorrentEngine(TorrentEnginePtr torrentEngine) {
    std::lock_guard<std::mutex> lock(mtx_);
    torrentEngine_ = std::move(torrentEngine);
}

TorrentEnginePtr DownloadManager::GetTorrentEngine() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return torrentEngine_;
}

void DownloadManager::SetMediaDetector(MediaDetectorPtr mediaDetector) {
    std::lock_guard<std::mutex> lock(mtx_);
    mediaDetector_ = std::move(mediaDetector);
}

MediaDetectorPtr DownloadManager::GetMediaDetector() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return mediaDetector_;
}

void DownloadManager::SetStreamDownloader(StreamDownloaderPtr streamDownloader) {
    std::lock_guard<std::mutex> lock(mtx_);
    streamDownloader_ = std::move(streamDownloader);
}

StreamDownloaderPtr DownloadManager::GetStreamDownloader() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return streamDownloader_;
}

void DownloadManager::SetBrowserBridge(BrowserBridgePtr browserBridge) {
    std::lock_guard<std::mutex> lock(mtx_);
    browserBridge_ = std::move(browserBridge);
}

BrowserBridgePtr DownloadManager::GetBrowserBridge() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return browserBridge_;
}

} // namespace dope
