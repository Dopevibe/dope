#include "TorrentEngine.hpp"
#include "core/DownloadManager.hpp"
#include "common/EventBus.hpp"
#include "common/Version.hpp"
#include "db/Database.hpp"
#include <libtorrent/hex.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/announce_entry.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/bencode.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>

namespace dope {

namespace {
std::string NormalizeHashHex(std::string h) {
    std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return h;
}
} // namespace

TorrentEngine::TorrentEngine() = default;

TorrentEngine::~TorrentEngine() {
    Shutdown();
}

bool TorrentEngine::Initialize(uint16_t listenPort, bool enableDht, bool enablePex) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (session_) {
        DOPE_LOG_INFO("TorrentEngine", "TorrentEngine already initialized.");
        return true;
    }

    try {
        lt::settings_pack pack;
        pack.set_str(lt::settings_pack::user_agent, DOPE_USER_AGENT);
        std::string ifaces = "0.0.0.0:" + std::to_string(listenPort) + ",[::]:" + std::to_string(listenPort);
        pack.set_str(lt::settings_pack::listen_interfaces, ifaces);
        pack.set_bool(lt::settings_pack::enable_dht, enableDht);
        pack.set_bool(lt::settings_pack::enable_lsd, true);
        pack.set_bool(lt::settings_pack::enable_upnp, true);
        pack.set_bool(lt::settings_pack::enable_natpmp, true);
        pack.set_bool(lt::settings_pack::announce_to_all_tiers, true);
        pack.set_bool(lt::settings_pack::announce_to_all_trackers, true);
        pack.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
        pack.set_int(lt::settings_pack::connections_limit, 500);
        pack.set_int(lt::settings_pack::active_downloads, 20);
        pack.set_int(lt::settings_pack::active_seeds, 50);
        pack.set_int(lt::settings_pack::active_limit, 80);
        pack.set_int(lt::settings_pack::unchoke_slots_limit, 20);
        pack.set_int(lt::settings_pack::recv_socket_buffer_size, 2 * 1024 * 1024);
        pack.set_int(lt::settings_pack::send_socket_buffer_size, 2 * 1024 * 1024);
        pack.set_int(lt::settings_pack::send_buffer_watermark, 2 * 1024 * 1024);
        pack.set_int(lt::settings_pack::send_buffer_low_watermark, 512 * 1024);
        pack.set_int(lt::settings_pack::send_buffer_watermark_factor, 150);
        pack.set_int(lt::settings_pack::mixed_mode_algorithm, lt::settings_pack::prefer_tcp);
        pack.set_int(lt::settings_pack::choking_algorithm, lt::settings_pack::rate_based_choker);
        pack.set_int(lt::settings_pack::seed_choking_algorithm, lt::settings_pack::fastest_upload);
        pack.set_bool(lt::settings_pack::enable_incoming_utp, true);
        pack.set_bool(lt::settings_pack::enable_outgoing_utp, true);
        pack.set_bool(lt::settings_pack::enable_incoming_tcp, true);
        pack.set_bool(lt::settings_pack::enable_outgoing_tcp, true);
        pack.set_int(lt::settings_pack::in_enc_policy, lt::settings_pack::pe_enabled);
        pack.set_int(lt::settings_pack::out_enc_policy, lt::settings_pack::pe_enabled);
        pack.set_int(lt::settings_pack::alert_mask,
            lt::alert_category::error |
            lt::alert_category::status |
            lt::alert_category::storage |
            lt::alert_category::tracker |
            lt::alert_category::connect |
            lt::alert_category::peer |
            lt::alert_category::dht);

        session_ = std::make_unique<lt::session>(pack);
        running_ = true;
        alertThread_ = std::thread(&TorrentEngine::AlertWorkerThread, this);

        DOPE_LOG_INFO("TorrentEngine", "libtorrent 2.0.x session initialized on port " + std::to_string(listenPort) +
                                      " (DHT: " + (enableDht ? "ON" : "OFF") + ", PEX: " + (enablePex ? "ON" : "OFF") + ")");
        return true;
    } catch (const std::exception& e) {
        DOPE_LOG_ERROR("TorrentEngine", std::string("Failed to initialize libtorrent: ") + e.what());
        return false;
    }
}

void TorrentEngine::Shutdown() {
    if (!running_.exchange(false)) {
        return;
    }

    DOPE_LOG_INFO("TorrentEngine", "Shutting down TorrentEngine...");

    if (session_) {
        // Request resume data save for all active torrents before closing & drop preview handles
        std::lock_guard<std::mutex> lock(mtx_);
        for (auto& [hash, ph] : previewHandlesByHash_) {
            if (ph.is_valid()) {
                session_->remove_torrent(ph, lt::session::delete_files);
            }
        }
        previewHandlesByHash_.clear();
        for (auto& [taskId, entry] : tasksById_) {
            if (entry.handle.is_valid()) {
                entry.handle.save_resume_data(lt::torrent_handle::save_info_dict);
            }
        }
    }

    if (alertThread_.joinable()) {
        alertThread_.join();
    }

    {
        std::lock_guard<std::mutex> lock(mtx_);
        tasksById_.clear();
        taskByHashHex_.clear();
        previewHandlesByHash_.clear();
        cachedMetadataByHash_.clear();
        session_.reset();
    }

    DOPE_LOG_INFO("TorrentEngine", "TorrentEngine cleanly terminated.");
}

std::string TorrentEngine::SanitizeRelativePath(const std::string& rawPath) const {
    std::string path = rawPath;
    for (char& c : path) {
        if (c == '\\') c = '/';
    }
    if (path.size() >= 2 && path[1] == ':') {
        path = path.substr(2);
    }
    while (!path.empty() && (path.front() == '/' || path.front() == '.')) {
        if (path.rfind("./", 0) == 0) {
            path = path.substr(2);
        } else if (path.rfind("../", 0) == 0) {
            path = path.substr(3);
        } else if (path.front() == '/') {
            path = path.substr(1);
        } else {
            break;
        }
    }
    std::string safe;
    std::stringstream ss(path);
    std::string segment;
    while (std::getline(ss, segment, '/')) {
        if (segment.empty() || segment == ".") continue;
        if (segment == "..") continue;
        if (!safe.empty()) safe += "/";
        safe += segment;
    }
    return safe.empty() ? "download.bin" : safe;
}

