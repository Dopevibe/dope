#include "DirectDownloader.hpp"
#include "common/Logger.hpp"
#include "common/EventBus.hpp"
#include "common/Sha256.hpp"
#include "common/Config.hpp"
#include "common/Version.hpp"
#include "db/Database.hpp"

#include <curl/curl.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#include <winioctl.h>
#ifndef FSCTL_SET_SPARSE
#define FSCTL_SET_SPARSE CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 49, METHOD_BUFFERED, FILE_SPECIAL_ACCESS)
#endif
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace dope {

struct SharedCurlContext {
    CURLSH* share{nullptr};
    std::array<std::mutex, CURL_LOCK_DATA_LAST> locks;

    static void LockCb(CURL*, curl_lock_data data, curl_lock_access, void* userptr) {
        auto* self = static_cast<SharedCurlContext*>(userptr);
        if (self && data < CURL_LOCK_DATA_LAST) {
            self->locks[data].lock();
        }
    }

    static void UnlockCb(CURL*, curl_lock_data data, void* userptr) {
        auto* self = static_cast<SharedCurlContext*>(userptr);
        if (self && data < CURL_LOCK_DATA_LAST) {
            self->locks[data].unlock();
        }
    }

    SharedCurlContext() {
        share = curl_share_init();
        if (share) {
            curl_share_setopt(share, CURLSHOPT_USERDATA, this);
            curl_share_setopt(share, CURLSHOPT_LOCKFUNC, LockCb);
            curl_share_setopt(share, CURLSHOPT_UNLOCKFUNC, UnlockCb);
            curl_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
            curl_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
        }
    }

    ~SharedCurlContext() {
        if (share) {
            curl_share_cleanup(share);
            share = nullptr;
        }
    }
};

namespace {

constexpr size_t kWorkerWriteBufferSize = 256 * 1024;    // 256 KB per-worker write buffer (4 MB across 16 sockets)
constexpr size_t kMergeChunkSize = 16 * 1024 * 1024;     // 16 MB double-buffered pipelined merge chunk
constexpr int kSocketRecvBufBytes = 2 * 1024 * 1024;     // 2 MB TCP SO_RCVBUF for high-RTT WAN saturation

std::string TrimString(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = str.find_last_not_of(" \t\r\n");
    return str.substr(first, (last - first + 1));
}

std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool IsHtmlContentType(const std::string& contentType) {
    std::string low = ToLower(TrimString(contentType));
    return low.rfind("text/html", 0) == 0 || low.rfind("application/xhtml", 0) == 0;
}

bool IsLikelyBinaryFilePath(const std::string& pathOrName) {
    size_t slash = pathOrName.find_last_of("/\\");
    std::string name = (slash == std::string::npos) ? pathOrName : pathOrName.substr(slash + 1);
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return false;
    std::string ext = ToLower(name.substr(dot + 1));
    static const char* const kBinaryExts[] = {
        "pkg", "zip", "rar", "7z", "iso", "img", "exe", "msi", "dmg", "apk", "apks",
        "tar", "gz", "xz", "bz2", "zst", "bin", "dat", "mp4", "mkv", "webm", "mov",
        "avi", "m4v", "mp3", "flac", "wav", "ogg", "opus", "pdf", "deb", "rpm",
        "appimage", "elf", "dll", "so", "cab", "vhd", "vhdx", "vmdk", "nsp", "xci"
    };
    for (const char* b : kBinaryExts) {
        if (ext == b) return true;
    }
    return false;
}

#ifdef _WIN32
// Ref-counted Windows system wake lock: prevents PC idle sleep while active downloads run (screen may still sleep)
class SystemWakeLockGuard {
public:
    SystemWakeLockGuard() {
        std::lock_guard<std::mutex> lk(Mutex());
        if (RefCount()++ == 0) {
            SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
        }
    }
    ~SystemWakeLockGuard() {
        std::lock_guard<std::mutex> lk(Mutex());
        if (--RefCount() <= 0) {
            RefCount() = 0;
            SetThreadExecutionState(ES_CONTINUOUS);
        }
    }
    SystemWakeLockGuard(const SystemWakeLockGuard&) = delete;
    SystemWakeLockGuard& operator=(const SystemWakeLockGuard&) = delete;
private:
    static std::mutex& Mutex() { static std::mutex m; return m; }
    static int& RefCount() { static int c = 0; return c; }
};
#endif

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

bool CreateParentDirectoriesW(const std::wstring& filePath) {
    std::error_code ec;
    std::filesystem::path p(filePath);
    if (!p.has_parent_path()) return true;
    std::filesystem::path parent = p.parent_path();
    if (parent.empty() || parent == p.root_path() || std::filesystem::exists(parent, ec)) {
        return true;
    }
    std::filesystem::create_directories(parent, ec);
    return !ec || std::filesystem::exists(parent, ec);
}

bool GetDiskFileSizeW(const std::wstring& pathW, uint64_t& outSize) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(pathW.c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    if ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }
    ULARGE_INTEGER sz;
    sz.LowPart = fad.nFileSizeLow;
    sz.HighPart = fad.nFileSizeHigh;
    outSize = sz.QuadPart;
    return true;
}

std::wstring SegmentFilePathW(const std::string& segDirUtf8, uint32_t segIndex) {
    std::string p = segDirUtf8 + "/seg_" + std::to_string(segIndex) + ".part";
    return Utf8ToWide(p);
}

bool WriteAllToHandle(HANDLE h, uint64_t offset, const uint8_t* data, size_t size, std::string& outErr) {
    if (h == INVALID_HANDLE_VALUE) {
        outErr = "Invalid file handle";
        return false;
    }
    LARGE_INTEGER li;
    li.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) {
        outErr = "SetFilePointerEx failed (Win32 error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    size_t writtenTotal = 0;
    while (writtenTotal < size) {
        DWORD toWrite = static_cast<DWORD>(std::min<size_t>(size - writtenTotal, 32 * 1024 * 1024));
        DWORD written = 0;
        if (!WriteFile(h, data + writtenTotal, toWrite, &written, nullptr)) {
            outErr = "WriteFile failed (Win32 error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        if (written == 0) {
            outErr = "WriteFile wrote 0 bytes";
            return false;
        }
        writtenTotal += written;
    }
    return true;
}

int SockOptCallback(void* /*clientp*/, curl_socket_t curlfd, curlsocktype purpose) {
    if (purpose == CURLSOCKTYPE_IPCXN) {
        int rcvBuf = kSocketRecvBufBytes;
        setsockopt(curlfd, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&rcvBuf), sizeof(rcvBuf));
    }
    return CURL_SOCKOPT_OK;
}
#endif

std::string ParentDirOf(const std::string& path) {
    size_t pos = path.find_last_of("/\\");
    if (pos == std::string::npos) return ".";
    if (pos == 0) return path.substr(0, 1);
    if (pos == 2 && path.size() >= 3 && path[1] == ':') {
        return path.substr(0, 3); // Preserve drive root slash: "D:/" or "D:\"
    }
    return path.substr(0, pos);
}

std::string SegmentDirForTask(const std::string& targetPath, const TaskId& id) {
    std::string parent = ParentDirOf(targetPath);
    if (!parent.empty() && (parent.back() == '/' || parent.back() == '\\')) {
        return parent + ".dope_parts/" + id;
    }
    return parent + "/.dope_parts/" + id;
}

struct HeaderParseState {
    HttpProbeResult* result{nullptr};
    bool hasRange{false};
    uint64_t contentRangeTotal{0};
    bool invalidContentRange{false};
    uint64_t contentLength{0};
};

size_t ProbeHeaderCallback(char* buffer, size_t size, size_t nitems, void* userdata) {
    size_t totalBytes = size * nitems;
    auto* state = static_cast<HeaderParseState*>(userdata);
    if (!state || !state->result) return totalBytes;

    std::string line(buffer, totalBytes);
    if (line.rfind("HTTP/", 0) == 0) {
        state->result->etag.clear();
        state->result->lastModified.clear();
        state->result->suggestedFileName.clear();
        state->result->contentType.clear();
        state->result->isChunked = false;
        state->hasRange = false;
        state->contentRangeTotal = 0;
        state->invalidContentRange = false;
        state->contentLength = 0;
        return totalBytes;
    }

    size_t colon = line.find(':');
    if (colon == std::string::npos) return totalBytes;

    std::string key = ToLower(TrimString(line.substr(0, colon)));
    std::string val = TrimString(line.substr(colon + 1));

    if (key == "accept-ranges") {
        if (ToLower(val).find("bytes") != std::string::npos) {
            state->hasRange = true;
        }
    } else if (key == "content-range") {
        std::string vLower = ToLower(val);
        if (vLower.rfind("bytes ", 0) == 0) {
            std::string rest = vLower.substr(6);
            size_t slash = rest.find('/');
            size_t dash = rest.find('-');
            if (dash != std::string::npos && slash != std::string::npos && dash < slash) {
                try {
                    uint64_t rStart = std::stoull(rest.substr(0, dash));
                    uint64_t rEnd = std::stoull(rest.substr(dash + 1, slash - dash - 1));
                    if (rStart > rEnd) {
                        state->invalidContentRange = true;
                    } else {
                        state->hasRange = true;
                    }
                } catch (...) {
                    state->invalidContentRange = true;
                }
            }
            if (slash != std::string::npos) {
                std::string totStr = rest.substr(slash + 1);
                if (totStr != "*") {
                    try {
                        state->contentRangeTotal = std::stoull(totStr);
                    } catch (...) {}
                }
            }
        }
    } else if (key == "content-length") {
        try {
            state->contentLength = std::stoull(val);
        } catch (...) {}
    } else if (key == "transfer-encoding") {
        if (ToLower(val).find("chunked") != std::string::npos) {
            state->result->isChunked = true;
        }
    } else if (key == "etag") {
        state->result->etag = val;
    } else if (key == "last-modified") {
        state->result->lastModified = val;
    } else if (key == "content-type") {
        state->result->contentType = val;
    } else if (key == "retry-after") {
        try {
            state->result->retryAfterSeconds = std::stol(val);
        } catch (...) {}
    } else if (key == "content-disposition") {
        std::string vLower = ToLower(val);
        size_t fnStar = vLower.find("filename*=");
        size_t fnPos = vLower.find("filename=");
        if (fnStar != std::string::npos) {
            std::string raw = val.substr(fnStar + 10);
            size_t semi = raw.find(';');
            if (semi != std::string::npos) raw = raw.substr(0, semi);
            size_t sq = raw.find("''");
            if (sq != std::string::npos) raw = raw.substr(sq + 2);
            raw = TrimString(raw);
            if (raw.size() >= 2 && raw.front() == '"' && raw.back() == '"') {
                raw = raw.substr(1, raw.size() - 2);
            }
            state->result->suggestedFileName = raw;
        } else if (fnPos != std::string::npos) {
            std::string raw = val.substr(fnPos + 9);
            size_t semi = raw.find(';');
            if (semi != std::string::npos) raw = raw.substr(0, semi);
            raw = TrimString(raw);
            if (raw.size() >= 2 && raw.front() == '"' && raw.back() == '"') {
                raw = raw.substr(1, raw.size() - 2);
            }
            state->result->suggestedFileName = raw;
        }
    }
    return totalBytes;
}

struct ProbeWriteState {
    bool abortedEarly{false};
};

size_t ProbeDiscardWriteCallback(char* /*ptr*/, size_t size, size_t nmemb, void* userdata) {
    size_t total = size * nmemb;
    if (total == 0) return 0;
    // Headers are already parsed before the first body byte arrives.
    // Abort immediately so servers that ignore Range: 0-0 and return HTTP 200 full bodies
    // never stall ProbeUrl() downloading megabytes into /dev/null!
    if (auto* st = static_cast<ProbeWriteState*>(userdata)) {
        st->abortedEarly = true;
    }
    return 0;
}

void ApplyCommonCurlOptions(CURL* curl,
                            const std::string& url,
                            const std::string& referrer,
                            const std::string& cookies,
                            const std::string& userAgent,
                            const std::shared_ptr<SharedCurlContext>& sharedCtx = nullptr,
                            bool forceHttp11 = false) {
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 15L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, static_cast<long>(kWorkerWriteBufferSize));
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(curl, CURLOPT_HAPPY_EYEBALLS_TIMEOUT_MS, 150L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    if (forceHttp11) {
        curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    }
#ifdef _WIN32
    curl_easy_setopt(curl, CURLOPT_SOCKOPTFUNCTION, SockOptCallback);
#endif
    if (sharedCtx && sharedCtx->share) {
        curl_easy_setopt(curl, CURLOPT_SHARE, sharedCtx->share);
    }

    std::string ua = userAgent.empty() ? std::string(DOPE_USER_AGENT) : userAgent;
    curl_easy_setopt(curl, CURLOPT_USERAGENT, ua.c_str());
    if (!referrer.empty()) {
        curl_easy_setopt(curl, CURLOPT_REFERER, referrer.c_str());
    }
    if (!cookies.empty()) {
        curl_easy_setopt(curl, CURLOPT_COOKIE, cookies.c_str());
    }
}

