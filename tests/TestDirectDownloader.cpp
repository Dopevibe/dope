#include "direct/DirectDownloader.hpp"
#include "core/DownloadManager.hpp"
#include "common/Sha256.hpp"
#include "common/EventBus.hpp"
#include "db/Database.hpp"
#include <fstream>

#include <iostream>
#include <cassert>
#include <filesystem>
#include <chrono>
#include <thread>
#include <functional>

#define DOPE_TEST(name) \
    bool Test_##name(); \
    namespace test { extern void RegisterTest(const std::string&, std::function<bool()>); } \
    struct Register_##name { \
        Register_##name() { test::RegisterTest(#name, Test_##name); } \
    } global_register_##name; \
    bool Test_##name()

DOPE_TEST(Sha256_KnownVectors) {
    std::string emptyHash = dope::Sha256::Compute("");
    if (emptyHash != "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") return false;

    std::string abcHash = dope::Sha256::Compute("abc");
    if (abcHash != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") return false;

    return true;
}

DOPE_TEST(DirectDownloader_ProbeServerCapabilities) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/multi_segment");
    if (probe.httpCode != 200 && probe.httpCode != 206) return false;
    if (!probe.supportsRange) return false;
    if (probe.totalBytes != 10 * 1024 * 1024) return false;
    if (probe.etag != "\"dope-etag-v1\"") return false;
    return true;
}

DOPE_TEST(DirectDownloader_RedirectHandling) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/redirect");
    if (probe.httpCode != 200 && probe.httpCode != 206) return false;
    if (probe.totalBytes != 10 * 1024 * 1024) return false;
    if (probe.finalUrl.find("multi_segment") == std::string::npos) return false;
    return true;
}

DOPE_TEST(DirectDownloader_Http401Unauthorized) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/auth_401");
    if (probe.httpCode != 401) return false;
    if (probe.errorMsg.find("401") == std::string::npos) return false;
    return true;
}

DOPE_TEST(DirectDownloader_Http403Forbidden) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/forbidden_403");
    if (probe.httpCode != 403) return false;
    if (probe.errorMsg.find("403") == std::string::npos) return false;
    return true;
}

DOPE_TEST(DirectDownloader_Http404NotFound) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/not_found_404");
    if (probe.httpCode != 404) return false;
    if (probe.errorMsg.find("404") == std::string::npos) return false;
    return true;
}

DOPE_TEST(DirectDownloader_Http416RangeNotSatisfiable) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/range_416");
    if (probe.httpCode != 416) return false;
    return true;
}

DOPE_TEST(DirectDownloader_Http429RateLimitRetry) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/rate_limit");
    // Engine automatically retries on 429 with backoff and succeeds with 206
    if (probe.httpCode != 200 && probe.httpCode != 206) return false;
    if (probe.totalBytes != 10 * 1024 * 1024) return false;
    return true;
}

DOPE_TEST(DirectDownloader_Http503Recovery) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/server_error_503");
    // Engine automatically retries on 503 with backoff and succeeds with 206
    if (probe.httpCode != 200 && probe.httpCode != 206) return false;
    if (probe.totalBytes != 10 * 1024 * 1024) return false;
    return true;
}

DOPE_TEST(DirectDownloader_Http500PermanentFailure) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/server_error_500");
    if (probe.httpCode != 500) return false;
    return true;
}

DOPE_TEST(DirectDownloader_InvalidContentRange) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/invalid_content_range");
    // Should gracefully reject invalid range math (start > end) and report supportsRange = false
    if (probe.supportsRange) return false;
    return true;
}

DOPE_TEST(DirectDownloader_SingleStreamFallback) {
    std::string targetFile = "./test_downloads/single_stream.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_single", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/single_stream", targetFile
    );

    dope::DirectDownloader downloader;
    downloader.SetMaxConnections(1);
    if (!downloader.Start(task)) return false;

    int timeout = 50;
    while (task->GetState() != dope::DownloadState::Completed && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (!std::filesystem::exists(targetFile)) return false;
    if (std::filesystem::file_size(targetFile) != 1024 * 1024) return false;

    std::string computedHash = dope::Sha256::ComputeFile(targetFile);
    return computedHash == "1d7368ef6f59e0c704a978b815288f1e464037959645bbfd79348d330269480d";
}