bool TorrentEngine::AddTorrentFile(const TaskId& taskId, const std::string& torrentFilePath, const std::string& savePath, bool sequential) {
    std::string resolvedName;
    std::string hashHex;
    uint64_t totalBytes = 0;

    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (!session_) {
            DOPE_LOG_ERROR("TorrentEngine", "AddTorrentFile failed: session not initialized.");
            return false;
        }

        try {
            lt::error_code ec;
            lt::torrent_info ti(torrentFilePath, ec);
            if (ec) {
                DOPE_LOG_ERROR("TorrentEngine", "Failed to parse torrent file '" + torrentFilePath + "': " + ec.message());
                return false;
            }

            std::filesystem::create_directories(std::filesystem::u8path(savePath));

            lt::add_torrent_params p;
            p.ti = std::make_shared<lt::torrent_info>(std::move(ti));
            p.save_path = savePath;

            {
                std::stringstream hss;
                hss << p.ti->info_hashes().v1;
                std::string candidateHash = NormalizeHashHex(hss.str());
                auto dupIt = taskByHashHex_.find(candidateHash);
                if (dupIt != taskByHashHex_.end() && dupIt->second != taskId) {
                    DOPE_LOG_WARN("TorrentEngine", "Duplicate torrent info_hash ignored: " + candidateHash + " (existing task " + dupIt->second + ")");
                    return false;
                }
                auto prevIt = previewHandlesByHash_.find(candidateHash);
                if (prevIt != previewHandlesByHash_.end()) {
                    if (prevIt->second.is_valid()) {
                        session_->remove_torrent(prevIt->second, lt::session::delete_files);
                    }
                    previewHandlesByHash_.erase(prevIt);
                }
            }

            // Check for cached fastresume data in SQLite
            std::string cachedHash, cachedMag;
            std::vector<uint8_t> resumeBlob;
            if (Database::Instance().LoadTorrentResumeData(taskId, cachedHash, cachedMag, resumeBlob) && !resumeBlob.empty()) {
                lt::error_code rec;
                lt::add_torrent_params rp = lt::read_resume_data(
                    lt::span<char const>(reinterpret_cast<const char*>(resumeBlob.data()), resumeBlob.size()), rec);
                if (!rec) {
                    p = std::move(rp);
                    p.save_path = savePath;
                    DOPE_LOG_INFO("TorrentEngine", "Loaded fastresume data for task " + taskId);
                }
            }

            lt::torrent_handle handle = session_->add_torrent(p, ec);
            if (ec) {
                DOPE_LOG_ERROR("TorrentEngine", "session::add_torrent failed: " + ec.message());
                return false;
            }

            if (sequential) {
                handle.set_flags(lt::torrent_flags::sequential_download);
            }

            std::stringstream ss;
            ss << handle.info_hashes().v1;
            hashHex = NormalizeHashHex(ss.str());

            if (auto tf = handle.torrent_file()) {
                resolvedName = tf->name();
                totalBytes = static_cast<uint64_t>(std::max<int64_t>(0, tf->total_size()));
            }

            TaskHandleEntry entry;
            entry.taskId = taskId;
            entry.handle = handle;
            entry.source = torrentFilePath;
            entry.savePath = savePath;
            entry.isMagnet = false;
            entry.sequential = sequential;
            entry.infoHash = hashHex;

            tasksById_[taskId] = entry;
            taskByHashHex_[hashHex] = taskId;
        } catch (const std::exception& e) {
            DOPE_LOG_ERROR("TorrentEngine", std::string("AddTorrentFile exception: ") + e.what());
            return false;
        }
    }

    // Update DownloadTask OUTSIDE mtx_ to eliminate lock-order / re-entry deadlocks
    auto task = DownloadManager::Instance().GetTask(taskId);
    if (task) {
        if (!resolvedName.empty()) task->SetFileName(resolvedName);
        task->SetStorageMode("BitTorrent Swarm");
        task->SetResumeCapable(1);
        if (totalBytes > 0) {
            auto prog = task->GetProgress();
            prog.totalBytes = totalBytes;
            task->SetProgress(prog);
        }
        auto oldState = task->GetState();
        task->SetState(DownloadState::Downloading);
        if (Database::Instance().IsOpen()) {
            Database::Instance().SaveTask(task);
        }
        EventBus::Instance().Publish(TaskStateChangedEvent{taskId, oldState, DownloadState::Downloading});
    }

    DOPE_LOG_INFO("TorrentEngine", "Added torrent task " + taskId + " [" + hashHex + "] (" +
                                  (sequential ? "Sequential mode" : "Rarest-first mode") + ")");
    return true;
}