struct WorkerWriteState {
    DirectDownloader* owner{nullptr};
    std::shared_ptr<TaskContext> ctx;
    uint32_t segmentIndex{0};
    uint64_t segStartByte{0};
    uint64_t expectedReqStart{0};
    uint64_t cachedSegEnd{0};
    std::vector<uint8_t> buffer;
    uint64_t bufferStartOffset{0}; // absolute byte offset in file for buffer[0]
    uint64_t pendingOffset{0};     // absolute byte offset of next incoming byte (bufferStartOffset + buffer.size())
    uint64_t bytesFlushedThisAttempt{0};
    std::chrono::steady_clock::time_point lastFlushTime{std::chrono::steady_clock::now()};
    bool receivedFirstByte{false};
    bool headerValidated{false};
    bool rangeMismatch{false};
    long responseHttpCode{0};
    bool hasContentRange{false};
    uint64_t responseRangeStart{0};
    uint64_t responseRangeEnd{0};
    uint64_t responseRangeTotal{0};
    std::string responseContentType;
    std::string protocolErr;
    bool hitSplitBoundary{false};
    bool diskWriteFailed{false};
    std::string diskErr;
#ifdef _WIN32
    HANDLE handle{INVALID_HANDLE_VALUE};
#else
    int fd{-1};
#endif

    // Flushes buffered bytes to disk and ONLY THEN advances seg.currentByte + totalDownloadedBytes.
    // Guarantees SQLite/resume offsets never point past bytes actually written to the OS file handle.
    bool FlushBuffer(bool forceDiskSync = false) {
        if (buffer.empty()) {
#ifdef _WIN32
            if (forceDiskSync && handle != INVALID_HANDLE_VALUE) {
                FlushFileBuffers(handle);
            }
#else
            if (forceDiskSync && fd >= 0) {
                ::fsync(fd);
            }
#endif
            return true;
        }

        size_t bytesToWrite = buffer.size();
        bool supportsRange = ctx->probe.supportsRange;
        {
            std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
            Segment& seg = ctx->segments[segmentIndex];
            cachedSegEnd = seg.endByte;
            if (supportsRange && cachedSegEnd > 0) {
                if (bufferStartOffset > cachedSegEnd) {
                    buffer.clear();
                    pendingOffset = bufferStartOffset;
                    hitSplitBoundary = true;
                    return true;
                }
                uint64_t maxAllowed = cachedSegEnd - bufferStartOffset + 1;
                if (bytesToWrite > maxAllowed) {
                    bytesToWrite = static_cast<size_t>(maxAllowed);
                    hitSplitBoundary = true;
                }
            }
        }

        if (bytesToWrite > 0) {
            uint64_t fileOffset = ctx->useSegmentedParts
                ? (bufferStartOffset - segStartByte)
                : bufferStartOffset;
#ifdef _WIN32
            if (!WriteAllToHandle(handle, fileOffset, buffer.data(), bytesToWrite, diskErr)) {
                diskWriteFailed = true;
                return false;
            }
            if (forceDiskSync) {
                FlushFileBuffers(handle);
            }
#else
            if (fd < 0) {
                diskErr = "Invalid POSIX file descriptor";
                diskWriteFailed = true;
                return false;
            }
            size_t totalWritten = 0;
            while (totalWritten < bytesToWrite) {
                ssize_t w = ::pwrite(fd, buffer.data() + totalWritten,
                                     bytesToWrite - totalWritten,
                                     static_cast<off_t>(fileOffset + totalWritten));
                if (w < 0) {
                    if (errno == EINTR) continue;
                    diskErr = "pwrite failed (errno " + std::to_string(errno) + ")";
                    diskWriteFailed = true;
                    return false;
                }
                totalWritten += static_cast<size_t>(w);
            }
            if (forceDiskSync) {
                ::fsync(fd);
            }
#endif
            uint64_t newCommitted = bufferStartOffset + bytesToWrite;
            bufferStartOffset = newCommitted;
            pendingOffset = newCommitted;
            bytesFlushedThisAttempt += bytesToWrite;
            lastFlushTime = std::chrono::steady_clock::now();

            uint64_t deltaCommitted = 0;
            {
                std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
                Segment& seg = ctx->segments[segmentIndex];
                if (newCommitted > seg.currentByte) {
                    deltaCommitted = newCommitted - seg.currentByte;
                    seg.currentByte = newCommitted;
                }
                cachedSegEnd = seg.endByte;
            }
            if (deltaCommitted > 0) {
                ctx->totalDownloadedBytes += deltaCommitted;
            }
        }

        buffer.clear();
        return true;
    }
};

size_t WorkerHeaderCallback(char* buffer, size_t size, size_t nitems, void* userdata) {
    size_t totalBytes = size * nitems;
    auto* ws = static_cast<WorkerWriteState*>(userdata);
    if (!ws) return totalBytes;

    std::string line(buffer, totalBytes);
    if (line.rfind("HTTP/", 0) == 0) {
        ws->hasContentRange = false;
        ws->responseRangeStart = 0;
        ws->responseRangeEnd = 0;
        ws->responseRangeTotal = 0;
        ws->responseContentType.clear();
        ws->responseHttpCode = 0;
        size_t sp = line.find(' ');
        if (sp != std::string::npos) {
            ws->responseHttpCode = std::strtol(line.c_str() + sp + 1, nullptr, 10);
        }
        return totalBytes;
    }

    size_t colon = line.find(':');
    if (colon == std::string::npos) return totalBytes;

    std::string key = ToLower(TrimString(line.substr(0, colon)));
    if (key == "content-type") {
        ws->responseContentType = TrimString(line.substr(colon + 1));
    } else if (key == "content-range") {
        std::string vLower = ToLower(TrimString(line.substr(colon + 1)));
        if (vLower.rfind("bytes ", 0) == 0) {
            std::string rest = vLower.substr(6);
            size_t dash = rest.find('-');
            size_t slash = rest.find('/');
            if (dash != std::string::npos && slash != std::string::npos && dash < slash) {
                try {
                    ws->responseRangeStart = std::stoull(rest.substr(0, dash));
                    ws->responseRangeEnd = std::stoull(rest.substr(dash + 1, slash - dash - 1));
                    std::string totStr = rest.substr(slash + 1);
                    ws->responseRangeTotal = (totStr != "*") ? std::stoull(totStr) : 0;
                    ws->hasContentRange = true;
                } catch (...) {
                    ws->hasContentRange = false;
                }
            }
        }
    }
    return totalBytes;
}

} // namespace

DirectDownloader::DirectDownloader() {
    curl_global_init(CURL_GLOBAL_ALL);
}

DirectDownloader::~DirectDownloader() {
    std::vector<std::shared_ptr<TaskContext>> toStop;
    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        for (auto& [_, ctx] : activeContexts_) {
            ctx->stopRequested = true;
            toStop.push_back(ctx);
        }
        activeContexts_.clear();
    }
    for (auto& ctx : toStop) {
        if (ctx->coordinatorThread.joinable()) {
            ctx->coordinatorThread.join();
        }
    }
    {
        std::lock_guard<std::mutex> hLock(hashThreadsMtx_);
        for (auto& t : hashThreads_) {
            if (t.joinable()) t.join();
        }
        hashThreads_.clear();
    }
}

void DirectDownloader::SetMaxConnections(uint32_t maxConns) {
    defaultMaxConnections_ = std::clamp(maxConns, 1u, 32u);
}

void DirectDownloader::SetGlobalSpeedLimit(uint64_t bytesPerSec) {
    globalSpeedLimit_ = bytesPerSec;
}

void DirectDownloader::SetTaskSpeedLimit(const TaskId& taskId, uint64_t bytesPerSec) {
    std::lock_guard<std::mutex> lock(tasksMtx_);
    auto it = activeContexts_.find(taskId);
    if (it != activeContexts_.end()) {
        it->second->speedLimitBytesPerSec = bytesPerSec;
    }
}

bool DirectDownloader::VolumeSupportsSparseFiles(const std::string& filePathUtf8) {
#ifdef _WIN32
    try {
        std::filesystem::path p(Utf8ToWide(filePathUtf8));
        std::wstring dir = p.has_parent_path() ? p.parent_path().wstring() : L".";
        if (dir.empty()) dir = L".";

        wchar_t volPath[MAX_PATH] = {0};
        if (!GetVolumePathNameW(dir.c_str(), volPath, MAX_PATH)) {
            return false;
        }
        DWORD fsFlags = 0;
        wchar_t fsName[64] = {0};
        if (!GetVolumeInformationW(volPath, nullptr, 0, nullptr, nullptr, &fsFlags, fsName, 64)) {
            return false;
        }
        return (fsFlags & FILE_SUPPORTS_SPARSE_FILES) != 0;
    } catch (...) {
        return false;
    }
#else
    (void)filePathUtf8;
    return true;
#endif
}

bool DirectDownloader::EnsureParentDirectories(const std::string& filePathUtf8) {
#ifdef _WIN32
    return CreateParentDirectoriesW(Utf8ToWide(filePathUtf8));
#else
    std::error_code ec;
    std::filesystem::path p(filePathUtf8);
    if (!p.has_parent_path()) return true;
    std::filesystem::create_directories(p.parent_path(), ec);
    return !ec || std::filesystem::exists(p.parent_path(), ec);
#endif
}

HttpProbeResult DirectDownloader::ProbeUrl(const std::string& url,
                                           const std::string& referrer,
                                           const std::string& cookies,
                                           const std::string& userAgent,
                                           std::shared_ptr<SharedCurlContext> sharedCtx) {
    HttpProbeResult res;
    if (url.empty()) {
        res.errorMsg = "Empty URL";
        return res;
    }

    for (int attempt = 0; attempt < 3; ++attempt) {
        res = HttpProbeResult{};
        CURL* curl = curl_easy_init();
        if (!curl) {
            res.errorMsg = "Failed to initialize libcurl";
            return res;
        }

        HeaderParseState hState;
        hState.result = &res;
        ProbeWriteState wState;

        ApplyCommonCurlOptions(curl, url, referrer, cookies, userAgent, sharedCtx, false);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 20L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
        curl_easy_setopt(curl, CURLOPT_RANGE, "0-0");
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, ProbeHeaderCallback);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &hState);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, ProbeDiscardWriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &wState);

        CURLcode code = curl_easy_perform(curl);
        long httpCode = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
        char* effUrl = nullptr;
        curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effUrl);
        if (effUrl) res.finalUrl = effUrl;
        curl_easy_cleanup(curl);

        // Treat intentional early body abort (after headers arrived) as a clean probe success
        if (code == CURLE_WRITE_ERROR && wState.abortedEarly) {
            code = CURLE_OK;
        }

        res.httpCode = httpCode;
        if (code != CURLE_OK) {
            res.errorMsg = curl_easy_strerror(code);
            if (attempt < 2) {
                std::this_thread::sleep_for(std::chrono::milliseconds(400 * (attempt + 1)));
                continue;
            }
            return res;
        }

        if (httpCode == 429 || httpCode == 503) {
            if (attempt < 2) {
                long waitSec = std::clamp<long>(res.retryAfterSeconds > 0 ? res.retryAfterSeconds : 1, 1, 3);
                std::this_thread::sleep_for(std::chrono::seconds(waitSec));
                continue;
            }
            res.errorMsg = "HTTP " + std::to_string(httpCode);
            return res;
        }

        if (httpCode >= 400) {
            res.errorMsg = "HTTP " + std::to_string(httpCode);
            return res;
        }

        // ONLY HTTP 200 or 206 carry valid file metadata; unresolved 3xx (e.g. 302) or 204 MUST fail instead of pretending size=0!
        if (httpCode != 200 && httpCode != 206) {
            res.errorMsg = "Unexpected HTTP " + std::to_string(httpCode) + " redirect/response (no file payload)";
            if (attempt < 2) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500 * (attempt + 1)));
                continue;
            }
            return res;
        }

        if (hState.invalidContentRange) {
            res.supportsRange = false;
            res.totalBytes = 0;
            return res;
        }

        if (httpCode == 206) {
            res.supportsRange = true;
            res.totalBytes = hState.contentRangeTotal > 0 ? hState.contentRangeTotal : hState.contentLength;
        } else if (httpCode == 200) {
            res.supportsRange = hState.hasRange && (hState.contentLength > 0);
            res.totalBytes = hState.contentLength;
        }
        return res;
    }

    return res;
}

