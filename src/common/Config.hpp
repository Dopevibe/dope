#pragma once

#include <string>
#include <mutex>
#include <unordered_map>
#include <cstdint>

namespace dope {

class Config {
public:
    static Config& Instance() {
        static Config instance;
        return instance;
    }

    void SetString(const std::string& key, const std::string& value) {
        std::lock_guard<std::mutex> lock(mtx_);
        strMap_[key] = value;
    }

    std::string GetString(const std::string& key, const std::string& defaultValue = "") const {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = strMap_.find(key);
        return (it != strMap_.end()) ? it->second : defaultValue;
    }

    void SetInt(const std::string& key, int64_t value) {
        std::lock_guard<std::mutex> lock(mtx_);
        intMap_[key] = value;
    }

    int64_t GetInt(const std::string& key, int64_t defaultValue = 0) const {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = intMap_.find(key);
        return (it != intMap_.end()) ? it->second : defaultValue;
    }

    void SetBool(const std::string& key, bool value) {
        SetInt(key, value ? 1 : 0);
    }

    bool GetBool(const std::string& key, bool defaultValue = false) const {
        return GetInt(key, defaultValue ? 1 : 0) != 0;
    }

    void LoadDefaults() {
        const char* userProfile = std::getenv("USERPROFILE");
        std::string defaultDl = (userProfile ? std::string(userProfile) : "C:\\Downloads") + "\\Downloads\\DOPE";
        SetString("downloads.default_path", defaultDl);
        const char* appData = std::getenv("APPDATA");
        std::string defaultData = (appData ? std::string(appData) : (userProfile ? std::string(userProfile) : "C:\\")) + "\\DOPE";
        SetString("app.data_dir", defaultData);
        SetInt("network.max_connections_per_task", 16);
        SetInt("network.max_active_tasks", 5);
        SetInt("torrent.listen_port", 6881);
        SetBool("torrent.enable_dht", true);
        SetBool("torrent.enable_pex", true);
        SetBool("ui.start_minimized", false);
        SetBool("ui.dark_mode", true);
        SetString("ui.theme", "obsidian");
        SetString("ui.language", "system");
        SetBool("ui.minimize_to_tray", true);
        SetBool("ui.close_to_tray", true);
        SetBool("ui.show_confirm_dialog", true);
        SetBool("ui.show_progress_dialog", true);
        SetBool("ui.show_complete_dialog", true);
        SetBool("ui.minimize_progress_to_tray", true);
        SetBool("ui.confirm_browser_download", true);
        SetBool("downloads.auto_verify_hash", true);
        SetInt("downloads.auto_verify_max_mb", 512);
        SetInt("network.global_download_limit", 0);
        SetInt("network.global_upload_limit", 0);
        SetString("downloads.recent_dirs", "");
        SetString("downloads.cat_dir.Video", "");
        SetString("downloads.cat_dir.Compressed", "");
        SetString("downloads.cat_dir.Programs", "");
        SetString("downloads.cat_dir.Music", "");
        SetString("downloads.cat_dir.Documents", "");
        SetString("downloads.cat_dir.Games", "");
        SetString("downloads.cat_dir.General", "");
    }

private:
    Config() { LoadDefaults(); }
    ~Config() = default;
    Config(const Config&) = delete;
    Config& operator=(const Config&) = delete;

    mutable std::mutex mtx_;
    std::unordered_map<std::string, std::string> strMap_;
    std::unordered_map<std::string, int64_t> intMap_;
};

} // namespace dope