DOPE_TEST(DirectDownloader_MultiSegment10MB) {
    std::string targetFile = "./test_downloads/multi_10mb.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_multi_10mb", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/multi_segment", targetFile
    );

    dope::DirectDownloader downloader;
    downloader.SetMaxConnections(8);
    if (!downloader.Start(task)) return false;

    int timeout = 100;
    while (task->GetState() != dope::DownloadState::Completed && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (!std::filesystem::exists(targetFile)) return false;
    if (std::filesystem::file_size(targetFile) != 10 * 1024 * 1024) return false;

    std::string computedHash = dope::Sha256::ComputeFile(targetFile);
    return computedHash == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DirectDownloader_PauseAndResumeRecovery) {
    std::string targetFile = "./test_downloads/resume_test.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_resume", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/throttled_resume", targetFile
    );

    dope::DirectDownloader downloader;
    downloader.SetMaxConnections(4);
    downloader.Start(task);

    // Let it download partially (~150ms)
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    downloader.Pause(task->GetId());

    std::this_thread::sleep_for(std::chrono::milliseconds(250));

    // Verify partial file exists
    if (!std::filesystem::exists(targetFile + ".dope.part")) return false;

    // Resume download
    downloader.Resume(task->GetId());

    int timeout = 120;
    while (task->GetState() != dope::DownloadState::Completed && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (!std::filesystem::exists(targetFile)) return false;
    if (std::filesystem::file_size(targetFile) != 10 * 1024 * 1024) return false;

    std::string computedHash = dope::Sha256::ComputeFile(targetFile);
    return computedHash == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DirectDownloader_ETagChangeInvalidation) {
    std::string targetFile = "./test_downloads/etag_test.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_etag", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/changed_etag", targetFile
    );
    task->SetETag("\"old-stale-etag\"");

    dope::DirectDownloader downloader;
    downloader.Start(task);

    int timeout = 60;
    while (task->GetState() != dope::DownloadState::Completed && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (task->GetETag() != "\"etag-version-2\"") return false;
    if (!std::filesystem::exists(targetFile)) return false;
    if (std::filesystem::file_size(targetFile) != 1024 * 1024) return false;

    return true;
}