bool TorrentEngine::AddMagnetUri(const TaskId& taskId, const std::string& magnetUri, const std::string& savePath, bool sequential) {
    std::string magnetName;
    std::string hashHex;
    uint64_t knownTotalBytes = 0;
    bool hasInstantMetadata = false;

    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (!session_) {
            DOPE_LOG_ERROR("TorrentEngine", "AddMagnetUri failed: session not initialized.");
            return false;
        }

        try {
            lt::error_code ec;
            lt::add_torrent_params p = lt::parse_magnet_uri(magnetUri, ec);
            if (ec) {
                DOPE_LOG_ERROR("TorrentEngine", "Failed to parse magnet URI: " + ec.message());
                return false;
            }

            std::stringstream hss;
            hss << p.info_hashes.v1;
            std::string candidateHash = NormalizeHashHex(hss.str());
            auto dupIt = taskByHashHex_.find(candidateHash);
            if (dupIt != taskByHashHex_.end() && dupIt->second != taskId) {
                DOPE_LOG_WARN("TorrentEngine", "Duplicate magnet info_hash ignored: " + candidateHash + " (existing task " + dupIt->second + ")");
                return false;
            }

            // Tear down any active live metadata preview handle before adding the real torrent
            auto prevIt = previewHandlesByHash_.find(candidateHash);
            if (prevIt != previewHandlesByHash_.end()) {
                if (prevIt->second.is_valid()) {
                    if (auto ti = prevIt->second.torrent_file()) {
                        cachedMetadataByHash_[candidateHash] = ti;
                    }
                    session_->remove_torrent(prevIt->second, lt::session::delete_files);
                }
                previewHandlesByHash_.erase(prevIt);
            }

            // Inject cached metadata from live preview so download starts IMMEDIATELY with zero second metadata wait!
            auto cacheIt = cachedMetadataByHash_.find(candidateHash);
            if (cacheIt != cachedMetadataByHash_.end() && cacheIt->second) {
                p.ti = std::make_shared<lt::torrent_info>(*cacheIt->second);
                hasInstantMetadata = true;
                knownTotalBytes = static_cast<uint64_t>(std::max<int64_t>(0, p.ti->total_size()));
                if (!p.ti->name().empty()) magnetName = p.ti->name();
            }

            if (magnetName.empty()) magnetName = p.name;
            std::filesystem::create_directories(std::filesystem::u8path(savePath));
            p.save_path = savePath;

            // Check for cached fastresume data
            std::string cachedHash, cachedMag;
            std::vector<uint8_t> resumeBlob;
            if (Database::Instance().LoadTorrentResumeData(taskId, cachedHash, cachedMag, resumeBlob) && !resumeBlob.empty()) {
                lt::error_code rec;
                lt::add_torrent_params rp = lt::read_resume_data(
                    lt::span<char const>(reinterpret_cast<const char*>(resumeBlob.data()), resumeBlob.size()), rec);
                if (!rec) {
                    p = std::move(rp);
                    p.save_path = savePath;
                    DOPE_LOG_INFO("TorrentEngine", "Restored magnet task with fastresume: " + taskId);
                }
            }

            lt::torrent_handle handle = session_->add_torrent(p, ec);
            if (ec) {
                DOPE_LOG_ERROR("TorrentEngine", "session::add_torrent (magnet) failed: " + ec.message());
                return false;
            }

            if (sequential) {
                handle.set_flags(lt::torrent_flags::sequential_download);
            }

            std::stringstream ss;
            ss << handle.info_hashes().v1;
            hashHex = NormalizeHashHex(ss.str());

            if (auto tf = handle.torrent_file()) {
                hasInstantMetadata = true;
                if (!tf->name().empty()) magnetName = tf->name();
                knownTotalBytes = static_cast<uint64_t>(std::max<int64_t>(0, tf->total_size()));
            }

            TaskHandleEntry entry;
            entry.taskId = taskId;
            entry.handle = handle;
            entry.source = magnetUri;
            entry.savePath = savePath;
            entry.isMagnet = true;
            entry.sequential = sequential;
            entry.infoHash = hashHex;

            tasksById_[taskId] = entry;
            taskByHashHex_[hashHex] = taskId;
        } catch (const std::exception& e) {
            DOPE_LOG_ERROR("TorrentEngine", std::string("AddMagnetUri exception: ") + e.what());
            return false;
        }
    }

    // Update DownloadTask OUTSIDE mtx_ (fixes magnet paste Not Responding deadlock)
    auto task = DownloadManager::Instance().GetTask(taskId);
    if (task) {
        if (!magnetName.empty()) {
            task->SetFileName(magnetName);
        }
        task->SetStorageMode("BitTorrent Swarm");
        task->SetResumeCapable(1);
        if (knownTotalBytes > 0) {
            auto prog = task->GetProgress();
            prog.totalBytes = knownTotalBytes;
            task->SetProgress(prog);
        }
        auto oldState = task->GetState();
        DownloadState nextState = hasInstantMetadata ? DownloadState::Downloading : DownloadState::FetchingMetadata;
        task->SetState(nextState);
        if (Database::Instance().IsOpen()) {
            Database::Instance().SaveTask(task);
        }
        EventBus::Instance().Publish(TaskStateChangedEvent{taskId, oldState, nextState});
    }

    DOPE_LOG_INFO("TorrentEngine", "Added magnet task " + taskId + " [" + hashHex + "] -> " +
                                  (hasInstantMetadata ? "Downloading (cached preview metadata)" : "FetchingMetadata"));
    return true;
}

bool TorrentEngine::Pause(const TaskId& taskId) {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = tasksById_.find(taskId);
        if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;

        it->second.handle.unset_flags(lt::torrent_flags::auto_managed);
        it->second.handle.pause();
        it->second.handle.save_resume_data(lt::torrent_handle::save_info_dict);
    }

    auto task = DownloadManager::Instance().GetTask(taskId);
    if (task) {
        auto oldState = task->GetState();
        task->ForceState(DownloadState::Paused);
        EventBus::Instance().Publish(TaskStateChangedEvent{taskId, oldState, DownloadState::Paused});
    }
    return true;
}

bool TorrentEngine::Resume(const TaskId& taskId) {
    bool isSeeding = false;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = tasksById_.find(taskId);
        if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;

        it->second.handle.set_flags(lt::torrent_flags::auto_managed);
        it->second.handle.resume();
        isSeeding = it->second.handle.status().is_seeding;
    }

    auto task = DownloadManager::Instance().GetTask(taskId);
    if (task) {
        auto oldState = task->GetState();
        auto newState = isSeeding ? DownloadState::Seeding : DownloadState::Downloading;
        task->ForceState(newState);
        EventBus::Instance().Publish(TaskStateChangedEvent{taskId, oldState, newState});
    }
    return true;
}

bool TorrentEngine::Cancel(const TaskId& taskId, bool deleteFiles) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end()) return false;

    if (it->second.handle.is_valid() && session_) {
        session_->remove_torrent(it->second.handle, deleteFiles ? lt::session::delete_files : lt::remove_flags_t{});
    }

    taskByHashHex_.erase(it->second.infoHash);
    tasksById_.erase(it);

    if (deleteFiles) {
        Database::Instance().DeleteTorrentResumeData(taskId);
    }
    return true;
}

bool TorrentEngine::SetSequentialDownload(const TaskId& taskId, bool sequential) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;

    it->second.sequential = sequential;
    if (sequential) {
        it->second.handle.set_flags(lt::torrent_flags::sequential_download);
    } else {
        it->second.handle.unset_flags(lt::torrent_flags::sequential_download);
    }
    return true;
}

bool TorrentEngine::SetFilePriorities(const TaskId& taskId, const std::vector<int>& priorities) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;

    std::vector<lt::download_priority_t> ltPrios;
    ltPrios.reserve(priorities.size());
    for (int p : priorities) {
        ltPrios.push_back(lt::download_priority_t(static_cast<uint8_t>(std::clamp(p, 0, 7))));
    }
    it->second.handle.prioritize_files(ltPrios);
    return true;
}

bool TorrentEngine::ForceRecheck(const TaskId& taskId) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;

    it->second.handle.force_recheck();
    return true;
}

bool TorrentEngine::ForceReannounce(const TaskId& taskId) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;

    it->second.handle.force_reannounce(0, -1, lt::torrent_handle::ignore_min_interval);
    it->second.handle.force_dht_announce();
    return true;
}

bool TorrentEngine::ForceStart(const TaskId& taskId) {
    bool isSeeding = false;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = tasksById_.find(taskId);
        if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;

        it->second.handle.unset_flags(lt::torrent_flags::auto_managed);
        it->second.handle.resume();
        isSeeding = it->second.handle.status().is_seeding;
    }
    auto task = DownloadManager::Instance().GetTask(taskId);
    if (task) {
        auto oldState = task->GetState();
        auto newState = isSeeding ? DownloadState::Seeding : DownloadState::Downloading;
        task->ForceState(newState);
        EventBus::Instance().Publish(TaskStateChangedEvent{taskId, oldState, newState});
    }
    return true;
}