bool DirectDownloader::Start(const DownloadTaskPtr& task) {
    if (!task) return false;
    TaskId id = task->GetId();

    std::shared_ptr<TaskContext> oldCtx;
    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        auto it = activeContexts_.find(id);
        if (it != activeContexts_.end()) {
            oldCtx = it->second;
            oldCtx->stopRequested = true;
            activeContexts_.erase(it);
        }
    }
    if (oldCtx && oldCtx->coordinatorThread.joinable()) {
        oldCtx->coordinatorThread.join();
    }

    auto ctx = std::make_shared<TaskContext>();
    ctx->task = task;
    uint32_t taskConns = task->GetMaxConnections();
    ctx->maxConnections = (taskConns > 0) ? std::clamp(taskConns, 1u, 32u) : defaultMaxConnections_.load();
    ctx->speedLimitBytesPerSec = task->GetSpeedLimit();
    ctx->partFilePath = task->GetTargetPath() + ".dope.part";
    ctx->segmentDirPath = SegmentDirForTask(task->GetTargetPath(), id);

    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        activeContexts_[id] = ctx;
    }

    // Transition synchronously to Connecting before spawning thread so callers never observe stale Error/Paused state
    task->SetState(DownloadState::Connecting);
    ctx->coordinatorThread = std::thread(&DirectDownloader::RunTaskCoordinator, this, ctx);
    return true;
}

bool DirectDownloader::Pause(const TaskId& taskId) {
    std::shared_ptr<TaskContext> ctx;
    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        auto it = activeContexts_.find(taskId);
        if (it == activeContexts_.end()) return false;
        ctx = it->second;
    }

    ctx->isPaused = true;
    ctx->stopRequested = true;
    return true;
}

bool DirectDownloader::Resume(const TaskId& taskId) {
    DownloadTaskPtr task;
    std::shared_ptr<TaskContext> oldCtx;
    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        auto it = activeContexts_.find(taskId);
        if (it == activeContexts_.end()) return false;
        oldCtx = it->second;
        task = oldCtx->task;
        oldCtx->stopRequested = true;
        activeContexts_.erase(it);
    }

    if (oldCtx && oldCtx->coordinatorThread.joinable()) {
        oldCtx->coordinatorThread.join();
    }

    if (!task) return false;
    return Start(task);
}

bool DirectDownloader::Cancel(const TaskId& taskId) {
    std::shared_ptr<TaskContext> ctx;
    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        auto it = activeContexts_.find(taskId);
        if (it == activeContexts_.end()) return false;
        ctx = it->second;
        ctx->stopRequested = true;
        ctx->isPaused = false;
        activeContexts_.erase(it);
    }

    if (ctx && ctx->coordinatorThread.joinable()) {
        ctx->coordinatorThread.join();
    }
    return true;
}

bool DirectDownloader::RefreshUrl(const TaskId& taskId, const std::string& newUrl) {
    if (newUrl.empty()) return false;
    std::shared_ptr<TaskContext> ctx;
    DownloadTaskPtr task;
    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        auto it = activeContexts_.find(taskId);
        if (it != activeContexts_.end()) {
            ctx = it->second;
            task = ctx->task;
            ctx->isPaused = true;
            ctx->stopRequested = true;
            activeContexts_.erase(it);
        }
    }
    if (ctx && ctx->coordinatorThread.joinable()) {
        ctx->coordinatorThread.join();
    }
    if (!task) return false;

    task->SetSourceUrl(newUrl);
    if (Database::Instance().IsOpen()) {
        Database::Instance().UpdateTaskSourceUrl(taskId, newUrl);
    }
    return Start(task);
}

std::vector<Segment> DirectDownloader::GetSegments(const TaskId& taskId) const {
    std::shared_ptr<TaskContext> ctx;
    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        auto it = activeContexts_.find(taskId);
        if (it != activeContexts_.end()) {
            ctx = it->second;
        }
    }
    if (ctx) {
        std::lock_guard<std::mutex> sLock(ctx->segmentsMtx);
        return ctx->segments;
    }
    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        auto cit = cachedSegments_.find(taskId);
        if (cit != cachedSegments_.end()) {
            return cit->second;
        }
    }
    if (Database::Instance().IsOpen()) {
        return Database::Instance().LoadSegments(taskId);
    }
    return {};
}

uint64_t DirectDownloader::EffectiveTaskSpeedLimit(const std::shared_ptr<TaskContext>& ctx) const {
    uint64_t taskLim = ctx ? ctx->speedLimitBytesPerSec.load() : 0;
    uint64_t globalLim = globalSpeedLimit_.load();
    if (globalLim > 0) {
        size_t activeCount = 1;
        {
            std::lock_guard<std::mutex> lock(tasksMtx_);
            size_t cnt = 0;
            for (const auto& [_, c] : activeContexts_) {
                if (c && !c->stopRequested && !c->isCompleted) ++cnt;
            }
            if (cnt > 1) activeCount = cnt;
        }
        uint64_t perTaskShare = std::max<uint64_t>(1024, globalLim / activeCount);
        if (taskLim == 0 || perTaskShare < taskLim) {
            taskLim = perTaskShare;
        }
    }
    return taskLim;
}

void DirectDownloader::ThrottleWrite(std::shared_ptr<TaskContext> ctx, size_t bytes) {
    uint64_t limit = EffectiveTaskSpeedLimit(ctx);
    if (limit == 0 || bytes == 0) return;

    while (!ctx->stopRequested) {
        std::chrono::milliseconds sleepDur(0);
        {
            std::lock_guard<std::mutex> lock(ctx->bucketMtx);
            auto now = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(now - ctx->lastBucketRefill).count();
            ctx->lastBucketRefill = now;

            double maxBurst = static_cast<double>(std::max<uint64_t>(limit / 4, 65536));
            ctx->bucketTokens = std::min(maxBurst, ctx->bucketTokens + elapsed * static_cast<double>(limit));

            if (ctx->bucketTokens >= static_cast<double>(bytes)) {
                ctx->bucketTokens -= static_cast<double>(bytes);
                return;
            }

            double deficit = static_cast<double>(bytes) - ctx->bucketTokens;
            double waitMs = (deficit / static_cast<double>(limit)) * 1000.0;
            sleepDur = std::chrono::milliseconds(std::clamp<long long>(static_cast<long long>(std::ceil(waitMs)), 2, 25));
        }
        std::this_thread::sleep_for(sleepDur);
        limit = EffectiveTaskSpeedLimit(ctx);
        if (limit == 0) return;
    }
}

bool DirectDownloader::PrepareStorage(std::shared_ptr<TaskContext> ctx) {
#ifdef _WIN32
    std::wstring targetW = Utf8ToWide(ctx->task->GetTargetPath());
    std::wstring partW = Utf8ToWide(ctx->partFilePath);
    if (!CreateParentDirectoriesW(targetW)) {
        DOPE_LOG_ERROR("DirectDownloader", "Failed to create target directory for: " + ctx->task->GetTargetPath());
        return false;
    }

    if (ctx->useSegmentedParts) {
        std::error_code ec;
        std::wstring segDirW = Utf8ToWide(ctx->segmentDirPath);
        std::filesystem::create_directories(segDirW, ec);
        if (!std::filesystem::exists(segDirW, ec)) {
            DOPE_LOG_ERROR("DirectDownloader", "Failed to create segment directory: " + ctx->segmentDirPath);
            return false;
        }
        // Create tiny sentinel .dope.part so pause/resume detection works uniformly
        HANDLE sentinel = CreateFileW(partW.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (sentinel != INVALID_HANDLE_VALUE) {
            CloseHandle(sentinel);
        }
        return true;
    }

    HANDLE h = CreateFileW(partW.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DOPE_LOG_ERROR("DirectDownloader", "CreateFileW failed on " + ctx->partFilePath + " (Win32 " + std::to_string(GetLastError()) + ")");
        return false;
    }

    if (ctx->useSparseFile && ctx->probe.totalBytes > 0) {
        DWORD br = 0;
        DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &br, nullptr);
        LARGE_INTEGER fileSize;
        fileSize.QuadPart = static_cast<LONGLONG>(ctx->probe.totalBytes);
        if (!SetFilePointerEx(h, fileSize, nullptr, FILE_BEGIN) || !SetEndOfFile(h)) {
            DOPE_LOG_WARN("DirectDownloader", "Sparse SetEndOfFile failed (Win32 " + std::to_string(GetLastError()) + "), continuing dynamically.");
        }
    }
    CloseHandle(h);
    return true;
#else
    std::error_code ec;
    std::filesystem::path targetP(ctx->task->GetTargetPath());
    if (targetP.has_parent_path()) {
        std::filesystem::create_directories(targetP.parent_path(), ec);
        if (ec && !std::filesystem::exists(targetP.parent_path())) {
            DOPE_LOG_ERROR("DirectDownloader", "Failed to create target directory for: " + ctx->task->GetTargetPath());
            return false;
        }
    }
    if (ctx->useSegmentedParts) {
        std::filesystem::create_directories(ctx->segmentDirPath, ec);
        if (!std::filesystem::exists(ctx->segmentDirPath, ec)) {
            DOPE_LOG_ERROR("DirectDownloader", "Failed to create segment directory: " + ctx->segmentDirPath);
            return false;
        }
        int sfd = ::open(ctx->partFilePath.c_str(), O_CREAT | O_WRONLY, 0644);
        if (sfd >= 0) ::close(sfd);
        return true;
    }
    int fd = ::open(ctx->partFilePath.c_str(), O_CREAT | O_RDWR, 0644);
    if (fd < 0) {
        DOPE_LOG_ERROR("DirectDownloader", "open() failed on " + ctx->partFilePath + " (errno " + std::to_string(errno) + ")");
        return false;
    }
    if (ctx->useSparseFile && ctx->probe.totalBytes > 0) {
        if (::ftruncate(fd, static_cast<off_t>(ctx->probe.totalBytes)) != 0) {
            DOPE_LOG_WARN("DirectDownloader", "ftruncate warning (errno " + std::to_string(errno) + ")");
        }
    }
    ::close(fd);
    return true;
#endif
}