DOPE_TEST(DirectDownloader_ExFatSegmentedStreamingMerge) {
    std::string targetFile = "./test_downloads/exfat_segmented.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");
    std::filesystem::remove_all("./test_downloads/.dope_parts/test_exfat_seg");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_exfat_seg", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/multi_segment", targetFile
    );

    dope::DirectDownloader downloader;
    downloader.SetStorageStrategyForTesting(dope::StorageStrategy::ForceSegmentedExFat);
    downloader.SetMaxConnections(8);
    if (!downloader.Start(task)) return false;

    int timeout = 120;
    while (task->GetState() != dope::DownloadState::Completed && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (task->GetStorageMode() != "exFAT Segmented") return false;
    if (!std::filesystem::exists(targetFile)) return false;
    if (std::filesystem::file_size(targetFile) != 10 * 1024 * 1024) return false;
    if (std::filesystem::exists("./test_downloads/.dope_parts/test_exfat_seg")) return false;

    return dope::Sha256::ComputeFile(targetFile) == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DirectDownloader_ActiveSegmentSplitting) {
    std::string targetFile = "./test_downloads/active_split.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_active_split", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/slow_first_segment", targetFile
    );

    dope::DirectDownloader downloader;
    downloader.SetMaxConnections(4);
    if (!downloader.Start(task)) return false;

    int timeout = 300;
    while (task->GetState() != dope::DownloadState::Completed &&
           task->GetState() != dope::DownloadState::Error && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (std::filesystem::file_size(targetFile) != 10 * 1024 * 1024) return false;
    return dope::Sha256::ComputeFile(targetFile) == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DirectDownloader_TransientSegmentAutoRetry) {
    std::string targetFile = "./test_downloads/flaky_retry.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_flaky_retry", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/flaky_segment", targetFile
    );

    dope::DirectDownloader downloader;
    downloader.SetMaxConnections(4);
    if (!downloader.Start(task)) return false;

    int timeout = 300;
    while (task->GetState() != dope::DownloadState::Completed &&
           task->GetState() != dope::DownloadState::Error && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    return dope::Sha256::ComputeFile(targetFile) == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DirectDownloader_SpeedLimiterThrottle) {
    std::string targetFile = "./test_downloads/speed_limit.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_speed_limit", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/multi_segment", targetFile
    );
    // 5 MB/s limit on 10 MB file -> should take at least ~1.4 seconds
    task->SetSpeedLimit(5ULL * 1024 * 1024);

    dope::DirectDownloader downloader;
    downloader.SetMaxConnections(4);
    auto t0 = std::chrono::steady_clock::now();
    if (!downloader.Start(task)) return false;

    int timeout = 100;
    while (task->GetState() != dope::DownloadState::Completed && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (elapsedMs < 1100) return false;
    return dope::Sha256::ComputeFile(targetFile) == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DirectDownloader_RefreshExpiredUrl) {
    std::string targetFile = "./test_downloads/refresh_url.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_refresh_url", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/throttled_resume", targetFile
    );

    dope::DirectDownloader downloader;
    downloader.SetMaxConnections(4);
    if (!downloader.Start(task)) return false;

    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    if (!downloader.RefreshUrl(task->GetId(), "http://127.0.0.1:18080/refreshed_token")) return false;

    int timeout = 120;
    while (task->GetState() != dope::DownloadState::Completed && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (task->GetSourceUrl() != "http://127.0.0.1:18080/refreshed_token") return false;
    return dope::Sha256::ComputeFile(targetFile) == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DownloadManager_DeleteWithAndWithoutDiskFiles) {
    std::filesystem::create_directories("./test_downloads");
    std::string keepFile = "./test_downloads/del_keep.bin";
    std::string eraseFile = "./test_downloads/del_erase.bin";
    { std::ofstream f(keepFile, std::ios::binary); f << "keep"; }
    { std::ofstream f(eraseFile, std::ios::binary); f << "erase"; }
    { std::ofstream f(eraseFile + ".dope.part", std::ios::binary); f << "part"; }

    auto& dm = dope::DownloadManager::Instance();
    dm.Initialize("./test_downloads/del_test.db");

    auto t1 = dm.CreateTask(dope::Protocol::DirectHttp, "http://127.0.0.1:18080/single_stream", keepFile);
    auto t2 = dm.CreateTask(dope::Protocol::DirectHttp, "http://127.0.0.1:18080/single_stream", eraseFile);
    if (!t1 || !t2) return false;

    if (!dm.DeleteTask(t1->GetId(), false)) return false;
    if (!std::filesystem::exists(keepFile)) return false;

    if (!dm.DeleteTask(t2->GetId(), true)) return false;
    if (std::filesystem::exists(eraseFile)) return false;
    if (std::filesystem::exists(eraseFile + ".dope.part")) return false;

    std::filesystem::remove(keepFile);
    return true;
}

DOPE_TEST(DirectDownloader_DriveRootParentDir) {
    if (!dope::DirectDownloader::EnsureParentDirectories("C:/test_root_file.pkg")) return false;
    if (!dope::DirectDownloader::EnsureParentDirectories("C:\\test_root_file.pkg")) return false;
    if (!dope::DirectDownloader::EnsureParentDirectories("./test_downloads/nested_root_check/file.pkg")) return false;
    return std::filesystem::exists("./test_downloads/nested_root_check");
}