bool TorrentEngine::SetFirstLastPiecePriority(const TaskId& taskId, bool enabled) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;

    auto ti = it->second.handle.torrent_file();
    if (!ti) return false;

    const auto& fs = ti->files();
    lt::download_priority_t prio = enabled ? lt::top_priority : lt::default_priority;
    for (int i = 0; i < fs.num_files(); ++i) {
        auto range = ti->map_file(lt::file_index_t(i), 0, 1);
        it->second.handle.piece_priority(range.piece, prio);
        if (fs.file_size(lt::file_index_t(i)) > 1) {
            auto endRange = ti->map_file(lt::file_index_t(i), fs.file_size(lt::file_index_t(i)) - 1, 1);
            it->second.handle.piece_priority(endRange.piece, prio);
        }
    }
    return true;
}

bool TorrentEngine::MoveStorage(const TaskId& taskId, const std::string& newSavePath) {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = tasksById_.find(taskId);
        if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(newSavePath), ec);
        it->second.handle.move_storage(newSavePath, lt::move_flags_t::always_replace_files);
        it->second.savePath = newSavePath;
    }
    auto task = DownloadManager::Instance().GetTask(taskId);
    if (task) {
        task->SetTargetPath(newSavePath);
        if (Database::Instance().IsOpen()) {
            Database::Instance().SaveTask(task);
        }
    }
    return true;
}

bool TorrentEngine::RenameFile(const TaskId& taskId, int fileIndex, const std::string& newRelativePath) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;
    std::string clean = SanitizeRelativePath(newRelativePath);
    it->second.handle.rename_file(lt::file_index_t(fileIndex), clean);
    return true;
}

bool TorrentEngine::SetTrackers(const TaskId& taskId, const std::vector<std::string>& trackerUrls) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;
    std::vector<lt::announce_entry> entries;
    int tier = 0;
    for (const auto& u : trackerUrls) {
        if (u.empty()) continue;
        lt::announce_entry ae(u);
        ae.tier = static_cast<uint8_t>(std::min(tier++, 255));
        entries.push_back(std::move(ae));
    }
    it->second.handle.replace_trackers(entries);
    it->second.handle.force_reannounce();
    return true;
}

bool TorrentEngine::ExportTorrentFile(const TaskId& taskId, const std::string& outputPath) const {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;
    auto ti = it->second.handle.torrent_file();
    if (!ti) return false;
    try {
        lt::create_torrent ct(*ti);
        std::ofstream out(std::filesystem::u8path(outputPath), std::ios::binary);
        if (!out) return false;
        lt::bencode(std::ostream_iterator<char>(out), ct.generate());
        return true;
    } catch (...) {
        return false;
    }
}

std::string TorrentEngine::GetMagnetUri(const TaskId& taskId) const {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return {};
    return lt::make_magnet_uri(it->second.handle);
}

TorrentPreviewInfo TorrentEngine::InspectTorrentFile(const std::string& torrentFilePath) {
    TorrentPreviewInfo info;
    try {
        lt::error_code ec;
        lt::torrent_info ti(torrentFilePath, ec);
        if (ec) {
            info.errorMessage = ec.message();
            return info;
        }
        info.valid = true;
        info.hasMetadata = true;
        info.name = ti.name();
        std::stringstream ss;
        ss << ti.info_hashes().v1;
        info.infoHash = NormalizeHashHex(ss.str());
        info.comment = ti.comment();
        info.totalBytes = static_cast<uint64_t>(std::max<int64_t>(0, ti.total_size()));
        info.numPieces = ti.num_pieces();
        info.pieceLength = ti.piece_length();
        const auto& fs = ti.files();
        info.files.reserve(fs.num_files());
        for (int i = 0; i < fs.num_files(); ++i) {
            TorrentFileInfo fi;
            fi.index = i;
            fi.path = fs.file_path(lt::file_index_t(i));
            fi.size = static_cast<uint64_t>(std::max<int64_t>(0, fs.file_size(lt::file_index_t(i))));
            fi.priority = 4;
            info.files.push_back(std::move(fi));
        }
    } catch (const std::exception& e) {
        info.errorMessage = e.what();
    }
    return info;
}

TorrentPreviewInfo TorrentEngine::InspectMagnetUri(const std::string& magnetUri) {
    TorrentPreviewInfo info;
    try {
        lt::error_code ec;
        lt::add_torrent_params p = lt::parse_magnet_uri(magnetUri, ec);
        if (ec) {
            info.errorMessage = ec.message();
            return info;
        }
        info.valid = true;
        info.hasMetadata = false;
        info.name = p.name.empty() ? "Fetching magnet metadata..." : p.name;
        std::stringstream ss;
        ss << p.info_hashes.v1;
        info.infoHash = NormalizeHashHex(ss.str());
    } catch (const std::exception& e) {
        info.errorMessage = e.what();
    }
    return info;
}

TaskId TorrentEngine::FindTaskByInfoHash(const std::string& infoHashHex) const {
    std::string norm = NormalizeHashHex(infoHashHex);
    if (norm.empty()) return {};
    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = taskByHashHex_.find(norm);
        if (it != taskByHashHex_.end()) {
            return it->second;
        }
    }
    // Also check persisted/paused BitTorrent tasks in DownloadManager that haven't been loaded into session yet
    auto allTasks = DownloadManager::Instance().GetAllTasks();
    for (const auto& t : allTasks) {
        if (!t || t->GetProtocol() != Protocol::BitTorrent) continue;
        const std::string src = t->GetSourceUrl();
        if (src.rfind("magnet:", 0) == 0) {
            auto parsed = InspectMagnetUri(src);
            if (parsed.valid && NormalizeHashHex(parsed.infoHash) == norm) {
                return t->GetId();
            }
        } else if (!src.empty()) {
            auto parsed = InspectTorrentFile(src);
            if (parsed.valid && NormalizeHashHex(parsed.infoHash) == norm) {
                return t->GetId();
            }
        }
    }
    return {};
}

