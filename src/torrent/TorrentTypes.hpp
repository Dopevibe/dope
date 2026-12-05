#pragma once

#include "common/Types.hpp"
#include <string>
#include <vector>
#include <cstdint>

namespace dope {

struct PeerInfo {
    std::string ip;
    uint16_t port{0};
    std::string client;
    std::string flags; // "D" download, "U" upload, "I" incoming, "K" interested, "C" choked
    uint64_t downSpeed{0};
    uint64_t upSpeed{0};
    double progress{0.0};
};

struct TrackerInfo {
    std::string url;
    int tier{0};
    std::string status; // "Working", "Not contacted", "Updating", "Error"
    uint32_t seeds{0};
    uint32_t peers{0};
    std::string message;
};

struct TorrentFileInfo {
    int index{0};
    std::string path;
    uint64_t size{0};
    uint64_t completed{0};
    double progress{0.0};
    int priority{4}; // 0 = don't download, 1 = low, 4 = normal, 7 = top
};

struct TorrentStats {
    std::string infoHash;
    std::string name;
    std::string savePath;
    std::string magnetUri;
    uint64_t totalBytes{0};
    uint64_t completedBytes{0};
    uint64_t totalUploadedBytes{0};
    uint64_t downloadSpeedBytesPerSec{0};
    uint64_t uploadSpeedBytesPerSec{0};
    double shareRatio{0.0};
    uint32_t seedCount{0};
    uint32_t peerCount{0};
    uint32_t totalSeedsInSwarm{0};
    uint32_t totalPeersInSwarm{0};
    uint32_t numConnections{0};
    uint32_t totalPieces{0};
    uint32_t completedPieces{0};
    uint32_t pieceLength{0};
    int64_t activeTimeSeconds{0};
    int64_t seedingTimeSeconds{0};
    int64_t etaSeconds{-1};
    bool isSequential{false};
    bool isFinished{false};
    bool isPaused{false};
    bool hasMetadata{false};
    std::string stateString{"Queued"};
    std::vector<bool> pieceBitfield;
    std::vector<int> pieceAvailability;
};

struct TorrentPreviewInfo {
    bool valid{false};
    bool hasMetadata{false};
    uint32_t peersConnected{0};
    uint32_t seedsConnected{0};
    std::string name;
    std::string infoHash;
    std::string comment;
    uint64_t totalBytes{0};
    int numPieces{0};
    int pieceLength{0};
    std::vector<TorrentFileInfo> files;
    std::string errorMessage;
};

} // namespace dope