bool DirectDownloader::FinalizeFile(std::shared_ptr<TaskContext> ctx) {
#ifdef _WIN32
    std::wstring targetW = Utf8ToWide(ctx->task->GetTargetPath());
    std::wstring partW = Utf8ToWide(ctx->partFilePath);

    std::vector<Segment> sortedSegs;
    {
        std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
        sortedSegs = ctx->segments;
    }
    std::sort(sortedSegs.begin(), sortedSegs.end(), [](const Segment& a, const Segment& b) {
        return a.startByte < b.startByte;
    });

    if (sortedSegs.empty()) {
        DOPE_LOG_ERROR("DirectDownloader", "FinalizeFile aborted: zero segments recorded.");
        return false;
    }

    // Strict mathematical byte-coverage check before touching or deleting any file on disk.
    // Guarantees 0 gaps, 0 overlaps, and exact coverage of [0 .. totalBytes - 1].
    if (ctx->probe.totalBytes > 0) {
        if (sortedSegs[0].startByte != 0) {
            DOPE_LOG_ERROR("DirectDownloader", "Integrity check failed: first segment starts at " +
                                               std::to_string(sortedSegs[0].startByte) + " instead of 0");
            return false;
        }
        for (size_t i = 0; i < sortedSegs.size(); ++i) {
            const auto& s = sortedSegs[i];
            if (s.endByte < s.startByte) {
                DOPE_LOG_ERROR("DirectDownloader", "Integrity check failed: inverted range in seg #" + std::to_string(s.index));
                return false;
            }
            if (i > 0 && s.startByte != sortedSegs[i - 1].endByte + 1) {
                DOPE_LOG_ERROR("DirectDownloader", "Integrity check failed: gap/overlap between seg #" +
                                                   std::to_string(sortedSegs[i - 1].index) + " end " +
                                                   std::to_string(sortedSegs[i - 1].endByte) + " and seg #" +
                                                   std::to_string(s.index) + " start " + std::to_string(s.startByte));
                return false;
            }
            if (ctx->probe.supportsRange && s.currentByte < s.endByte + 1) {
                DOPE_LOG_ERROR("DirectDownloader", "Integrity check failed: seg #" + std::to_string(s.index) +
                                                   " incomplete (" + std::to_string(s.currentByte) + " < " +
                                                   std::to_string(s.endByte + 1) + ")");
                return false;
            }
        }
        if (sortedSegs.back().endByte != ctx->probe.totalBytes - 1) {
            DOPE_LOG_ERROR("DirectDownloader", "Integrity check failed: final segment ends at " +
                                               std::to_string(sortedSegs.back().endByte) + " vs expected " +
                                               std::to_string(ctx->probe.totalBytes - 1));
            return false;
        }
    }

    if (ctx->useSegmentedParts) {
        // Pre-flight verify ALL segment part files exist and hold at least their full expected byte length
        // BEFORE modifying seg_0 or deleting a single segment file.
        for (size_t i = 0; i < sortedSegs.size(); ++i) {
            std::wstring segW = SegmentFilePathW(ctx->segmentDirPath, sortedSegs[i].index);
            uint64_t diskSize = 0;
            uint64_t expectedLen = sortedSegs[i].Length();
            if (!GetDiskFileSizeW(segW, diskSize) || diskSize < expectedLen) {
                DOPE_LOG_ERROR("DirectDownloader", "Pre-merge integrity check failed on seg_" +
                                                   std::to_string(sortedSegs[i].index) + ".part: disk=" +
                                                   std::to_string(diskSize) + " expected=" + std::to_string(expectedLen));
                return false;
            }
        }

        // Zero out stale network speed and sockets BEFORE transitioning into Rebuilding (exFAT merge)
        uint64_t totalFileBytes = ctx->probe.totalBytes > 0 ? ctx->probe.totalBytes : ctx->totalDownloadedBytes.load();
        uint64_t mergeTotalBytes = (totalFileBytes > sortedSegs[0].Length())
            ? (totalFileBytes - sortedSegs[0].Length())
            : totalFileBytes;
        {
            TaskProgress p = ctx->task->GetProgress();
            p.completedBytes = totalFileBytes;
            p.totalBytes = totalFileBytes;
            p.downloadSpeedBytesPerSec = 0;
            p.activeConnections = 0;
            p.etaSeconds = -1;
            p.mergeBytesCompleted = 0;
            p.mergeBytesTotal = mergeTotalBytes;
            p.mergeDiskSpeedBps = 0;
            p.mergeEtaSeconds = -1;
            p.progressPercent = 0.0;
            ctx->task->SetProgress(p);
        }
        ctx->task->SetStreamStage("Rebuilding file on disk...");
        ctx->task->SetState(DownloadState::Checking);
        if (Database::Instance().IsOpen()) {
            Database::Instance().UpdateTaskState(ctx->task->GetId(), DownloadState::Checking);
        }
        EventBus::Instance().Publish(TaskStateChangedEvent{ctx->task->GetId(), DownloadState::Downloading, DownloadState::Checking});

        std::wstring baseSegW = SegmentFilePathW(ctx->segmentDirPath, sortedSegs[0].index);
        HANDLE outH = CreateFileW(baseSegW.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (outH == INVALID_HANDLE_VALUE) {
            DOPE_LOG_ERROR("DirectDownloader", "Failed to open base segment for merge (Win32 " + std::to_string(GetLastError()) + ")");
            return false;
        }

        LARGE_INTEGER endPos;
        endPos.QuadPart = static_cast<LONGLONG>(sortedSegs[0].Length());
        if (!SetFilePointerEx(outH, endPos, nullptr, FILE_BEGIN) || !SetEndOfFile(outH)) {
            CloseHandle(outH);
            DOPE_LOG_ERROR("DirectDownloader", "Failed to position base segment for merge (Win32 " + std::to_string(GetLastError()) + ")");
            return false;
        }

        // Double-buffered 16 MB pipelined reader/writer: reader thread fills one buffer while writer flushes the other
        struct MergeSlot {
            std::vector<uint8_t> data;
            DWORD validBytes{0};
            bool readyForWrite{false};
        };
        MergeSlot slots[2];
        slots[0].data.resize(kMergeChunkSize);
        slots[1].data.resize(kMergeChunkSize);

        uint64_t totalMergedSoFar = 0;
        auto mergeStart = std::chrono::steady_clock::now();
        auto lastEmit = mergeStart;
        double emaDiskSpeed = 0.0;
        uint64_t lastEmitBytes = 0;

        for (size_t i = 1; i < sortedSegs.size(); ++i) {
            std::wstring segW = SegmentFilePathW(ctx->segmentDirPath, sortedSegs[i].index);
            HANDLE inH = CreateFileW(segW.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (inH == INVALID_HANDLE_VALUE) {
                CloseHandle(outH);
                DOPE_LOG_ERROR("DirectDownloader", "Missing segment file during merge: seg_" + std::to_string(sortedSegs[i].index));
                return false;
            }

            const uint64_t expectedLen = sortedSegs[i].Length();
            slots[0].validBytes = 0; slots[0].readyForWrite = false;
            slots[1].validBytes = 0; slots[1].readyForWrite = false;

            std::mutex pipeMtx;
            std::condition_variable pipeCv;
            bool readerDone = false;
            bool readerFailed = false;
            bool writerAborted = false;
            DWORD readerWinErr = 0;
            uint64_t readerBytesTotal = 0;

            std::thread readerThread([&]() {
                int slotIdx = 0;
                uint64_t remaining = expectedLen;
                while (remaining > 0) {
                    {
                        std::unique_lock<std::mutex> lk(pipeMtx);
                        pipeCv.wait(lk, [&]() { return !slots[slotIdx].readyForWrite || writerAborted; });
                        if (writerAborted) break;
                    }
                    DWORD toRead = static_cast<DWORD>(std::min<uint64_t>(kMergeChunkSize, remaining));
                    DWORD readBytes = 0;
                    if (!ReadFile(inH, slots[slotIdx].data.data(), toRead, &readBytes, nullptr) || readBytes == 0) {
                        std::lock_guard<std::mutex> lk(pipeMtx);
                        readerWinErr = GetLastError();
                        readerFailed = true;
                        readerDone = true;
                        pipeCv.notify_all();
                        return;
                    }
                    remaining -= readBytes;
                    readerBytesTotal += readBytes;
                    {
                        std::lock_guard<std::mutex> lk(pipeMtx);
                        slots[slotIdx].validBytes = readBytes;
                        slots[slotIdx].readyForWrite = true;
                    }
                    pipeCv.notify_all();
                    slotIdx ^= 1;
                }
                {
                    std::lock_guard<std::mutex> lk(pipeMtx);
                    readerDone = true;
                }
                pipeCv.notify_all();
            });

            uint64_t copied = 0;
            int writeSlot = 0;
            bool writeFailed = false;
            DWORD writeWinErr = 0;

            while (true) {
                DWORD bytesToWrite = 0;
                {
                    std::unique_lock<std::mutex> lk(pipeMtx);
                    pipeCv.wait(lk, [&]() { return slots[writeSlot].readyForWrite || readerDone; });
                    if (!slots[writeSlot].readyForWrite) {
                        break;
                    }
                    bytesToWrite = slots[writeSlot].validBytes;
                }

                DWORD written = 0;
                if (!WriteFile(outH, slots[writeSlot].data.data(), bytesToWrite, &written, nullptr) || written != bytesToWrite) {
                    writeWinErr = GetLastError();
                    writeFailed = true;
                    {
                        std::lock_guard<std::mutex> lk(pipeMtx);
                        writerAborted = true;
                        slots[writeSlot].readyForWrite = false;
                    }
                    pipeCv.notify_all();
                    break;
                }

                copied += written;
                totalMergedSoFar += written;

                {
                    std::lock_guard<std::mutex> lk(pipeMtx);
                    slots[writeSlot].readyForWrite = false;
                }
                pipeCv.notify_all();
                writeSlot ^= 1;

                // Emit live Rebuilding progress, disk write speed, and ETA every ~200ms
                auto now = std::chrono::steady_clock::now();
                double dt = std::chrono::duration<double>(now - lastEmit).count();
                if (dt >= 0.20) {
                    double instSpeed = static_cast<double>(totalMergedSoFar - lastEmitBytes) / dt;
                    emaDiskSpeed = (emaDiskSpeed <= 0.0) ? instSpeed : (0.65 * emaDiskSpeed + 0.35 * instSpeed);
                    uint64_t diskBps = static_cast<uint64_t>(std::max(0.0, emaDiskSpeed));
                    double pct = (mergeTotalBytes > 0)
                        ? std::clamp((static_cast<double>(totalMergedSoFar) / static_cast<double>(mergeTotalBytes)) * 100.0, 0.0, 99.9)
                        : 99.0;
                    int64_t eta = (diskBps > 0 && mergeTotalBytes > totalMergedSoFar)
                        ? static_cast<int64_t>((mergeTotalBytes - totalMergedSoFar) / diskBps)
                        : -1;

                    TaskProgress p = ctx->task->GetProgress();
                    p.downloadSpeedBytesPerSec = 0;
                    p.activeConnections = 0;
                    p.progressPercent = pct;
                    p.etaSeconds = eta;
                    p.mergeBytesCompleted = totalMergedSoFar;
                    p.mergeBytesTotal = mergeTotalBytes;
                    p.mergeDiskSpeedBps = diskBps;
                    p.mergeEtaSeconds = eta;
                    ctx->task->SetProgress(p);
                    EventBus::Instance().Publish(TaskProgressUpdatedEvent{ctx->task->GetId(), p});

                    lastEmit = now;
                    lastEmitBytes = totalMergedSoFar;
                }
            }

            if (readerThread.joinable()) readerThread.join();
            CloseHandle(inH);

            if (writeFailed) {
                CloseHandle(outH);
                DOPE_LOG_ERROR("DirectDownloader", "Write failed during pipelined segmented merge (Win32 " + std::to_string(writeWinErr) + ")");
                return false;
            }
            if (readerFailed) {
                CloseHandle(outH);
                DOPE_LOG_ERROR("DirectDownloader", "Short read during pipelined segmented merge on seg_" +
                                                   std::to_string(sortedSegs[i].index) + " (" + std::to_string(readerBytesTotal) +
                                                   "/" + std::to_string(expectedLen) + " bytes, Win32 " + std::to_string(readerWinErr) + ")");
                return false;
            }
            if (copied != expectedLen) {
                CloseHandle(outH);
                DOPE_LOG_ERROR("DirectDownloader", "Merged byte mismatch on seg_" + std::to_string(sortedSegs[i].index));
                return false;
            }
            // Safe to delete segment only after exact expectedLen bytes have been written to outH
            DeleteFileW(segW.c_str());
        }

        if (!FlushFileBuffers(outH)) {
            DOPE_LOG_WARN("DirectDownloader", "FlushFileBuffers warning on merged file (Win32 " + std::to_string(GetLastError()) + ")");
        }
        CloseHandle(outH);

        if (ctx->probe.totalBytes > 0) {
            uint64_t mergedSize = 0;
            if (!GetDiskFileSizeW(baseSegW, mergedSize) || mergedSize != ctx->probe.totalBytes) {
                DOPE_LOG_ERROR("DirectDownloader", "Final merged size mismatch: disk=" + std::to_string(mergedSize) +
                                                   " expected=" + std::to_string(ctx->probe.totalBytes));
                return false;
            }
        }

        if (!MoveFileExW(baseSegW.c_str(), targetW.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DOPE_LOG_ERROR("DirectDownloader", "MoveFileExW failed on merge finalize (Win32 " + std::to_string(GetLastError()) + ")");
            return false;
        }
        DeleteFileW(partW.c_str());
        std::error_code ec;
        std::filesystem::remove_all(Utf8ToWide(ctx->segmentDirPath), ec);
        std::filesystem::path partsRoot = std::filesystem::path(Utf8ToWide(ParentDirOf(ctx->task->GetTargetPath()))) / L".dope_parts";
        if (std::filesystem::exists(partsRoot, ec) && std::filesystem::is_empty(partsRoot, ec)) {
            std::filesystem::remove(partsRoot, ec);
        }
        DOPE_LOG_INFO("DirectDownloader", "Integrity check PASSED (exFAT Segmented): " +
                                          std::to_string(ctx->probe.totalBytes) + " bytes verified across " +
                                          std::to_string(sortedSegs.size()) + " contiguous segments (0 gaps, 0 overlaps).");
        return true;
    }

    if (ctx->probe.totalBytes > 0) {
        uint64_t partSize = 0;
        if (!GetDiskFileSizeW(partW, partSize) || partSize != ctx->probe.totalBytes) {
            DOPE_LOG_ERROR("DirectDownloader", "Part file integrity size mismatch: disk=" + std::to_string(partSize) +
                                               " expected=" + std::to_string(ctx->probe.totalBytes));
            return false;
        }
    }

    if (!MoveFileExW(partW.c_str(), targetW.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DOPE_LOG_ERROR("DirectDownloader", "MoveFileExW failed on finalize (Win32 " + std::to_string(GetLastError()) + ")");
        return false;
    }

    if (ctx->probe.totalBytes > 0) {
        uint64_t finalSize = 0;
        if (!GetDiskFileSizeW(targetW, finalSize) || finalSize != ctx->probe.totalBytes) {
            DOPE_LOG_ERROR("DirectDownloader", "Final file size verification failed: disk=" + std::to_string(finalSize) +
                                               " expected=" + std::to_string(ctx->probe.totalBytes));
            return false;
        }
    }
    DOPE_LOG_INFO("DirectDownloader", "Integrity check PASSED (" + ctx->task->GetStorageMode() + "): " +
                                      std::to_string(ctx->probe.totalBytes) + " bytes verified across " +
                                      std::to_string(sortedSegs.size()) + " contiguous segments (0 gaps, 0 overlaps).");
    return true;
#else
    std::vector<Segment> sortedSegs;
    {
        std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
        sortedSegs = ctx->segments;
    }
    std::sort(sortedSegs.begin(), sortedSegs.end(),
              [](const Segment& a, const Segment& b) { return a.startByte < b.startByte; });

    if (ctx->probe.supportsRange && ctx->probe.totalBytes > 0) {
        if (sortedSegs.empty() || sortedSegs.front().startByte != 0) {
            DOPE_LOG_ERROR("DirectDownloader", "Integrity check failed: missing start segment.");
            return false;
        }
        uint64_t expectedStart = 0;
        for (const auto& s : sortedSegs) {
            if (!s.isCompleted || s.startByte != expectedStart || s.endByte < s.startByte || s.currentByte <= s.endByte) {
                DOPE_LOG_ERROR("DirectDownloader", "Integrity check failed on segment #" + std::to_string(s.index));
                return false;
            }
            expectedStart = s.endByte + 1;
        }
        if (expectedStart != ctx->probe.totalBytes) {
            DOPE_LOG_ERROR("DirectDownloader", "Integrity check failed: byte total mismatch.");
            return false;
        }
    }

    auto segPathPosix = [&](uint32_t idx) -> std::string {
        return ctx->segmentDirPath + "/seg_" + std::to_string(idx) + ".part";
    };

    std::error_code ec;
    if (ctx->useSegmentedParts) {
        if (sortedSegs.empty()) return false;
        std::string baseSeg = segPathPosix(sortedSegs[0].index);
        for (const auto& s : sortedSegs) {
            std::string sp = segPathPosix(s.index);
            if (!std::filesystem::exists(sp, ec) || std::filesystem::file_size(sp, ec) < s.Length()) {
                DOPE_LOG_ERROR("DirectDownloader", "Segment file incomplete during merge: " + sp);
                return false;
            }
        }
        int outFd = ::open(baseSeg.c_str(), O_RDWR);
        if (outFd < 0) return false;
        if (::ftruncate(outFd, static_cast<off_t>(sortedSegs[0].Length())) != 0) {
            ::close(outFd);
            return false;
        }
        ::lseek(outFd, static_cast<off_t>(sortedSegs[0].Length()), SEEK_SET);
        std::vector<uint8_t> buf(4 * 1024 * 1024);
        for (size_t i = 1; i < sortedSegs.size(); ++i) {
            std::string sp = segPathPosix(sortedSegs[i].index);
            uint64_t need = sortedSegs[i].Length();
            int inFd = ::open(sp.c_str(), O_RDONLY);
            if (inFd < 0) { ::close(outFd); return false; }
            uint64_t copied = 0;
            while (copied < need) {
                size_t chunk = static_cast<size_t>(std::min<uint64_t>(buf.size(), need - copied));
                ssize_t r = ::read(inFd, buf.data(), chunk);
                if (r <= 0) { ::close(inFd); ::close(outFd); return false; }
                ssize_t off = 0;
                while (off < r) {
                    ssize_t w = ::write(outFd, buf.data() + off, static_cast<size_t>(r - off));
                    if (w < 0) { ::close(inFd); ::close(outFd); return false; }
                    off += w;
                }
                copied += static_cast<uint64_t>(r);
            }
            ::close(inFd);
            std::filesystem::remove(sp, ec);
        }
        ::fsync(outFd);
        ::close(outFd);
        if (ctx->probe.totalBytes > 0 && std::filesystem::file_size(baseSeg, ec) != ctx->probe.totalBytes) {
            return false;
        }
        std::filesystem::rename(baseSeg, ctx->task->GetTargetPath(), ec);
        if (ec) {
            ec.clear();
            std::filesystem::copy_file(baseSeg, ctx->task->GetTargetPath(), std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) return false;
            std::filesystem::remove(baseSeg, ec);
        }
        std::filesystem::remove(ctx->partFilePath, ec);
        std::filesystem::remove_all(ctx->segmentDirPath, ec);
        return true;
    }

    if (ctx->probe.totalBytes > 0) {
        if (!std::filesystem::exists(ctx->partFilePath, ec) ||
            std::filesystem::file_size(ctx->partFilePath, ec) != ctx->probe.totalBytes) {
            DOPE_LOG_ERROR("DirectDownloader", "Part file integrity size mismatch on POSIX finalize.");
            return false;
        }
    }
    std::filesystem::rename(ctx->partFilePath, ctx->task->GetTargetPath(), ec);
    if (ec) {
        ec.clear();
        std::filesystem::copy_file(ctx->partFilePath, ctx->task->GetTargetPath(), std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) return false;
        std::filesystem::remove(ctx->partFilePath, ec);
    }
    return true;
#endif
}

bool DirectDownloader::TryStealWork(std::shared_ptr<TaskContext> ctx, uint32_t& outNewSegmentIndex) {
    std::lock_guard<std::mutex> lock(ctx->segmentsMtx);

    // First look for any unstarted, incomplete idle segment
    for (auto& s : ctx->segments) {
        if (!s.isCompleted && !s.isActive && s.currentByte <= s.endByte) {
            s.isActive = true;
            s.statusText = "Connecting...";
            outNewSegmentIndex = s.index;
            return true;
        }
    }

    if (!ctx->probe.supportsRange) return false;

    uint64_t minSplitThreshold = (ctx->probe.totalBytes > 20ULL * 1024 * 1024)
        ? (1024ULL * 1024)
        : (256ULL * 1024);
    uint64_t safeBufferMargin = static_cast<uint64_t>(kWorkerWriteBufferSize) * 2ULL; // 512 KB ahead of flushed offset (2x RAM buffer)
    uint64_t minVictimRemaining = std::max<uint64_t>(minSplitThreshold * 2ULL, safeBufferMargin * 2ULL);

    int bestIdx = -1;
    uint64_t bestRemaining = 0;
    for (int i = 0; i < static_cast<int>(ctx->segments.size()); ++i) {
        const auto& s = ctx->segments[i];
        if (s.isCompleted || s.currentByte > s.endByte) continue;
        uint64_t rem = s.endByte - s.currentByte + 1;
        if (rem >= minVictimRemaining && rem > bestRemaining) {
            bestRemaining = rem;
            bestIdx = i;
        }
    }

    if (bestIdx < 0) return false;

    uint64_t half = bestRemaining / 2;
    uint64_t minSafeMid = ctx->segments[bestIdx].currentByte + safeBufferMargin;
    uint64_t mid = std::max<uint64_t>(ctx->segments[bestIdx].currentByte + half, minSafeMid);
    if (mid > ctx->segments[bestIdx].currentByte + 4096) {
        mid = (mid / 4096) * 4096;
    }
    if (mid < minSafeMid || mid <= ctx->segments[bestIdx].currentByte || mid > ctx->segments[bestIdx].endByte) {
        return false;
    }

    uint64_t oldEnd = ctx->segments[bestIdx].endByte;
    uint32_t victimIdx = ctx->segments[bestIdx].index;
    ctx->segments[bestIdx].endByte = mid - 1;

    Segment stolen;
    stolen.index = static_cast<uint32_t>(ctx->segments.size());
    stolen.startByte = mid;
    stolen.endByte = oldEnd;
    stolen.currentByte = mid;
    stolen.isCompleted = false;
    stolen.isActive = true;
    stolen.statusText = "Stealing range...";
    ctx->segments.push_back(stolen);

    outNewSegmentIndex = stolen.index;
    DOPE_LOG_DEBUG("DirectDownloader", "Dynamic split seg #" + std::to_string(victimIdx) +
                                      " -> new seg #" + std::to_string(stolen.index) +
                                      " [" + std::to_string(stolen.startByte) + "-" + std::to_string(stolen.endByte) + "]");
    return true;
}

bool DirectDownloader::TryRefreshEffectiveUrl(std::shared_ptr<TaskContext> ctx) {
    if (!ctx || !ctx->task || ctx->stopRequested) return false;
    {
        std::lock_guard<std::mutex> lk(ctx->urlMtx);
        auto now = std::chrono::steady_clock::now();
        if (ctx->lastUrlRefresh.time_since_epoch().count() > 0 &&
            std::chrono::duration_cast<std::chrono::seconds>(now - ctx->lastUrlRefresh).count() < 8) {
            return true; // Another worker already refreshed within the last 8s
        }
        ctx->lastUrlRefresh = now;
    }

    const std::string srcUrl = ctx->task->GetSourceUrl();
    auto fresh = ProbeUrl(srcUrl, ctx->task->GetReferrer(), ctx->task->GetCookies(),
                          ctx->task->GetUserAgent(), ctx->curlShare);
    if ((fresh.httpCode != 200 && fresh.httpCode != 206) || !fresh.errorMsg.empty()) {
        return false;
    }
    if (ctx->expectBinaryPayload && IsHtmlContentType(fresh.contentType)) {
        return false;
    }
    if (ctx->probe.supportsRange && (!fresh.supportsRange || (ctx->probe.totalBytes > 0 && fresh.totalBytes != ctx->probe.totalBytes))) {
        return false;
    }
    if (!fresh.finalUrl.empty()) {
        std::lock_guard<std::mutex> lk(ctx->urlMtx);
        ctx->activeUrl = fresh.finalUrl;
        DOPE_LOG_INFO("DirectDownloader", "Auto-refreshed CDN redirect URL for task [" + ctx->task->GetId() + "]");
        return true;
    }
    return false;
}

void DirectDownloader::WorkerLoop(std::shared_ptr<TaskContext> ctx, uint32_t initialSegmentIndex) {
    uint32_t segIdx = initialSegmentIndex;

    auto writeCb = +[](char* ptr, size_t size, size_t nmemb, void* userdata) -> size_t {
        size_t incoming = size * nmemb;
        auto* ws = static_cast<WorkerWriteState*>(userdata);
        if (!ws || !ws->ctx || ws->ctx->stopRequested || ws->ctx->diskError) {
            return 0;
        }
        if (incoming == 0) return 0;

        auto& ctxPtr = ws->ctx;
        bool supportsRange = ctxPtr->probe.supportsRange;

        // Validate HTTP status, Content-Type, and byte range on very first body byte BEFORE touching disk.
        // Prevents writing HTML error pages or byte-0 data into mid-file offsets under ANY circumstance.
        if (!ws->headerValidated) {
            ws->headerValidated = true;
            if (ws->responseHttpCode != 200 && ws->responseHttpCode != 206) {
                ws->rangeMismatch = true;
                ws->protocolErr = "Server returned unexpected HTTP " + std::to_string(ws->responseHttpCode);
                return 0;
            }
            if (ctxPtr->expectBinaryPayload && IsHtmlContentType(ws->responseContentType)) {
                ws->rangeMismatch = true;
                ws->protocolErr = "Server returned HTML page instead of file (link expired or blocked)";
                return 0;
            }
            // HARD INVARIANT: Any non-zero write offset MUST be backed by HTTP 206 + exact Content-Range start!
            if (ws->expectedReqStart > 0) {
                if (!supportsRange || ws->responseHttpCode != 206) {
                    ws->rangeMismatch = true;
                    ws->protocolErr = "Server returned HTTP " + std::to_string(ws->responseHttpCode) +
                                      " instead of 206 Partial Content for offset " + std::to_string(ws->expectedReqStart);
                    return 0;
                }
                if (!ws->hasContentRange || ws->responseRangeStart != ws->expectedReqStart) {
                    ws->rangeMismatch = true;
                    ws->protocolErr = "Content-Range mismatch (expected start " +
                                      std::to_string(ws->expectedReqStart) + ", got " +
                                      (ws->hasContentRange ? std::to_string(ws->responseRangeStart) : std::string("none")) + ")";
                    return 0;
                }
            }
            if (supportsRange && ws->hasContentRange) {
                if (ws->responseRangeStart != ws->expectedReqStart) {
                    ws->rangeMismatch = true;
                    ws->protocolErr = "Content-Range start mismatch (expected " +
                                      std::to_string(ws->expectedReqStart) + ", got " +
                                      std::to_string(ws->responseRangeStart) + ")";
                    return 0;
                }
                if (ws->responseRangeTotal > 0 && ctxPtr->probe.totalBytes > 0 &&
                    ws->responseRangeTotal != ctxPtr->probe.totalBytes) {
                    ws->rangeMismatch = true;
                    ws->protocolErr = "Remote file size changed mid-transfer (" +
                                      std::to_string(ws->responseRangeTotal) + " vs " +
                                      std::to_string(ctxPtr->probe.totalBytes) + ")";
                    return 0;
                }
            }
        }

        if (!ws->receivedFirstByte) {
            ws->receivedFirstByte = true;
            std::lock_guard<std::mutex> lock(ctxPtr->segmentsMtx);
            Segment& seg = ctxPtr->segments[ws->segmentIndex];
            ws->cachedSegEnd = seg.endByte;
            seg.statusText = "Receiving data...";
        }

        size_t accepted = incoming;
        bool reachedBoundary = false;

        if (supportsRange && ws->cachedSegEnd > 0) {
            if (ws->pendingOffset > ws->cachedSegEnd) {
                ws->hitSplitBoundary = true;
                if (!ws->FlushBuffer(true)) {
                    ctxPtr->diskError = true;
                    ctxPtr->stopRequested = true;
                }
                return 0;
            }
            uint64_t remaining = ws->cachedSegEnd - ws->pendingOffset + 1;
            if (accepted >= remaining) {
                accepted = static_cast<size_t>(remaining);
                reachedBoundary = (accepted < incoming);
            }
        }

        if (accepted > 0) {
            ws->owner->ThrottleWrite(ctxPtr, accepted);
            if (ctxPtr->stopRequested) return 0;

            if (ws->buffer.empty()) {
                ws->bufferStartOffset = ws->pendingOffset;
            }
            ws->buffer.insert(ws->buffer.end(),
                              reinterpret_cast<const uint8_t*>(ptr),
                              reinterpret_cast<const uint8_t*>(ptr) + accepted);
            ws->pendingOffset += accepted;

            auto now = std::chrono::steady_clock::now();
            bool firstPacketFlush = (ws->bytesFlushedThisAttempt == 0 && ws->buffer.size() >= 16384);
            bool timeToFlush = firstPacketFlush ||
                               (ws->buffer.size() >= kWorkerWriteBufferSize) ||
                               (ws->buffer.size() >= 16384 &&
                                std::chrono::duration_cast<std::chrono::milliseconds>(now - ws->lastFlushTime).count() >= 160);

            if (timeToFlush) {
                if (!ws->FlushBuffer(false)) {
                    ctxPtr->diskError = true;
                    ctxPtr->stopRequested = true;
                    return 0;
                }
                if (ws->hitSplitBoundary) {
                    return 0;
                }
            }
        }

        if (reachedBoundary) {
            ws->hitSplitBoundary = true;
            if (!ws->FlushBuffer(true)) {
                ctxPtr->diskError = true;
                ctxPtr->stopRequested = true;
            }
            return 0; // Abort curl cleanly at new split boundary
        }

        return incoming;
    };

    while (!ctx->stopRequested && !ctx->diskError) {
        Segment localSeg;
        {
            std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
            if (segIdx >= ctx->segments.size()) break;
            localSeg = ctx->segments[segIdx];
            if (localSeg.isCompleted) {
                localSeg.isActive = false;
                ctx->segments[segIdx].isActive = false;
            }
        }

        if (localSeg.isCompleted || (ctx->probe.supportsRange && localSeg.currentByte > localSeg.endByte)) {
            {
                std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
                if (segIdx < ctx->segments.size()) {
                    ctx->segments[segIdx].isCompleted = true;
                    ctx->segments[segIdx].isActive = false;
                    ctx->segments[segIdx].speedBytesPerSec = 0;
                    ctx->segments[segIdx].statusText = "Completed";
                }
            }
            if (!TryStealWork(ctx, segIdx)) break;
            continue;
        }

        WorkerWriteState ws;
        ws.owner = this;
        ws.ctx = ctx;
        ws.segmentIndex = segIdx;
        ws.segStartByte = localSeg.startByte;
        ws.buffer.reserve(kWorkerWriteBufferSize + 65536);

#ifdef _WIN32
        std::wstring openPathW = ctx->useSegmentedParts
            ? SegmentFilePathW(ctx->segmentDirPath, segIdx)
            : Utf8ToWide(ctx->partFilePath);
        ws.handle = CreateFileW(openPathW.c_str(), GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (ws.handle == INVALID_HANDLE_VALUE) {
            ctx->diskError = true;
            ctx->task->SetErrorMessage("Failed to open segment file (Win32 " + std::to_string(GetLastError()) + ")");
            break;
        }
#else
        std::string openPath = ctx->useSegmentedParts
            ? (ctx->segmentDirPath + "/seg_" + std::to_string(segIdx) + ".part")
            : ctx->partFilePath;
        ws.fd = ::open(openPath.c_str(), O_CREAT | O_RDWR, 0644);
        if (ws.fd < 0) {
            ctx->diskError = true;
            ctx->task->SetErrorMessage("Failed to open segment file (errno " + std::to_string(errno) + ")");
            break;
        }
#endif

        constexpr uint32_t kMaxConsecutiveRetries = 30;
        uint32_t consecutiveRetries = 0;
        bool segmentDone = false;

        while (consecutiveRetries <= kMaxConsecutiveRetries && !ctx->stopRequested && !ctx->diskError) {
            uint64_t reqStart = 0;
            uint64_t reqEnd = 0;
            {
                std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
                Segment& s = ctx->segments[segIdx];
                reqStart = s.currentByte;
                reqEnd = s.endByte;
                if (ctx->probe.supportsRange && reqStart > reqEnd) {
                    s.isCompleted = true;
                    s.isActive = false;
                    s.speedBytesPerSec = 0;
                    s.statusText = "Completed";
                    segmentDone = true;
                    break;
                }
                s.isActive = true;
                s.retryCount = consecutiveRetries;
                s.statusText = (consecutiveRetries == 0)
                    ? "Connecting..."
                    : ("Retrying (" + std::to_string(consecutiveRetries) + "/" + std::to_string(kMaxConsecutiveRetries) + ")...");
            }

            ws.expectedReqStart = reqStart;
            ws.cachedSegEnd = reqEnd;
            ws.hitSplitBoundary = false;
            ws.receivedFirstByte = false;
            ws.headerValidated = false;
            ws.rangeMismatch = false;
            ws.responseHttpCode = 0;
            ws.hasContentRange = false;
            ws.responseRangeStart = 0;
            ws.responseRangeEnd = 0;
            ws.responseRangeTotal = 0;
            ws.responseContentType.clear();
            ws.protocolErr.clear();
            ws.bytesFlushedThisAttempt = 0;
            ws.buffer.clear();
            ws.bufferStartOffset = reqStart;
            ws.pendingOffset = reqStart;
            ws.lastFlushTime = std::chrono::steady_clock::now();

            CURL* curl = curl_easy_init();
            if (!curl) break;

            std::string url;
            {
                std::lock_guard<std::mutex> lk(ctx->urlMtx);
                url = !ctx->activeUrl.empty() ? ctx->activeUrl
                    : (!ctx->probe.finalUrl.empty() ? ctx->probe.finalUrl : ctx->task->GetSourceUrl());
            }
            ApplyCommonCurlOptions(curl, url, ctx->task->GetReferrer(), ctx->task->GetCookies(),
                                   ctx->task->GetUserAgent(), ctx->curlShare, ctx->probe.supportsRange);
            curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
            curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
            curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
            curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, WorkerHeaderCallback);
            curl_easy_setopt(curl, CURLOPT_HEADERDATA, &ws);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, +writeCb);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ws);

            std::string rangeHeader;
            if (ctx->probe.supportsRange) {
                rangeHeader = std::to_string(reqStart) + "-" + std::to_string(reqEnd);
                curl_easy_setopt(curl, CURLOPT_RANGE, rangeHeader.c_str());
            }

            CURLcode rc = curl_easy_perform(curl);
            long httpCode = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
            curl_easy_cleanup(curl);

            bool syncToDisk = ctx->stopRequested || ws.hitSplitBoundary || (rc == CURLE_OK);
            if (!ws.FlushBuffer(syncToDisk)) {
                ctx->diskError = true;
                ctx->task->SetErrorMessage(ws.diskErr);
                break;
            }

            if (ctx->stopRequested || ctx->diskError) break;

            if (ws.rangeMismatch) {
                DOPE_LOG_WARN("DirectDownloader", "Seg #" + std::to_string(segIdx) + " protocol guard: " + ws.protocolErr);
                ++consecutiveRetries;
                if (consecutiveRetries <= 3) {
                    TryRefreshEffectiveUrl(ctx);
                }
                if (consecutiveRetries > kMaxConsecutiveRetries) {
                    std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
                    ctx->segments[segIdx].isActive = false;
                    ctx->segments[segIdx].speedBytesPerSec = 0;
                    ctx->segments[segIdx].statusText = ws.protocolErr;
                    break;
                }
                int delayMs = std::min(15000, 800 * (1 << std::min<uint32_t>(consecutiveRetries, 4)));
                for (int slept = 0; slept < delayMs && !ctx->stopRequested; slept += 50) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
                continue;
            }

            if (ws.hitSplitBoundary) {
                std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
                Segment& s = ctx->segments[segIdx];
                if (s.currentByte > s.endByte) {
                    s.isCompleted = true;
                    s.isActive = false;
                    s.speedBytesPerSec = 0;
                    s.statusText = "Completed";
                    segmentDone = true;
                    break;
                }
            }

            if (rc == CURLE_OK && (httpCode == 200 || httpCode == 206)) {
                std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
                Segment& s = ctx->segments[segIdx];
                if (!ctx->probe.supportsRange || s.currentByte > s.endByte) {
                    s.isCompleted = true;
                    s.isActive = false;
                    s.speedBytesPerSec = 0;
                    s.statusText = "Completed";
                    segmentDone = true;
                    break;
                }
            }

            // If this attempt made real forward progress before a transient drop, reset retry counter
            // so multi-hour 80-200+ GB downloads survive periodic ISP hiccups seamlessly.
            if (ws.bytesFlushedThisAttempt > 0) {
                consecutiveRetries = 0;
            }

            // Rate limit / transient server errors -> backoff retry
            if (httpCode == 429 || httpCode == 503) {
                ctx->rateLimitHits++;
            }

            // Presigned CDN URLs (e.g. VikingFile -> OVH S3) may expire or rotate edge nodes mid-download:
            // auto-refresh redirect URL from original sourceUrl before failing!
            bool refreshedExpiredCdn = false;
            if ((httpCode == 403 || httpCode == 410 || consecutiveRetries == 2 || consecutiveRetries == 6) &&
                url != ctx->task->GetSourceUrl()) {
                refreshedExpiredCdn = TryRefreshEffectiveUrl(ctx);
            }

            bool retryable = refreshedExpiredCdn ||
                              (httpCode == 429 || httpCode == 500 || httpCode == 502 || httpCode == 503 || httpCode == 504 ||
                               rc == CURLE_OPERATION_TIMEDOUT || rc == CURLE_RECV_ERROR || rc == CURLE_PARTIAL_FILE ||
                               rc == CURLE_GOT_NOTHING || rc == CURLE_COULDNT_CONNECT || rc == CURLE_SEND_ERROR ||
                               rc == CURLE_COULDNT_RESOLVE_HOST || rc == CURLE_SSL_CONNECT_ERROR);

            ++consecutiveRetries;
            if (!retryable || consecutiveRetries > kMaxConsecutiveRetries) {
                std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
                ctx->segments[segIdx].isActive = false;
                ctx->segments[segIdx].speedBytesPerSec = 0;
                ctx->segments[segIdx].statusText = (httpCode >= 400)
                    ? ("HTTP " + std::to_string(httpCode) + (httpCode == 403 ? " (link expired — click Refresh Link)" : ""))
                    : std::string(curl_easy_strerror(rc));
                break;
            }

            // Progressive backoff up to 30s (survives ~12 minutes of temporary router/Wi-Fi drops)
            int delayMs = std::min(30000, 600 * (1 << std::min<uint32_t>(consecutiveRetries - 1, 6)));
            for (int slept = 0; slept < delayMs && !ctx->stopRequested; slept += 50) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }

#ifdef _WIN32
        if (ws.handle != INVALID_HANDLE_VALUE) {
            if (ctx->useSegmentedParts) {
                std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
                if (segIdx < ctx->segments.size() && ctx->segments[segIdx].isCompleted) {
                    LARGE_INTEGER segLen;
                    segLen.QuadPart = static_cast<LONGLONG>(ctx->segments[segIdx].Length());
                    SetFilePointerEx(ws.handle, segLen, nullptr, FILE_BEGIN);
                    SetEndOfFile(ws.handle);
                }
            }
            FlushFileBuffers(ws.handle);
            CloseHandle(ws.handle);
            ws.handle = INVALID_HANDLE_VALUE;
        }
#else
        if (ws.fd >= 0) {
            if (ctx->useSegmentedParts) {
                std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
                if (segIdx < ctx->segments.size() && ctx->segments[segIdx].isCompleted) {
                    if (::ftruncate(ws.fd, static_cast<off_t>(ctx->segments[segIdx].Length())) != 0) {
                        DOPE_LOG_WARN("DirectDownloader", "POSIX segment ftruncate warning");
                    }
                }
            }
            ::fsync(ws.fd);
            ::close(ws.fd);
            ws.fd = -1;
        }
#endif

        if (!segmentDone) break;
        if (!TryStealWork(ctx, segIdx)) break;
    }

    {
        std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
        if (segIdx < ctx->segments.size()) {
            ctx->segments[segIdx].isActive = false;
            ctx->segments[segIdx].speedBytesPerSec = 0;
        }
    }
    ctx->activeWorkers--;
}

void DirectDownloader::RunTaskCoordinator(std::shared_ptr<TaskContext> ctx) {
#ifdef _WIN32
    // Prevent Windows idle sleep while this download is active (automatically released on return)
    SystemWakeLockGuard wakeLock;
#endif
    TaskId id = ctx->task->GetId();
    ctx->expectBinaryPayload = IsLikelyBinaryFilePath(ctx->task->GetTargetPath()) ||
                               IsLikelyBinaryFilePath(ctx->task->GetFileName());
    DOPE_LOG_INFO("DirectDownloader", "Probing server for task [" + id + "]: " + ctx->task->GetSourceUrl());

    ctx->task->SetState(DownloadState::Connecting);
    if (Database::Instance().IsOpen()) {
        Database::Instance().UpdateTaskState(id, DownloadState::Connecting);
    }
    EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Queued, DownloadState::Connecting});

    // Fast path: if DownloadConfirmDialog already finished pre-fetching the exact expected byte count,
    // adopt it immediately without paying for a second network probe round-trip!
    {
        std::string specPath = ctx->task->GetSpeculativeTempPath();
        uint64_t expectedKnown = ctx->task->GetProgress().totalBytes;
        if (!specPath.empty() && expectedKnown > 0) {
            uint64_t specSize = 0;
            bool moved = false;
#ifdef _WIN32
            std::wstring specW = Utf8ToWide(specPath);
            if (GetDiskFileSizeW(specW, specSize) && specSize == expectedKnown) {
                std::wstring targetW = Utf8ToWide(ctx->task->GetTargetPath());
                CreateParentDirectoriesW(targetW);
                moved = MoveFileExW(specW.c_str(), targetW.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
            }
#else
            std::error_code ec;
            if (std::filesystem::exists(specPath, ec)) {
                specSize = std::filesystem::file_size(specPath, ec);
                if (!ec && specSize == expectedKnown) {
                    std::filesystem::path targetP(ctx->task->GetTargetPath());
                    if (targetP.has_parent_path()) std::filesystem::create_directories(targetP.parent_path(), ec);
                    std::filesystem::rename(specPath, targetP, ec);
                    if (ec) {
                        ec.clear();
                        std::filesystem::copy_file(specPath, targetP, std::filesystem::copy_options::overwrite_existing, ec);
                        if (!ec) std::filesystem::remove(specPath, ec);
                    }
                    moved = !ec;
                }
            }
#endif
            if (moved) {
                ctx->task->SetSpeculativeTempPath("");
                ctx->task->SetStorageMode("Instant Pre-Fetch");
                ctx->task->SetResumeCapable(1);
                ctx->isCompleted = true;
                ctx->task->UpdateProgress(specSize, specSize, 0, 0);
                ctx->task->SetState(DownloadState::Completed);
                if (Database::Instance().IsOpen()) Database::Instance().SaveTask(ctx->task);
                EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Connecting, DownloadState::Completed});
                DOPE_LOG_INFO("DirectDownloader", "Instant pre-fetch handoff completed for [" + id + "] (" + std::to_string(specSize) + " bytes)");
                return;
            }
        }
    }

    ctx->curlShare = std::make_shared<SharedCurlContext>();
