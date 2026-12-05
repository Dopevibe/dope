#include "torrent/TorrentEngine.hpp"
#include "db/Database.hpp"
#include "common/Sha256.hpp"
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/bencode.hpp>
#include <libtorrent/torrent_info.hpp>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <thread>
#include <vector>
#include <functional>

#define DOPE_TEST(name) \
    bool Test_##name(); \
    namespace test { extern void RegisterTest(const std::string&, std::function<bool()>); } \
    struct Register_##name { \
        Register_##name() { test::RegisterTest(#name, Test_##name); } \
    } global_register_##name; \
    bool Test_##name()

namespace fs = std::filesystem;

DOPE_TEST(TorrentEngine_Lifecycle) {
    dope::TorrentEngine engine;
    if (!engine.Initialize(16881, false, false)) return false;
    if (!engine.GetSession()) return false;
    engine.Shutdown();
    return true;
}

DOPE_TEST(TorrentEngine_CorruptedFile) {
    std::string testDir = "test_torrent_tmp";
    fs::create_directories(testDir);
    std::string badFile = testDir + "/corrupt.torrent";

    std::ofstream out(badFile, std::ios::binary);
    out << "Not a bencoded torrent file!";
    out.close();

    dope::TorrentEngine engine;
    engine.Initialize(16882, false, false);
    bool added = engine.AddTorrentFile("task_bad", badFile, testDir, false);
    if (added) return false;
    if (engine.HasTask("task_bad")) return false;
    engine.Shutdown();

    fs::remove_all(testDir);
    return true;
}

DOPE_TEST(TorrentEngine_MagnetParsingAndSequentialToggle) {
    std::string testDir = "test_torrent_mag";
    fs::create_directories(testDir);

    dope::TorrentEngine engine;
    engine.Initialize(16883, false, false);
    std::string magnet = "magnet:?xt=urn:btih:da39a3ee5e6b4b0d3255bfef95601890afd80709&dn=testfile.dat";

    bool added = engine.AddMagnetUri("task_mag_1", magnet, testDir, true);
    if (!added) return false;
    if (!engine.HasTask("task_mag_1")) return false;

    auto stats = engine.GetStats("task_mag_1");
    if (stats.infoHash != "da39a3ee5e6b4b0d3255bfef95601890afd80709") return false;
    if (!stats.isSequential) return false;

    // Toggle sequential mode
    engine.SetSequentialDownload("task_mag_1", false);
    stats = engine.GetStats("task_mag_1");
    if (stats.isSequential) return false;

    engine.Shutdown();
    fs::remove_all(testDir);
    return true;
}

DOPE_TEST(TorrentEngine_ResumeDataPersistence) {
    std::string dbPath = "test_resume.db";
    if (fs::exists(dbPath)) fs::remove(dbPath);

    if (!dope::Database::Instance().Open(dbPath)) return false;
    if (!dope::Database::Instance().InitializeSchema()) return false;

    // Create a dummy task first so FK constraint succeeds
    auto task = std::make_shared<dope::DownloadTask>("torrent_task_1", dope::Protocol::BitTorrent, "magnet:?xt=urn:btih:1111", "C:/tmp");
    if (!dope::Database::Instance().SaveTask(task)) return false;

    std::vector<uint8_t> dummyResume{0xde, 0xad, 0xbe, 0xef, 0x01, 0x02, 0x03, 0x04};
    bool saved = dope::Database::Instance().SaveTorrentResumeData("torrent_task_1", "hash123", "magnet:?xt=urn:btih:1111", dummyResume);
    if (!saved) return false;

    std::string outHash, outMag;
    std::vector<uint8_t> loadedResume;
    bool loaded = dope::Database::Instance().LoadTorrentResumeData("torrent_task_1", outHash, outMag, loadedResume);
    if (!loaded) return false;
    if (outHash != "hash123") return false;
    if (outMag != "magnet:?xt=urn:btih:1111") return false;
    if (loadedResume != dummyResume) return false;

    bool deleted = dope::Database::Instance().DeleteTorrentResumeData("torrent_task_1");
    if (!deleted) return false;
    bool reloaded = dope::Database::Instance().LoadTorrentResumeData("torrent_task_1", outHash, outMag, loadedResume);
    if (reloaded) return false;

    dope::Database::Instance().Close();
    fs::remove(dbPath);
    return true;
}