bool TorrentEngine::MergeTrackersFromSource(const TaskId& existingTaskId, const std::string& source) {
    std::vector<std::string> trackersToAdd;
    try {
        lt::error_code ec;
        if (source.rfind("magnet:", 0) == 0) {
            lt::add_torrent_params p = lt::parse_magnet_uri(source, ec);
            if (!ec) trackersToAdd = p.trackers;
        } else {
            lt::torrent_info ti(source, ec);
            if (!ec) {
                for (const auto& tr : ti.trackers()) {
                    trackersToAdd.push_back(tr.url);
                }
            }
        }
    } catch (...) {}

    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(existingTaskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return false;

    int added = 0;
    for (const auto& url : trackersToAdd) {
        if (url.empty()) continue;
        lt::announce_entry ae(url);
        it->second.handle.add_tracker(ae);
        ++added;
    }
    it->second.handle.force_reannounce();
    DOPE_LOG_INFO("TorrentEngine", "Merged " + std::to_string(added) + " trackers into existing task " + existingTaskId);
    return true;
}

std::string TorrentEngine::StartMetadataPreview(const std::string& magnetUri) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!session_) return {};

    try {
        lt::error_code ec;
        lt::add_torrent_params p = lt::parse_magnet_uri(magnetUri, ec);
        if (ec) return {};

        std::stringstream ss;
        ss << p.info_hashes.v1;
        std::string hashHex = NormalizeHashHex(ss.str());
        if (hashHex.empty()) return {};

        // Already cached or already an active user torrent or already previewing
        if (cachedMetadataByHash_.count(hashHex) || taskByHashHex_.count(hashHex) || previewHandlesByHash_.count(hashHex)) {
            return hashHex;
        }

        auto previewDir = std::filesystem::temp_directory_path() / "dope_meta_preview";
        std::filesystem::create_directories(previewDir);
        p.save_path = previewDir.string();
        // upload_mode + default_dont_download lets DHT/trackers/peers exchange metadata while writing ZERO payload bytes to disk!
        p.flags |= lt::torrent_flags::upload_mode | lt::torrent_flags::default_dont_download;
        p.flags &= ~lt::torrent_flags::paused;
        p.flags &= ~lt::torrent_flags::auto_managed;

        lt::torrent_handle h = session_->add_torrent(p, ec);
        if (ec || !h.is_valid()) {
            DOPE_LOG_WARN("TorrentEngine", "StartMetadataPreview add_torrent warning: " + ec.message());
            return hashHex;
        }
        previewHandlesByHash_[hashHex] = h;
        DOPE_LOG_INFO("TorrentEngine", "Started live metadata preview for magnet [" + hashHex + "]");
        return hashHex;
    } catch (const std::exception& e) {
        DOPE_LOG_WARN("TorrentEngine", std::string("StartMetadataPreview exception: ") + e.what());
        return {};
    }
}

TorrentPreviewInfo TorrentEngine::PollMetadataPreview(const std::string& infoHashHex) const {
    TorrentPreviewInfo info;
    std::string norm = NormalizeHashHex(infoHashHex);
    if (norm.empty()) return info;

    std::lock_guard<std::mutex> lock(mtx_);
    info.infoHash = norm;

    auto fillFromTorrentInfo = [&](const std::shared_ptr<const lt::torrent_info>& ti) {
        if (!ti) return;
        info.valid = true;
        info.hasMetadata = true;
        info.name = ti->name();
        info.comment = ti->comment();
        info.totalBytes = static_cast<uint64_t>(std::max<int64_t>(0, ti->total_size()));
        info.numPieces = ti->num_pieces();
        info.pieceLength = ti->piece_length();
        const auto& fs = ti->files();
        info.files.reserve(fs.num_files());
        for (int i = 0; i < fs.num_files(); ++i) {
            TorrentFileInfo fi;
            fi.index = i;
            fi.path = SanitizeRelativePath(fs.file_path(lt::file_index_t(i)));
            fi.size = static_cast<uint64_t>(std::max<int64_t>(0, fs.file_size(lt::file_index_t(i))));
            fi.priority = 4;
            info.files.push_back(std::move(fi));
        }
    };

    auto cacheIt = cachedMetadataByHash_.find(norm);
    if (cacheIt != cachedMetadataByHash_.end() && cacheIt->second) {
        fillFromTorrentInfo(cacheIt->second);
        return info;
    }

    lt::torrent_handle h;
    auto prevIt = previewHandlesByHash_.find(norm);
    if (prevIt != previewHandlesByHash_.end() && prevIt->second.is_valid()) {
        h = prevIt->second;
    } else {
        auto taskIt = taskByHashHex_.find(norm);
        if (taskIt != taskByHashHex_.end()) {
            auto entryIt = tasksById_.find(taskIt->second);
            if (entryIt != tasksById_.end() && entryIt->second.handle.is_valid()) {
                h = entryIt->second.handle;
            }
        }
    }

    if (!h.is_valid()) return info;

    lt::torrent_status st = h.status();
    info.valid = true;
    info.peersConnected = static_cast<uint32_t>(std::max(0, st.num_peers));
    info.seedsConnected = static_cast<uint32_t>(std::max(0, st.num_seeds));
    if (st.has_metadata) {
        fillFromTorrentInfo(h.torrent_file());
    }
    return info;
}

void TorrentEngine::CancelMetadataPreview(const std::string& infoHashHex) {
    std::string norm = NormalizeHashHex(infoHashHex);
    if (norm.empty()) return;

    std::lock_guard<std::mutex> lock(mtx_);
    auto prevIt = previewHandlesByHash_.find(norm);
    if (prevIt != previewHandlesByHash_.end()) {
        if (prevIt->second.is_valid()) {
            // Preserve resolved torrent_info in memory so AddMagnetUri can start instantly!
            if (auto ti = prevIt->second.torrent_file()) {
                cachedMetadataByHash_[norm] = ti;
            }
            if (session_) {
                session_->remove_torrent(prevIt->second, lt::session::delete_files);
            }
        }
        previewHandlesByHash_.erase(prevIt);
        DOPE_LOG_INFO("TorrentEngine", "Closed live metadata preview handle [" + norm + "]");
    }
}

void TorrentEngine::SetGlobalLimits(int downloadBytesPerSec, int uploadBytesPerSec) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!session_) return;
    lt::settings_pack pack;
    pack.set_int(lt::settings_pack::download_rate_limit, downloadBytesPerSec);
    pack.set_int(lt::settings_pack::upload_rate_limit, uploadBytesPerSec);
    session_->apply_settings(pack);
}

void TorrentEngine::SetTaskLimits(const TaskId& taskId, int downloadBytesPerSec, int uploadBytesPerSec) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return;
    it->second.handle.set_download_limit(downloadBytesPerSec);
    it->second.handle.set_upload_limit(uploadBytesPerSec);
}