#ifdef _WIN32
    bool hasPartial = std::filesystem::exists(Utf8ToWide(ctx->partFilePath)) ||
                      std::filesystem::exists(Utf8ToWide(ctx->segmentDirPath));
#else
    std::error_code partialEc;
    bool hasPartial = std::filesystem::exists(ctx->partFilePath, partialEc) ||
                      std::filesystem::exists(ctx->segmentDirPath, partialEc);
#endif
    auto cachedProbe = ctx->task->TakeCachedProbe();
    if (!hasPartial && cachedProbe.valid && (cachedProbe.httpCode == 200 || cachedProbe.httpCode == 206)) {
        ctx->probe.httpCode = cachedProbe.httpCode;
        ctx->probe.totalBytes = cachedProbe.totalBytes;
        ctx->probe.supportsRange = cachedProbe.supportsRange;
        ctx->probe.isChunked = cachedProbe.isChunked;
        ctx->probe.etag = std::move(cachedProbe.etag);
        ctx->probe.lastModified = std::move(cachedProbe.lastModified);
        ctx->probe.contentType = std::move(cachedProbe.contentType);
        ctx->probe.finalUrl = std::move(cachedProbe.finalUrl);
        DOPE_LOG_INFO("DirectDownloader", "Using pre-resolved probe for [" + id + "] (0ms instant start)");
    } else {
        ctx->probe = ProbeUrl(ctx->task->GetSourceUrl(),
                              ctx->task->GetReferrer(),
                              ctx->task->GetCookies(),
                              ctx->task->GetUserAgent(),
                              ctx->curlShare);
    }

    if (ctx->stopRequested) {
        if (ctx->isPaused) {
            ctx->task->SetState(DownloadState::Paused);
            if (Database::Instance().IsOpen()) Database::Instance().UpdateTaskState(id, DownloadState::Paused);
            EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Connecting, DownloadState::Paused});
        }
        return;
    }

    auto failProbePreservingState = [&](const std::string& err) {
        ctx->task->SetErrorMessage(err);
        ctx->task->SetState(DownloadState::Error);
        if (Database::Instance().IsOpen()) Database::Instance().UpdateTaskState(id, DownloadState::Error, err);
        EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Connecting, DownloadState::Error});
        DOPE_LOG_ERROR("DirectDownloader", "Probe/resume guard rejected task [" + id + "]: " + err);
    };

    // Strict probe check: ONLY HTTP 200 or 206 with zero error are accepted! (Blocks HTTP 302 size=0 poison!)
    if ((ctx->probe.httpCode != 200 && ctx->probe.httpCode != 206) || !ctx->probe.errorMsg.empty()) {
        std::string err = ctx->probe.errorMsg.empty()
            ? ("HTTP Error " + std::to_string(ctx->probe.httpCode))
            : ctx->probe.errorMsg;
        failProbePreservingState(err);
        return;
    }

    // Block HTML error/expired-link pages from ever overwriting a binary file (.pkg/.zip/.iso/.mp4/...)
    if (ctx->expectBinaryPayload && IsHtmlContentType(ctx->probe.contentType)) {
        failProbePreservingState("Server returned an HTML page instead of the file (link may have expired — click Refresh Link)");
        return;
    }

    {
        std::lock_guard<std::mutex> lk(ctx->urlMtx);
        ctx->activeUrl = !ctx->probe.finalUrl.empty() ? ctx->probe.finalUrl : ctx->task->GetSourceUrl();
    }

    // Load any existing partial segments FIRST so we can validate resume safety BEFORE touching disk or overwriting totalBytes!
    std::vector<Segment> preloadedSegs;
    if (hasPartial) {
        if (Database::Instance().IsOpen()) {
            preloadedSegs = Database::Instance().LoadSegments(id);
        }
        if (preloadedSegs.empty()) {
            std::lock_guard<std::mutex> lock(tasksMtx_);
            auto cit = cachedSegments_.find(id);
            if (cit != cachedSegments_.end()) {
                preloadedSegs = cit->second;
            }
        }
    }

    uint64_t knownPrevTotal = ctx->task->GetProgress().totalBytes;
    uint64_t preloadedDone = 0;
    uint64_t segInferredTotal = 0;
    for (const auto& s : preloadedSegs) {
        preloadedDone += s.Downloaded();
        if (s.endByte > 0 && s.endByte + 1 > segInferredTotal) {
            segInferredTotal = s.endByte + 1;
        }
    }
    if (knownPrevTotal == 0 && segInferredTotal > 0) {
        knownPrevTotal = segInferredTotal;
    }

    // ETag invalidation check on resume
    std::string oldETag = ctx->task->GetETag();
    bool etagChanged = (!oldETag.empty() && !ctx->probe.etag.empty() && oldETag != ctx->probe.etag);

    // IRONCLAD RESUME GUARD: NEVER wipe or corrupt an existing multi-segment / partial download if Range disappeared or size vanished!
    if (hasPartial && !preloadedSegs.empty() && (preloadedDone > 0 || preloadedSegs.size() > 1)) {
        if (!ctx->probe.supportsRange) {
            failProbePreservingState("Resume blocked: server did not support Range requests (HTTP " +
                                     std::to_string(ctx->probe.httpCode) + "). Partial data preserved — click Refresh Link.");
            return;
        }
        if (ctx->probe.totalBytes == 0) {
            failProbePreservingState("Resume blocked: server returned unknown size (0 B). Partial data preserved — click Refresh Link.");
            return;
        }
        if (!etagChanged && knownPrevTotal > 0 && ctx->probe.totalBytes != knownPrevTotal) {
            failProbePreservingState("Resume blocked: remote file size changed (" +
                                     std::to_string(ctx->probe.totalBytes) + " vs " + std::to_string(knownPrevTotal) +
                                     " bytes). Partial file preserved — use Refresh Link or restart fresh.");
            return;
        }
    }

    if (!ctx->probe.etag.empty()) ctx->task->SetETag(ctx->probe.etag);
    if (!ctx->probe.lastModified.empty()) ctx->task->SetLastModified(ctx->probe.lastModified);

    if (etagChanged) {
        DOPE_LOG_WARN("DirectDownloader", "Server ETag changed for [" + id + "], restarting clean download.");
        preloadedSegs.clear();
        std::error_code ec;
#ifdef _WIN32
        std::filesystem::remove(Utf8ToWide(ctx->partFilePath), ec);
        std::filesystem::remove_all(Utf8ToWide(ctx->segmentDirPath), ec);
#else
        std::filesystem::remove(ctx->partFilePath, ec);
        std::filesystem::remove_all(ctx->segmentDirPath, ec);
#endif
        if (Database::Instance().IsOpen()) Database::Instance().ClearSegments(id);
    }

    // Persist range/resume capability on the task immediately so UI never sticks on "Checking..."
    ctx->task->SetResumeCapable(ctx->probe.supportsRange ? 1 : 0);

    // Adopt speculative pre-download file if DownloadConfirmDialog already finished fetching it
    {
        std::string specPath = ctx->task->GetSpeculativeTempPath();
        if (!specPath.empty()) {
            ctx->task->SetSpeculativeTempPath("");
            uint64_t specSize = 0;
            bool moved = false;
#ifdef _WIN32
            std::wstring specW = Utf8ToWide(specPath);
            if (GetDiskFileSizeW(specW, specSize) && specSize > 0 &&
                ctx->probe.totalBytes > 0 && specSize == ctx->probe.totalBytes) {
                std::wstring targetW = Utf8ToWide(ctx->task->GetTargetPath());
                CreateParentDirectoriesW(targetW);
                moved = MoveFileExW(specW.c_str(), targetW.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
            }
            if (!moved) DeleteFileW(specW.c_str());
#else
            std::error_code ec;
            if (std::filesystem::exists(specPath, ec)) {
                specSize = std::filesystem::file_size(specPath, ec);
                if (!ec && specSize > 0 && ctx->probe.totalBytes > 0 && specSize == ctx->probe.totalBytes) {
                    std::filesystem::path targetP(ctx->task->GetTargetPath());
                    if (targetP.has_parent_path()) std::filesystem::create_directories(targetP.parent_path(), ec);
                    std::filesystem::rename(specPath, targetP, ec);
                    if (ec) {
                        ec.clear();
                        std::filesystem::copy_file(specPath, targetP, std::filesystem::copy_options::overwrite_existing, ec);
                        if (!ec) std::filesystem::remove(specPath, ec);
                    }
                    moved = !ec;
                }
            }
            if (!moved) std::filesystem::remove(specPath, ec);
#endif
            if (moved) {
                ctx->task->SetStorageMode("Instant Pre-Fetch");
                ctx->isCompleted = true;
                ctx->task->UpdateProgress(specSize, specSize, 0, 0);
                ctx->task->SetState(DownloadState::Completed);
                if (Database::Instance().IsOpen()) Database::Instance().SaveTask(ctx->task);
                EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Connecting, DownloadState::Completed});
                DOPE_LOG_INFO("DirectDownloader", "Adopted completed speculative pre-download for [" + id + "] (" + std::to_string(specSize) + " bytes)");
                return;
            }
        }
    }

    // Determine storage mode (NTFS Sparse vs exFAT Segmented vs Single Stream)
    uint32_t numSegments = (ctx->probe.supportsRange && ctx->probe.totalBytes >= 512ULL * 1024)
        ? ctx->maxConnections
        : 1;

    bool sparseSupported = VolumeSupportsSparseFiles(ctx->task->GetTargetPath());
    StorageStrategy strat = storageStrategy_.load();
    if (strat == StorageStrategy::ForceSparseNtfs) sparseSupported = true;
    else if (strat == StorageStrategy::ForceSegmentedExFat) sparseSupported = false;

    if (!ctx->probe.supportsRange || numSegments <= 1) {
        ctx->useSegmentedParts = false;
        ctx->useSparseFile = false;
        ctx->task->SetStorageMode("Single Stream");
    } else if (sparseSupported) {
        ctx->useSegmentedParts = false;
        ctx->useSparseFile = true;
        ctx->task->SetStorageMode("NTFS Sparse");
    } else {
        ctx->useSegmentedParts = true;
        ctx->useSparseFile = false;
        ctx->task->SetStorageMode("exFAT Segmented");
    }

    DOPE_LOG_INFO("DirectDownloader", "Probe OK [" + id + "]: HTTP " + std::to_string(ctx->probe.httpCode) +
                                      " | size=" + std::to_string(ctx->probe.totalBytes) +
                                      " | range=" + std::string(ctx->probe.supportsRange ? "yes" : "no") +
                                      " | mode=" + ctx->task->GetStorageMode() +
                                      " | sockets=" + std::to_string(numSegments));

    // Reuse validated preloaded segments on resume
    std::vector<Segment> loadedSegs = (!etagChanged && hasPartial) ? std::move(preloadedSegs) : std::vector<Segment>{};

    if (!loadedSegs.empty()) {
        uint64_t alreadyDone = 0;
        for (auto& s : loadedSegs) {
            s.isActive = false;
            s.speedBytesPerSec = 0;
#ifdef _WIN32
            // On exFAT segmented mode, clamp each segment's resume offset against actual bytes on disk.
            // Eliminates any silent zero-fill hole after unexpected power loss or USB SSD disconnect.
            if (ctx->useSegmentedParts) {
                uint64_t diskSize = 0;
                std::wstring segW = SegmentFilePathW(ctx->segmentDirPath, s.index);
                if (!GetDiskFileSizeW(segW, diskSize)) {
                    diskSize = 0;
                }
                uint64_t maxVerifiedOffset = s.startByte + diskSize;
                if (s.currentByte > maxVerifiedOffset) {
                    DOPE_LOG_WARN("DirectDownloader", "Rewinding seg #" + std::to_string(s.index) +
                                                      " from " + std::to_string(s.currentByte) +
                                                      " to disk-verified offset " + std::to_string(maxVerifiedOffset));
                    s.currentByte = maxVerifiedOffset;
                    s.isCompleted = false;
                }
                if (s.isCompleted && diskSize < s.Length()) {
                    s.currentByte = maxVerifiedOffset;
                    s.isCompleted = false;
                }
            }
#else
            if (ctx->useSegmentedParts) {
                std::error_code sec;
                std::string segP = ctx->segmentDirPath + "/seg_" + std::to_string(s.index) + ".part";
                uint64_t diskSize = std::filesystem::exists(segP, sec) ? std::filesystem::file_size(segP, sec) : 0;
                uint64_t maxVerifiedOffset = s.startByte + diskSize;
                if (s.currentByte > maxVerifiedOffset) {
                    s.currentByte = maxVerifiedOffset;
                    s.isCompleted = false;
                }
                if (s.isCompleted && diskSize < s.Length()) {
                    s.currentByte = maxVerifiedOffset;
                    s.isCompleted = false;
                }
            }
#endif
            s.statusText = s.isCompleted ? "Completed" : "Queued";
            alreadyDone += s.Downloaded();
        }
        ctx->segments = std::move(loadedSegs);
        ctx->totalDownloadedBytes = alreadyDone;
    } else {
        ctx->segments.clear();
        if (numSegments == 1 || ctx->probe.totalBytes == 0) {
            Segment s;
            s.index = 0;
            s.startByte = 0;
            s.endByte = (ctx->probe.totalBytes > 0) ? (ctx->probe.totalBytes - 1) : 0;
            s.currentByte = 0;
            s.statusText = "Connecting...";
            ctx->segments.push_back(s);
        } else {
            uint64_t chunk = ctx->probe.totalBytes / numSegments;
            uint64_t offset = 0;
            for (uint32_t i = 0; i < numSegments; ++i) {
                Segment s;
                s.index = i;
                s.startByte = offset;
                s.endByte = (i == numSegments - 1) ? (ctx->probe.totalBytes - 1) : (offset + chunk - 1);
                s.currentByte = offset;
                s.statusText = "Connecting...";
                ctx->segments.push_back(s);
                offset = s.endByte + 1;
            }
        }
        ctx->totalDownloadedBytes = 0;
    }

    if (!PrepareStorage(ctx)) {
        ctx->task->SetErrorMessage("Failed to allocate storage on target drive");
        ctx->task->SetState(DownloadState::Error);
        if (Database::Instance().IsOpen()) Database::Instance().UpdateTaskState(id, DownloadState::Error, "Storage error");
        EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Connecting, DownloadState::Error});
        return;
    }

    if (ctx->probe.totalBytes > 0) {
        ctx->task->UpdateProgress(ctx->totalDownloadedBytes.load(), ctx->probe.totalBytes, 0, 0);
    }

    if (Database::Instance().IsOpen()) {
        Database::Instance().SaveTask(ctx->task);
        std::lock_guard<std::mutex> sLock(ctx->segmentsMtx);
        Database::Instance().SaveSegments(id, ctx->segments);
    }

    ctx->task->SetState(DownloadState::Downloading);
    if (Database::Instance().IsOpen()) Database::Instance().UpdateTaskState(id, DownloadState::Downloading);
    EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Connecting, DownloadState::Downloading});

    // Launch worker threads (NEVER exceed 1 worker if server does not support Range!)
    uint32_t maxWorkersToLaunch = ctx->probe.supportsRange ? ctx->maxConnections : 1u;
    uint32_t launched = 0;
    {
        std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
        for (uint32_t i = 0; i < ctx->segments.size() && launched < maxWorkersToLaunch; ++i) {
            if (!ctx->segments[i].isCompleted) {
                ctx->segments[i].isActive = true;
                ctx->activeWorkers++;
                ctx->workers.emplace_back(&DirectDownloader::WorkerLoop, this, ctx, i);
                ++launched;
            }
        }
    }

    // Monitor progress with smooth sliding-window speed calculation
    struct SpeedSample {
        std::chrono::steady_clock::time_point t;
        uint64_t bytes;
    };
    std::deque<SpeedSample> speedWindow;
    std::vector<uint64_t> prevSegBytes;
    auto lastTick = std::chrono::steady_clock::now();
    auto lastDbSave = lastTick;
    double emaSpeed = 0.0;
    // Seed initial sample so live speed appears on the very first 120ms tick instead of waiting 500ms+
    speedWindow.push_back({lastTick, ctx->totalDownloadedBytes.load()});

    while (!ctx->stopRequested && !ctx->diskError) {
        if (ctx->activeWorkers.load() == 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(120));

        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - lastTick).count();
        if (dt < 0.08) continue;

        uint64_t curTotal = ctx->totalDownloadedBytes.load();
        speedWindow.push_back({now, curTotal});
        while (speedWindow.size() > 1 &&
               std::chrono::duration<double>(now - speedWindow.front().t).count() > 2.5) {
            speedWindow.pop_front();
        }

        double windowSpeed = 0.0;
        if (speedWindow.size() >= 2) {
            double span = std::chrono::duration<double>(now - speedWindow.front().t).count();
            if (span > 0.05 && curTotal >= speedWindow.front().bytes) {
                windowSpeed = static_cast<double>(curTotal - speedWindow.front().bytes) / span;
            }
        }
        emaSpeed = (emaSpeed <= 0.0) ? windowSpeed : (0.65 * emaSpeed + 0.35 * windowSpeed);
        uint64_t speed = static_cast<uint64_t>(emaSpeed);
        ctx->speedBytesPerSec = speed;

        std::vector<Segment> segSnapshot;
        {
            std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
            if (prevSegBytes.size() != ctx->segments.size()) {
                prevSegBytes.resize(ctx->segments.size(), 0);
                for (size_t i = 0; i < ctx->segments.size(); ++i) {
                    prevSegBytes[i] = ctx->segments[i].Downloaded();
                }
            } else {
                for (size_t i = 0; i < ctx->segments.size(); ++i) {
                    uint64_t d = ctx->segments[i].Downloaded();
                    if (ctx->segments[i].isActive && d >= prevSegBytes[i]) {
                        uint64_t inst = static_cast<uint64_t>(static_cast<double>(d - prevSegBytes[i]) / dt);
                        ctx->segments[i].speedBytesPerSec = (ctx->segments[i].speedBytesPerSec == 0)
                            ? inst
                            : static_cast<uint64_t>(0.5 * ctx->segments[i].speedBytesPerSec + 0.5 * inst);
                    } else if (!ctx->segments[i].isActive) {
                        ctx->segments[i].speedBytesPerSec = 0;
                    }
                    prevSegBytes[i] = d;
                }
            }
            segSnapshot = ctx->segments;
        }

        ctx->task->UpdateProgress(curTotal, ctx->probe.totalBytes, speed, ctx->activeWorkers.load());
        EventBus::Instance().Publish(TaskProgressUpdatedEvent{id, ctx->task->GetProgress()});

        if (Database::Instance().IsOpen() &&
            std::chrono::duration<double>(now - lastDbSave).count() >= 2.5) {
            Database::Instance().UpdateTaskProgress(id, ctx->task->GetProgress());
            Database::Instance().SaveSegments(id, segSnapshot);
            lastDbSave = now;
        }
        lastTick = now;
    }

    for (auto& w : ctx->workers) {
        if (w.joinable()) w.join();
    }
    ctx->workers.clear();

    // Persist latest segment state
    std::vector<Segment> finalSegs;
    {
        std::lock_guard<std::mutex> lock(ctx->segmentsMtx);
        finalSegs = ctx->segments;
    }
    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        cachedSegments_[id] = finalSegs;
    }
    if (Database::Instance().IsOpen()) {
        Database::Instance().SaveSegments(id, finalSegs);
    }

    if (ctx->diskError) {
        ctx->task->SetState(DownloadState::Error);
        if (Database::Instance().IsOpen()) {
            Database::Instance().UpdateTaskState(id, DownloadState::Error, ctx->task->GetErrorMessage());
        }
        EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Downloading, DownloadState::Error});
        return;
    }

    if (ctx->stopRequested) {
        if (ctx->isPaused) {
            uint64_t exactFlushed = 0;
            for (const auto& s : finalSegs) {
                exactFlushed += s.Downloaded();
            }
            ctx->totalDownloadedBytes = exactFlushed;
            ctx->task->UpdateProgress(exactFlushed, ctx->probe.totalBytes, 0, 0);
            ctx->task->SetState(DownloadState::Paused);
            if (Database::Instance().IsOpen()) {
                Database::Instance().UpdateTaskProgress(id, ctx->task->GetProgress());
                Database::Instance().UpdateTaskState(id, DownloadState::Paused);
            }
            EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Downloading, DownloadState::Paused});
        }
        return;
    }

    bool allDone = true;
    for (const auto& s : finalSegs) {
        if (!s.isCompleted) {
            allDone = false;
            break;
        }
    }

    if (!allDone) {
        std::string err = "One or more segments failed after retries";
        for (const auto& s : finalSegs) {
            if (!s.isCompleted && !s.statusText.empty()) {
                err = s.statusText;
                break;
            }
        }
        ctx->task->UpdateProgress(ctx->totalDownloadedBytes.load(), ctx->probe.totalBytes, 0, 0);
        ctx->task->SetErrorMessage(err);
        ctx->task->SetState(DownloadState::Error);
        if (Database::Instance().IsOpen()) Database::Instance().UpdateTaskState(id, DownloadState::Error, err);
        EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Downloading, DownloadState::Error});
        return;
    }

    // Zero network speed & active connections immediately before FinalizeFile() (prevents stale speed during merge)
    {
        uint64_t downloadedFinal = ctx->probe.totalBytes > 0 ? ctx->probe.totalBytes : ctx->totalDownloadedBytes.load();
        ctx->speedBytesPerSec = 0;
        ctx->task->UpdateProgress(downloadedFinal, downloadedFinal, 0, 0);
        EventBus::Instance().Publish(TaskProgressUpdatedEvent{id, ctx->task->GetProgress()});
    }

    if (!FinalizeFile(ctx)) {
        ctx->task->SetErrorMessage("Failed to finalize downloaded file on disk");
        ctx->task->SetState(DownloadState::Error);
        if (Database::Instance().IsOpen()) Database::Instance().UpdateTaskState(id, DownloadState::Error, "Finalize failed");
        EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Downloading, DownloadState::Error});
        return;
    }

    uint64_t finalSize = ctx->probe.totalBytes > 0 ? ctx->probe.totalBytes : ctx->totalDownloadedBytes.load();
    ctx->isCompleted = true;
    ctx->task->UpdateProgress(finalSize, finalSize, 0, 0);
    ctx->task->SetState(DownloadState::Completed);

    {
        std::lock_guard<std::mutex> lock(tasksMtx_);
        cachedSegments_.erase(id);
    }
    if (Database::Instance().IsOpen()) {
        Database::Instance().ClearSegments(id);
        Database::Instance().SaveTask(ctx->task);
    }

    EventBus::Instance().Publish(TaskStateChangedEvent{id, DownloadState::Downloading, DownloadState::Completed});
    DOPE_LOG_INFO("DirectDownloader", "Completed task [" + id + "] (" + ctx->task->GetStorageMode() + "): " + ctx->task->GetTargetPath());

    // Optional non-blocking SHA-256 verification for files under configured threshold
    uint64_t maxHashBytes = static_cast<uint64_t>(std::max<int64_t>(1, Config::Instance().GetInt("downloads.auto_verify_max_mb", 512))) * 1024ULL * 1024ULL;
    if (Config::Instance().GetBool("downloads.auto_verify_hash", true) && finalSize <= maxHashBytes) {
        DownloadTaskPtr taskRef = ctx->task;
        std::string targetPath = taskRef->GetTargetPath();
        std::lock_guard<std::mutex> hLock(hashThreadsMtx_);
        hashThreads_.emplace_back([taskRef, targetPath]() {
            std::string hash = Sha256::ComputeFile(targetPath);
            if (!hash.empty()) {
                taskRef->SetSha256Hash(hash);
                if (Database::Instance().IsOpen()) {
                    Database::Instance().SaveTask(taskRef);
                }
            }
        });
    }
}

} // namespace dope