DOPE_TEST(DirectDownloader_ExFatPauseResumeSplitIntegrity) {
    std::string targetFile = "./test_downloads/exfat_pause_split.bin";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");
    std::filesystem::remove_all("./test_downloads/.dope_parts/test_exfat_pause_split");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_exfat_pause_split", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/slow_first_segment", targetFile
    );

    dope::DirectDownloader downloader;
    downloader.SetStorageStrategyForTesting(dope::StorageStrategy::ForceSegmentedExFat);
    downloader.SetMaxConnections(4);
    if (!downloader.Start(task)) return false;

    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    downloader.Pause(task->GetId());

    int pauseWait = 50;
    while (task->GetState() != dope::DownloadState::Paused &&
           task->GetState() != dope::DownloadState::Completed && pauseWait-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    if (task->GetState() == dope::DownloadState::Paused) {
        if (!downloader.Resume(task->GetId())) return false;
    }

    int timeout = 300;
    while (task->GetState() != dope::DownloadState::Completed &&
           task->GetState() != dope::DownloadState::Error && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (std::filesystem::file_size(targetFile) != 10 * 1024 * 1024) return false;
    if (std::filesystem::exists("./test_downloads/.dope_parts/test_exfat_pause_split")) return false;
    return dope::Sha256::ComputeFile(targetFile) == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DirectDownloader_ExFatCrashTruncationRecovery) {
    std::string targetFile = "./test_downloads/exfat_crash_recover.bin";
    std::string segDir = "./test_downloads/.dope_parts/test_exfat_crash";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");
    std::filesystem::remove_all(segDir);

    auto task = std::make_shared<dope::DownloadTask>(
        "test_exfat_crash", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/throttled_resume", targetFile
    );

    dope::DirectDownloader downloader;
    downloader.SetStorageStrategyForTesting(dope::StorageStrategy::ForceSegmentedExFat);
    downloader.SetMaxConnections(4);
    if (!downloader.Start(task)) return false;

    std::this_thread::sleep_for(std::chrono::milliseconds(220));
    downloader.Pause(task->GetId());

    int pauseWait = 60;
    while (task->GetState() != dope::DownloadState::Paused &&
           task->GetState() != dope::DownloadState::Completed && pauseWait-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    if (task->GetState() == dope::DownloadState::Paused) {
        // Simulate sudden USB SSD unplug / power drop truncating seg_0.part behind DB state
        std::string seg0Path = segDir + "/seg_0.part";
        if (std::filesystem::exists(seg0Path)) {
            uint64_t sz = std::filesystem::file_size(seg0Path);
            if (sz > 4096) {
                std::filesystem::resize_file(seg0Path, sz / 2);
            }
        }
        if (!downloader.Resume(task->GetId())) return false;
    }

    int timeout = 200;
    while (task->GetState() != dope::DownloadState::Completed &&
           task->GetState() != dope::DownloadState::Error && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (task->GetState() != dope::DownloadState::Completed) return false;
    if (std::filesystem::file_size(targetFile) != 10 * 1024 * 1024) return false;
    return dope::Sha256::ComputeFile(targetFile) == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DirectDownloader_RejectUnresolved302Probe) {
    auto probe = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/broken_302");
    if (probe.httpCode != 302) return false;
    if (probe.errorMsg.empty()) return false; // Must NEVER treat unresolved 302 as Probe OK!

    std::string targetFile = "./test_downloads/broken_302_guard.pkg";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_broken_302", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/broken_302", targetFile
    );
    dope::DirectDownloader downloader;
    if (!downloader.Start(task)) return false;

    int timeout = 120;
    while (task->GetState() != dope::DownloadState::Error &&
           task->GetState() != dope::DownloadState::Completed && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (task->GetState() != dope::DownloadState::Error) return false;
    if (std::filesystem::exists(targetFile)) return false;
    return true;
}

DOPE_TEST(DirectDownloader_RejectHtmlErrorPageForBinary) {
    std::string targetFile = "./test_downloads/expired_link.pkg";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    auto task = std::make_shared<dope::DownloadTask>(
        "test_html_guard", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/expired_html", targetFile
    );
    dope::DirectDownloader downloader;
    if (!downloader.Start(task)) return false;

    int timeout = 100;
    while (task->GetState() != dope::DownloadState::Error &&
           task->GetState() != dope::DownloadState::Completed && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (task->GetState() != dope::DownloadState::Error) return false;
    if (std::filesystem::exists(targetFile)) return false;
    return true;
}

DOPE_TEST(DirectDownloader_ResumeBlocksRangeDowngradeAndPreservesFile) {
    std::string targetFile = "./test_downloads/resume_downgrade_guard.pkg";
    std::string partFile = targetFile + ".dope.part";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(partFile);

    auto task = std::make_shared<dope::DownloadTask>(
        "test_resume_guard", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/throttled_resume", targetFile
    );
    dope::DirectDownloader downloader;
    downloader.SetStorageStrategyForTesting(dope::StorageStrategy::ForceSparseNtfs);
    downloader.SetMaxConnections(4);
    if (!downloader.Start(task)) return false;

    std::this_thread::sleep_for(std::chrono::milliseconds(220));
    downloader.Pause(task->GetId());

    int pauseWait = 60;
    while (task->GetState() != dope::DownloadState::Paused &&
           task->GetState() != dope::DownloadState::Completed && pauseWait-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (task->GetState() != dope::DownloadState::Paused) return false;

    uint64_t savedTotalBefore = task->GetProgress().totalBytes;
    uint64_t savedDoneBefore = task->GetProgress().completedBytes;
    if (savedTotalBefore != 10ULL * 1024 * 1024 || savedDoneBefore == 0) return false;

    // Now simulate server losing Range support / returning non-range single stream on resume!
    // Must refuse to overwrite partial file, preserve exact totalBytes (NEVER 0 / chunked), and keep task in Error.
    task->SetSourceUrl("http://127.0.0.1:18080/single_stream");
    if (!downloader.Start(task)) return false;

    int errWait = 100;
    while (task->GetState() != dope::DownloadState::Error &&
           task->GetState() != dope::DownloadState::Completed && errWait-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (task->GetState() != dope::DownloadState::Error) return false;
    if (task->GetProgress().totalBytes != savedTotalBefore) return false;
    if (task->GetProgress().completedBytes != savedDoneBefore) return false;

    // Now restore valid Range URL and confirm clean bit-exact completion!
    task->SetSourceUrl("http://127.0.0.1:18080/multi_segment");
    if (!downloader.Start(task)) return false;

    int doneWait = 200;
    while (task->GetState() != dope::DownloadState::Completed &&
           task->GetState() != dope::DownloadState::Error && doneWait-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (task->GetState() != dope::DownloadState::Completed) return false;
    return dope::Sha256::ComputeFile(targetFile) == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}

DOPE_TEST(DirectDownloader_ProbeAbortsImmediatelyOnHttp200FullBody) {
    auto t0 = std::chrono::steady_clock::now();
    auto res = dope::DirectDownloader::ProbeUrl("http://127.0.0.1:18080/single_stream");
    auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    std::cout << "[QA Timing] ProbeUrl on HTTP 200 full-body endpoint completed in " << elapsedMs << " ms\n";
    return res.httpCode == 200 && res.errorMsg.empty() && res.totalBytes > 0 && elapsedMs < 800;
}

DOPE_TEST(DirectDownloader_CachedProbeSkipsNetworkReprobe) {
    std::string targetFile = "./test_downloads/cached_probe_instant.pkg";
    std::filesystem::remove(targetFile);
    std::filesystem::remove(targetFile + ".dope.part");

    // Source URL points to /expired_html (which WOULD fail if ProbeUrl ran!).
    // CachedHttpProbe provides pre-resolved finalUrl = /multi_segment -> proves 0ms instant start skips re-probe!
    auto task = std::make_shared<dope::DownloadTask>(
        "test_cached_probe", dope::Protocol::DirectHttp,
        "http://127.0.0.1:18080/expired_html", targetFile
    );
    dope::DownloadTask::CachedHttpProbe cp;
    cp.valid = true;
    cp.httpCode = 206;
    cp.totalBytes = 10ULL * 1024 * 1024;
    cp.supportsRange = true;
    cp.contentType = "application/octet-stream";
    cp.finalUrl = "http://127.0.0.1:18080/multi_segment";
    task->SetCachedProbe(cp);

    dope::DirectDownloader downloader;
    downloader.SetStorageStrategyForTesting(dope::StorageStrategy::ForceSparseNtfs);
    downloader.SetMaxConnections(4);
    if (!downloader.Start(task)) return false;

    int timeout = 200;
    while (task->GetState() != dope::DownloadState::Completed &&
           task->GetState() != dope::DownloadState::Error && timeout-- > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (task->GetState() != dope::DownloadState::Completed) return false;
    return dope::Sha256::ComputeFile(targetFile) == "aecf3c2ab8aca74852bca07b54136cecb3fdafdc35540068ed952c0b89538e0d";
}