DOPE_TEST(TorrentEngine_LocalSwarmTransferAndSha256) {
    std::string testRoot = "test_swarm_env";
    std::string seederDir = testRoot + "/seeder";
    std::string downloaderDir = testRoot + "/downloader";
    if (fs::exists(testRoot)) fs::remove_all(testRoot);
    fs::create_directories(seederDir);
    fs::create_directories(downloaderDir);

    // 1. Generate payload file: 64 KiB
    std::string fileName = "swarm_payload.bin";
    std::string sourceFilePath = seederDir + "/" + fileName;
    {
        std::ofstream out(sourceFilePath, std::ios::binary);
        std::vector<char> chunk(1024, 0);
        for (int i = 0; i < 64; ++i) {
            std::fill(chunk.begin(), chunk.end(), static_cast<char>((i * 7 + 13) % 256));
            out.write(chunk.data(), chunk.size());
        }
    }

    std::string originalSha256 = dope::Sha256::ComputeFile(sourceFilePath);
    if (originalSha256.empty()) return false;

    // 2. Generate .torrent file using libtorrent
    lt::file_storage fsStorage;
    lt::add_files(fsStorage, sourceFilePath);
    lt::create_torrent ct(fsStorage, 16384); // 16 KiB pieces -> 4 pieces
    lt::set_piece_hashes(ct, seederDir);
    std::vector<char> torrentBuf = ct.generate_buf();

    std::string torrentPath = testRoot + "/swarm.torrent";
    {
        std::ofstream out(torrentPath, std::ios::binary);
        out.write(torrentBuf.data(), torrentBuf.size());
    }

    // 3. Start Seeder Engine on port 17881
    dope::TorrentEngine seeder;
    if (!seeder.Initialize(17881, false, false)) return false;
    if (!seeder.AddTorrentFile("seed_task", torrentPath, seederDir, false)) return false;

    // Wait for seeder to check and seed
    int waitSeeder = 0;
    while (waitSeeder < 50) {
        auto st = seeder.GetStats("seed_task");
        if (st.isFinished || st.stateString == "Seeding" || st.completedPieces == 4) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        waitSeeder++;
    }

    // 4. Start Downloader Engine on port 17882
    dope::TorrentEngine downloader;
    if (!downloader.Initialize(17882, false, false)) return false;
    if (!downloader.AddTorrentFile("dl_task", torrentPath, downloaderDir, true)) return false; // sequential mode

    // Connect downloader directly to seeder local endpoint
    lt::error_code ec;
    auto session = downloader.GetSession();
    if (!session) return false;
    auto handles = session->get_torrents();
    if (handles.empty()) return false;
    handles[0].connect_peer(lt::tcp::endpoint(lt::make_address("127.0.0.1", ec), 17881));

    // 5. Wait for download completion (also flush storage handles on Shutdown before SHA-256 read)
    int waitDl = 0;
    bool completed = false;
    while (waitDl < 120) {
        auto st = downloader.GetStats("dl_task");
        if (st.isFinished || st.completedBytes >= 64 * 1024 || st.completedPieces == 4) {
            completed = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        waitDl++;
    }

    if (!completed) return false;

    seeder.Shutdown();
    downloader.Shutdown();

    // 6. Verify SHA-256 of downloaded file matches bit-for-bit after session flushes disk buffers
    std::string downloadedFilePath = downloaderDir + "/" + fileName;
    if (!fs::exists(downloadedFilePath)) return false;
    std::string downloadedSha256 = dope::Sha256::ComputeFile(downloadedFilePath);
    if (downloadedSha256 != originalSha256) return false;

    fs::remove_all(testRoot);

    return true;
}

DOPE_TEST(TorrentEngine_DuplicateInfoHashGuardAndMetadataPreview) {
    std::string testDir = "test_torrent_dup_preview";
    if (fs::exists(testDir)) fs::remove_all(testDir);
    fs::create_directories(testDir);

    dope::TorrentEngine engine;
    if (!engine.Initialize(16885, false, false)) return false;

    std::string magnetUpper = "magnet:?xt=urn:btih:DA39A3EE5E6B4B0D3255BFEF95601890AFD80709&dn=dup_test.bin";
    std::string magnetLower = "magnet:?xt=urn:btih:da39a3ee5e6b4b0d3255bfef95601890afd80709&dn=dup_test.bin&tr=udp%3A%2F%2Ftracker.opentrackr.org%3A1337";

    // 1. Live metadata preview handle starts and cancels cleanly without polluting task list
    std::string previewHash = engine.StartMetadataPreview(magnetUpper);
    if (previewHash != "da39a3ee5e6b4b0d3255bfef95601890afd80709") return false;
    auto poll = engine.PollMetadataPreview(previewHash);
    if (!poll.valid || poll.infoHash != previewHash) return false;
    if (engine.HasTask("dup_task_1")) return false;
    engine.CancelMetadataPreview(previewHash);

    // 2. First magnet add succeeds; second add of identical infoHash (case-insensitive) is rejected cleanly
    if (!engine.AddMagnetUri("dup_task_1", magnetUpper, testDir, false)) return false;
    if (engine.FindTaskByInfoHash("DA39A3EE5E6B4B0D3255BFEF95601890AFD80709") != "dup_task_1") return false;
    bool dupAdded = engine.AddMagnetUri("dup_task_2", magnetLower, testDir, false);
    if (dupAdded) return false;
    if (engine.HasTask("dup_task_2")) return false;

    // 3. Merging trackers into existing task succeeds
    if (!engine.MergeTrackersFromSource("dup_task_1", magnetLower)) return false;

    engine.Shutdown();
    fs::remove_all(testDir);
    return true;
}