bool TorrentEngine::HasTask(const TaskId& taskId) const {
    std::lock_guard<std::mutex> lock(mtx_);
    return tasksById_.find(taskId) != tasksById_.end();
}

TorrentStats TorrentEngine::GetStats(const TaskId& taskId) const {
    std::lock_guard<std::mutex> lock(mtx_);
    TorrentStats stats;
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return stats;

    const auto& h = it->second.handle;
    lt::torrent_status st = h.status();

    stats.infoHash = it->second.infoHash;
    stats.name = st.name;
    stats.savePath = st.save_path;
    stats.magnetUri = lt::make_magnet_uri(h);
    int64_t totalSz = st.total_wanted;
    if (totalSz <= 0 && st.has_metadata) {
        if (auto ti = h.torrent_file()) totalSz = ti->total_size();
    }
    if (totalSz <= 0) totalSz = st.total;
    if (totalSz <= 0) totalSz = st.total_done;
    bool isDone = st.is_seeding || st.is_finished ||
                  st.state == lt::torrent_status::seeding ||
                  st.state == lt::torrent_status::finished;
    int64_t doneSz = (isDone && totalSz > 0) ? totalSz : std::max(st.total_wanted_done, st.total_done);

    stats.totalBytes = static_cast<uint64_t>(std::max<int64_t>(0, totalSz));
    stats.completedBytes = static_cast<uint64_t>(std::max<int64_t>(0, doneSz));
    stats.totalUploadedBytes = static_cast<uint64_t>(std::max<int64_t>(0, st.total_payload_upload));
    stats.downloadSpeedBytesPerSec = isDone ? 0ULL : static_cast<uint64_t>(std::max(0, st.download_payload_rate));
    stats.uploadSpeedBytesPerSec = static_cast<uint64_t>(std::max(0, st.upload_payload_rate));
    stats.shareRatio = (stats.completedBytes > 0) ? (static_cast<double>(stats.totalUploadedBytes) / static_cast<double>(stats.completedBytes)) : 0.0;
    stats.seedCount = st.num_seeds;
    stats.peerCount = st.num_peers;
    stats.totalSeedsInSwarm = static_cast<uint32_t>(std::max(0, st.list_seeds));
    stats.totalPeersInSwarm = static_cast<uint32_t>(std::max(0, st.list_peers));
    stats.numConnections = static_cast<uint32_t>(std::max(0, st.num_connections));
    stats.activeTimeSeconds = std::chrono::duration_cast<std::chrono::seconds>(st.active_duration).count();
    stats.seedingTimeSeconds = std::chrono::duration_cast<std::chrono::seconds>(st.seeding_duration).count();
    if (!isDone && stats.downloadSpeedBytesPerSec > 0 && stats.totalBytes > stats.completedBytes) {
        stats.etaSeconds = static_cast<int64_t>((stats.totalBytes - stats.completedBytes) / stats.downloadSpeedBytesPerSec);
    } else if (isDone) {
        stats.etaSeconds = 0;
    }
    stats.isSequential = it->second.sequential;
    stats.isFinished = isDone;
    stats.isPaused = (st.flags & lt::torrent_flags::paused) != lt::torrent_flags_t{};
    stats.hasMetadata = st.has_metadata;

    if (st.has_metadata) {
        auto ti = h.torrent_file();
        if (ti) {
            stats.totalPieces = ti->num_pieces();
            stats.pieceLength = ti->piece_length();
            stats.completedPieces = st.num_pieces;
        }
    }

    // Piece bitfield
    stats.pieceBitfield.resize(st.pieces.size());
    for (int i = 0; i < st.pieces.size(); ++i) {
        stats.pieceBitfield[i] = st.pieces.get_bit(lt::piece_index_t(i));
    }

    // Availability
    std::vector<int> avail;
    h.piece_availability(avail);
    stats.pieceAvailability = std::move(avail);

    switch (st.state) {
        case lt::torrent_status::checking_files: stats.stateString = "Checking"; break;
        case lt::torrent_status::downloading_metadata: stats.stateString = "FetchingMetadata"; break;
        case lt::torrent_status::downloading: stats.stateString = "Downloading"; break;
        case lt::torrent_status::finished: stats.stateString = "Completed"; break;
        case lt::torrent_status::seeding: stats.stateString = "Seeding"; break;
        case lt::torrent_status::checking_resume_data: stats.stateString = "Checking"; break;
        default: stats.stateString = "Queued"; break;
    }

    return stats;
}

std::vector<PeerInfo> TorrentEngine::GetPeers(const TaskId& taskId) const {
    std::lock_guard<std::mutex> lock(mtx_);
    std::vector<PeerInfo> peers;
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return peers;

    std::vector<lt::peer_info> ltPeers;
    it->second.handle.get_peer_info(ltPeers);

    peers.reserve(ltPeers.size());
    for (const auto& p : ltPeers) {
        PeerInfo pi;
        pi.ip = p.ip.address().to_string();
        pi.port = p.ip.port();
        pi.client = p.client.empty() ? "Unknown Client" : p.client;
        pi.downSpeed = p.down_speed;
        pi.upSpeed = p.up_speed;
        pi.progress = p.progress;

        std::string flags;
        if (p.flags & lt::peer_info::interesting) flags += "d";
        if (p.flags & lt::peer_info::choked) flags += "c";
        if (p.flags & lt::peer_info::remote_interested) flags += "u";
        if (p.flags & lt::peer_info::remote_choked) flags += "C";
        if (p.flags & lt::peer_info::seed) flags += "S";
        if (p.flags & lt::peer_info::utp_socket) flags += "P";
        if (p.flags & lt::peer_info::rc4_encrypted) flags += "E";
        pi.flags = flags.empty() ? "K" : flags;

        peers.push_back(std::move(pi));
    }
    return peers;
}

std::vector<TrackerInfo> TorrentEngine::GetTrackers(const TaskId& taskId) const {
    std::lock_guard<std::mutex> lock(mtx_);
    std::vector<TrackerInfo> trackers;
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return trackers;

    auto announces = it->second.handle.trackers();
    trackers.reserve(announces.size());

    for (const auto& ae : announces) {
        TrackerInfo ti;
        ti.url = ae.url;
        ti.tier = ae.tier;
        ti.status = "Working";

        if (!ae.endpoints.empty()) {
            const auto& ih = ae.endpoints.front().info_hashes[lt::protocol_version::V1];
            ti.message = ih.message;
            ti.seeds = (ih.scrape_complete >= 0) ? ih.scrape_complete : 0;
            ti.peers = (ih.scrape_incomplete >= 0) ? ih.scrape_incomplete : 0;

            if (ih.updating) {
                ti.status = "Updating";
            } else if (ih.last_error) {
                ti.status = "Error: " + ih.last_error.message();
            }
        }

        trackers.push_back(std::move(ti));
    }
    return trackers;
}

