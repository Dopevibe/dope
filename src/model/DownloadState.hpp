#pragma once

#include <string>

namespace dope {

enum class DownloadState {
    Queued,
    Connecting,
    FetchingMetadata,
    Downloading,
    Checking,
    Paused,
    Seeding,
    Completed,
    Error
};

inline std::string DownloadStateToString(DownloadState state) {
    switch (state) {
        case DownloadState::Queued:           return "Queued";
        case DownloadState::Connecting:       return "Connecting";
        case DownloadState::FetchingMetadata: return "FetchingMetadata";
        case DownloadState::Downloading:      return "Downloading";
        case DownloadState::Checking:         return "Checking";
        case DownloadState::Paused:           return "Paused";
        case DownloadState::Seeding:          return "Seeding";
        case DownloadState::Completed:        return "Completed";
        case DownloadState::Error:            return "Error";
    }
    return "Unknown";
}

inline DownloadState StringToDownloadState(const std::string& str) {
    if (str == "Connecting")       return DownloadState::Connecting;
    if (str == "FetchingMetadata") return DownloadState::FetchingMetadata;
    if (str == "Downloading")      return DownloadState::Downloading;
    if (str == "Checking")         return DownloadState::Checking;
    if (str == "Paused")           return DownloadState::Paused;
    if (str == "Seeding")          return DownloadState::Seeding;
    if (str == "Completed")        return DownloadState::Completed;
    if (str == "Error")            return DownloadState::Error;
    return DownloadState::Queued;
}

// Valid state machine transitions
inline bool IsValidTransition(DownloadState current, DownloadState next) {
    if (current == next) return true;

    switch (current) {
        case DownloadState::Queued:
            return next == DownloadState::Connecting ||
                   next == DownloadState::FetchingMetadata ||
                   next == DownloadState::Paused ||
                   next == DownloadState::Error;

        case DownloadState::Connecting:
            return next == DownloadState::FetchingMetadata ||
                   next == DownloadState::Downloading ||
                   next == DownloadState::Completed ||
                   next == DownloadState::Paused ||
                   next == DownloadState::Error;

        case DownloadState::FetchingMetadata:
            return next == DownloadState::Downloading ||
                   next == DownloadState::Completed ||
                   next == DownloadState::Paused ||
                   next == DownloadState::Error;

        case DownloadState::Downloading:
            return next == DownloadState::Paused ||
                   next == DownloadState::Seeding ||
                   next == DownloadState::Completed ||
                   next == DownloadState::Error ||
                   next == DownloadState::Checking;

        case DownloadState::Paused:
            return next == DownloadState::Queued ||
                   next == DownloadState::Connecting ||
                   next == DownloadState::FetchingMetadata ||
                   next == DownloadState::Downloading ||
                   next == DownloadState::Seeding ||
                   next == DownloadState::Completed ||
                   next == DownloadState::Error;

        case DownloadState::Seeding:
            return next == DownloadState::Paused ||
                   next == DownloadState::Completed ||
                   next == DownloadState::Checking ||
                   next == DownloadState::Error;

        case DownloadState::Completed:
            return next == DownloadState::Seeding ||
                   next == DownloadState::Checking;

        case DownloadState::Error:
            return next == DownloadState::Queued ||
                   next == DownloadState::Connecting ||
                   next == DownloadState::FetchingMetadata;

        case DownloadState::Checking:
            return next == DownloadState::Downloading ||
                   next == DownloadState::Seeding ||
                   next == DownloadState::Completed ||
                   next == DownloadState::Error;
    }
    return false;
}

} // namespace dope