std::vector<TorrentFileInfo> TorrentEngine::GetFiles(const TaskId& taskId) const {
    std::lock_guard<std::mutex> lock(mtx_);
    std::vector<TorrentFileInfo> files;
    auto it = tasksById_.find(taskId);
    if (it == tasksById_.end() || !it->second.handle.is_valid()) return files;

    auto ti = it->second.handle.torrent_file();
    if (!ti) return files;

    std::vector<std::int64_t> progress;
    it->second.handle.file_progress(progress);

    auto prios = it->second.handle.get_file_priorities();
    const auto& fs = ti->files();
    int count = fs.num_files();

    files.reserve(count);
    for (int i = 0; i < count; ++i) {
        TorrentFileInfo fi;
        fi.index = i;
        fi.path = SanitizeRelativePath(fs.file_path(lt::file_index_t(i)));
        fi.size = fs.file_size(lt::file_index_t(i));
        fi.completed = (i < static_cast<int>(progress.size())) ? progress[i] : 0;
        fi.progress = (fi.size > 0) ? (static_cast<double>(fi.completed) / static_cast<double>(fi.size)) * 100.0 : 0.0;
        fi.priority = (i < static_cast<int>(prios.size())) ? static_cast<int>(static_cast<uint8_t>(prios[i])) : 4;
        files.push_back(std::move(fi));
    }
    return files;
}

std::vector<int> TorrentEngine::GetPieceAvailability(const TaskId& taskId) const {
    std::lock_guard<std::mutex> lock(mtx_);
    std::vector<int> avail;
    auto it = tasksById_.find(taskId);
    if (it != tasksById_.end() && it->second.handle.is_valid()) {
        it->second.handle.piece_availability(avail);
    }
    return avail;
}

void TorrentEngine::AlertWorkerThread() {
    auto lastStatsSync = std::chrono::steady_clock::now();
    while (running_) {
        std::vector<lt::alert*> alerts;
        session_->pop_alerts(&alerts);
        for (auto* a : alerts) {
            HandleAlert(a);
        }

        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastStatsSync).count() >= 500) {
            lastStatsSync = now;
            std::vector<std::pair<TaskId, lt::torrent_handle>> activeHandles;
            {
                std::lock_guard<std::mutex> lock(mtx_);
                for (const auto& [tid, entry] : tasksById_) {
                    if (entry.handle.is_valid()) {
                        activeHandles.emplace_back(tid, entry.handle);
                    }
                }
            }
            for (const auto& [tid, handle] : activeHandles) {
                auto task = DownloadManager::Instance().GetTask(tid);
                if (!task) continue;
                lt::torrent_status st = handle.status();
                TaskProgress prog = task->GetProgress();

                int64_t totalSz = st.total_wanted;
                if (totalSz <= 0 && st.has_metadata) {
                    if (auto ti = handle.torrent_file()) {
                        totalSz = ti->total_size();
                    }
                }
                if (totalSz <= 0) totalSz = st.total;
                if (totalSz <= 0) totalSz = st.total_done;

                bool isDone = st.is_seeding || st.is_finished ||
                              st.state == lt::torrent_status::seeding ||
                              st.state == lt::torrent_status::finished;
                int64_t doneSz = (isDone && totalSz > 0) ? totalSz : std::max(st.total_wanted_done, st.total_done);

                if (totalSz > 0) {
                    prog.totalBytes = static_cast<uint64_t>(totalSz);
                }
                prog.completedBytes = static_cast<uint64_t>(std::max<int64_t>(0, doneSz));
                // Report actual BitTorrent payload rates (excludes 100-400 B/s idle DHT/tracker wire chatter)
                prog.downloadSpeedBytesPerSec = isDone ? 0ULL : static_cast<uint64_t>(std::max(0, st.download_payload_rate));
                prog.uploadSpeedBytesPerSec = static_cast<uint64_t>(std::max(0, st.upload_payload_rate));
                prog.seeds = static_cast<uint32_t>(std::max(0, st.num_seeds));
                prog.peers = static_cast<uint32_t>(std::max(0, st.num_peers));
                prog.activeConnections = prog.peers;

                if (isDone) {
                    prog.progressPercent = 100.0;
                    prog.etaSeconds = 0;
                    if (task->GetState() != DownloadState::Seeding && task->GetState() != DownloadState::Paused) {
                        auto prevSt = task->GetState();
                        task->ForceState(DownloadState::Seeding);
                        EventBus::Instance().Publish(TaskStateChangedEvent{tid, prevSt, DownloadState::Seeding});
                    }
                } else if (prog.totalBytes > 0) {
                    double pct = (static_cast<double>(prog.completedBytes) / static_cast<double>(prog.totalBytes)) * 100.0;
                    prog.progressPercent = (st.progress >= 0.99999f) ? 100.0 : std::min(99.9, pct);
                    if (prog.downloadSpeedBytesPerSec > 0 && prog.completedBytes < prog.totalBytes) {
                        prog.etaSeconds = static_cast<int64_t>((prog.totalBytes - prog.completedBytes) / prog.downloadSpeedBytesPerSec);
                    } else {
                        prog.etaSeconds = -1;
                    }
                }
                task->SetProgress(prog);
            }
        }

        session_->wait_for_alert(std::chrono::milliseconds(150));
    }
}

void TorrentEngine::HandleAlert(lt::alert* alert) {
    if (!alert) return;

    switch (alert->type()) {
        case lt::metadata_received_alert::alert_type: {
            auto* ma = lt::alert_cast<lt::metadata_received_alert>(alert);
            if (!ma) break;
            auto handle = ma->handle;
            if (!handle.is_valid()) break;

            std::stringstream ss;
            ss << handle.info_hashes().v1;
            std::string hashHex = NormalizeHashHex(ss.str());

            TaskId taskId;
            std::string torrentName;
            uint64_t totalSize = 0;
            bool wasPreview = false;
            {
                std::lock_guard<std::mutex> lock(mtx_);
                auto ti = handle.torrent_file();
                if (ti) {
                    cachedMetadataByHash_[hashHex] = ti;
                }
                auto prevIt = previewHandlesByHash_.find(hashHex);
                if (prevIt != previewHandlesByHash_.end()) {
                    wasPreview = true;
                    handle.pause(); // Stop swarm chatter immediately once preview metadata is ready!
                }
                auto hashIt = taskByHashHex_.find(hashHex);
                if (hashIt != taskByHashHex_.end()) {
                    taskId = hashIt->second;
                    if (ti) {
                        torrentName = ti->name();
                        totalSize = static_cast<uint64_t>(std::max<int64_t>(0, ti->total_size()));
                    }
                    handle.save_resume_data(lt::torrent_handle::save_info_dict);
                }
            }
            if (wasPreview) {
                DOPE_LOG_INFO("TorrentEngine", "Live metadata preview resolved for [" + hashHex + "]");
            }
            if (!taskId.empty()) {
                auto task = DownloadManager::Instance().GetTask(taskId);
                if (task) {
                    if (!torrentName.empty()) task->SetFileName(torrentName);
                    if (totalSize > 0) {
                        auto prog = task->GetProgress();
                        prog.totalBytes = totalSize;
                        task->SetProgress(prog);
                    }
                    task->SetState(DownloadState::Downloading);
                    if (Database::Instance().IsOpen()) Database::Instance().SaveTask(task);
                    EventBus::Instance().Publish(TaskStateChangedEvent{taskId, DownloadState::FetchingMetadata, DownloadState::Downloading});
                }
                DOPE_LOG_INFO("TorrentEngine", "Metadata received for magnet task " + taskId + ": " + torrentName);
            }
            break;
        }

        case lt::torrent_finished_alert::alert_type: {
            auto* fa = lt::alert_cast<lt::torrent_finished_alert>(alert);
            if (!fa) break;
            auto handle = fa->handle;
            if (!handle.is_valid()) break;

            std::stringstream ss;
            ss << handle.info_hashes().v1;
            std::string hashHex = NormalizeHashHex(ss.str());

            TaskId taskId;
            uint64_t totalSz = 0;
            {
                std::lock_guard<std::mutex> lock(mtx_);
                auto hashIt = taskByHashHex_.find(hashHex);
                if (hashIt != taskByHashHex_.end()) {
                    taskId = hashIt->second;
                    if (auto ti = handle.torrent_file()) {
                        totalSz = static_cast<uint64_t>(std::max<int64_t>(0, ti->total_size()));
                    }
                    handle.save_resume_data(lt::torrent_handle::save_info_dict);
                }
            }
            if (!taskId.empty()) {
                auto task = DownloadManager::Instance().GetTask(taskId);
                if (task) {
                    auto prog = task->GetProgress();
                    if (totalSz > 0) prog.totalBytes = totalSz;
                    else if (prog.totalBytes == 0 && prog.completedBytes > 0) prog.totalBytes = prog.completedBytes;
                    prog.completedBytes = prog.totalBytes;
                    prog.progressPercent = 100.0;
                    prog.downloadSpeedBytesPerSec = 0;
                    prog.etaSeconds = 0;
                    task->SetProgress(prog);
                    task->ForceState(DownloadState::Seeding);
                    if (Database::Instance().IsOpen()) Database::Instance().SaveTask(task);
                    EventBus::Instance().Publish(TaskStateChangedEvent{taskId, DownloadState::Downloading, DownloadState::Seeding});
                }
                DOPE_LOG_INFO("TorrentEngine", "Torrent download finished, transitioning to Seeding (100%): " + taskId);
            }
            break;
        }

        case lt::state_changed_alert::alert_type: {
            auto* sc = lt::alert_cast<lt::state_changed_alert>(alert);
            if (!sc) break;
            auto handle = sc->handle;
            if (!handle.is_valid()) break;

            std::stringstream ss;
            ss << handle.info_hashes().v1;
            std::string hashHex = NormalizeHashHex(ss.str());

            TaskId taskId;
            {
                std::lock_guard<std::mutex> lock(mtx_);
                auto hashIt = taskByHashHex_.find(hashHex);
                if (hashIt != taskByHashHex_.end()) {
                    taskId = hashIt->second;
                }
            }
            if (!taskId.empty()) {
                auto task = DownloadManager::Instance().GetTask(taskId);
                if (task) {
                    DownloadState newState = DownloadState::Downloading;
                    if (sc->state == lt::torrent_status::checking_files || sc->state == lt::torrent_status::checking_resume_data) {
                        newState = DownloadState::Checking;
                    } else if (sc->state == lt::torrent_status::downloading_metadata) {
                        newState = DownloadState::FetchingMetadata;
                    } else if (sc->state == lt::torrent_status::seeding) {
                        newState = DownloadState::Seeding;
                    } else if (sc->state == lt::torrent_status::finished) {
                        newState = DownloadState::Completed;
                    }
                    auto oldState = task->GetState();
                    if (oldState != newState && task->SetState(newState)) {
                        EventBus::Instance().Publish(TaskStateChangedEvent{taskId, oldState, newState});
                    }
                }
            }
            break;
        }

        case lt::save_resume_data_alert::alert_type: {
            auto* ra = lt::alert_cast<lt::save_resume_data_alert>(alert);
            if (!ra) break;

            std::stringstream ss;
            ss << ra->handle.info_hashes().v1;
            std::string hashHex = NormalizeHashHex(ss.str());

            std::vector<char> buf = lt::write_resume_data_buf(ra->params);
            std::vector<uint8_t> blob(buf.begin(), buf.end());

            std::lock_guard<std::mutex> lock(mtx_);
            auto hashIt = taskByHashHex_.find(hashHex);
            if (hashIt != taskByHashHex_.end()) {
                TaskId taskId = hashIt->second;
                auto taskEntry = tasksById_.find(taskId);
                std::string magnet = taskEntry != tasksById_.end() ? taskEntry->second.source : "";
                Database::Instance().SaveTorrentResumeData(taskId, hashHex, magnet, blob);
                DOPE_LOG_INFO("TorrentEngine", "Saved fastresume data (" + std::to_string(blob.size()) + " bytes) for task " + taskId);
            }
            break;
        }

        case lt::fastresume_rejected_alert::alert_type: {
            auto* fra = lt::alert_cast<lt::fastresume_rejected_alert>(alert);
            if (fra) {
                DOPE_LOG_WARN("TorrentEngine", "Fastresume rejected: " + fra->error.message() + " (performing full hash check)");
            }
            break;
        }

        case lt::tracker_error_alert::alert_type: {
            auto* tea = lt::alert_cast<lt::tracker_error_alert>(alert);
            if (tea) {
                DOPE_LOG_WARN("TorrentEngine", std::string("Tracker error on ") + tea->tracker_url() + ": " + tea->error_message());
            }
            break;
        }

        default:
            break;
    }
}

} // namespace dope
