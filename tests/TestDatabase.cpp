#include "db/Database.hpp"
#include <iostream>
#include <filesystem>
#include <functional>
#include <cassert>

#define DOPE_TEST(name) \
    bool Test_##name(); \
    namespace test { extern void RegisterTest(const std::string&, std::function<bool()>); } \
    struct Register_##name { \
        Register_##name() { test::RegisterTest(#name, Test_##name); } \
    } global_register_##name; \
    bool Test_##name()

using namespace dope;

DOPE_TEST(Database_LifecycleAndSchema) {
    std::string testDb = "./test_dope_lifecycle.db";
    std::filesystem::remove(testDb);

    Database& db = Database::Instance();
    if (!db.Open(testDb)) return false;
    if (!db.InitializeSchema()) return false;

    // Test Config table key-value
    if (!db.SetConfigValue("version", "1.0.0")) return false;
    if (db.GetConfigValue("version") != "1.0.0") return false;

    db.Close();
    std::filesystem::remove(testDb);
    return true;
}

DOPE_TEST(Database_TaskCRUD_Regression) {
    std::string testDb = "./test_dope_crud.db";
    std::filesystem::remove(testDb);

    Database& db = Database::Instance();
    if (!db.Open(testDb)) return false;
    if (!db.InitializeSchema()) return false;

    // Create a task with full metadata
    auto task = std::make_shared<DownloadTask>("task-regression-01", Protocol::DirectHttp, "https://example.com/ubuntu.iso", "C:\\Downloads\\ubuntu.iso");
    task->SetFileName("ubuntu.iso");
    task->SetETag("\"etag-ubuntu-v1\"");
    task->SetLastModified("Fri, 30 Oct 2026 20:00:00 GMT");
    task->SetSha256Hash("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    task->UpdateProgress(524288000ULL, 1048576000ULL, 15000000ULL, 8);

    // 1. Verify SaveTask succeeds
    if (!db.SaveTask(task)) {
        std::cerr << "Database_TaskCRUD_Regression: SaveTask failed\n";
        return false;
    }

    // 2. Update Progress
    TaskProgress prog;
    prog.completedBytes = 786432000ULL;
    prog.totalBytes = 1048576000ULL;
    prog.downloadSpeedBytesPerSec = 20000000ULL;
    prog.activeConnections = 8;
    if (!db.UpdateTaskProgress("task-regression-01", prog)) {
        std::cerr << "Database_TaskCRUD_Regression: UpdateTaskProgress failed\n";
        return false;
    }

    // 3. Update State
    if (!db.UpdateTaskState("task-regression-01", DownloadState::Paused)) {
        std::cerr << "Database_TaskCRUD_Regression: UpdateTaskState failed\n";
        return false;
    }

    // 4. Load tasks back and verify all fields preserved
    auto tasks = db.LoadAllTasks();
    if (tasks.size() != 1) return false;
    const auto& loaded = tasks[0];
    if (loaded->GetId() != "task-regression-01") return false;
    if (loaded->GetFileName() != "ubuntu.iso") return false;
    if (loaded->GetETag() != "\"etag-ubuntu-v1\"") return false;
    if (loaded->GetLastModified() != "Fri, 30 Oct 2026 20:00:00 GMT") return false;
    if (loaded->GetSha256Hash() != "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") return false;
    if (loaded->GetState() != DownloadState::Paused) return false;
    if (loaded->GetProgress().completedBytes != 786432000ULL) return false;
    if (loaded->GetProgress().totalBytes != 1048576000ULL) return false;

    // 5. Delete task
    if (!db.DeleteTask("task-regression-01")) return false;
    auto remaining = db.LoadAllTasks();
    if (!remaining.empty()) return false;

    db.Close();
    std::filesystem::remove(testDb);
    return true;
}

DOPE_TEST(Database_SegmentsCRUD_Roundtrip) {
    std::string testDb = "./test_dope_segments.db";
    std::filesystem::remove(testDb);

    Database& db = Database::Instance();
    if (!db.Open(testDb)) return false;
    if (!db.InitializeSchema()) return false;

    TaskId taskId = "task-segments-test";
    auto task = std::make_shared<DownloadTask>(taskId, Protocol::DirectHttp, "https://example.com/test.bin", "C:\\test.bin");
    db.SaveTask(task);

    std::vector<Segment> segs;
    Segment s0{0, 0, 2499999, 2500000, true, false};
    Segment s1{1, 2500000, 4999999, 3500000, false, true};
    Segment s2{2, 5000000, 7499999, 5000000, false, false};
    Segment s3{3, 7500000, 9999999, 7500000, false, false};
    segs.push_back(s0);
    segs.push_back(s1);
    segs.push_back(s2);
    segs.push_back(s3);

    if (!db.SaveSegments(taskId, segs)) return false;

    auto loaded = db.LoadSegments(taskId);
    if (loaded.size() != 4) return false;
    if (loaded[0].index != 0 || !loaded[0].isCompleted) return false;
    if (loaded[1].index != 1 || loaded[1].currentByte != 3500000 || loaded[1].isCompleted) return false;
    if (loaded[3].endByte != 9999999) return false;

    if (!db.ClearSegments(taskId)) return false;
    auto emptySegs = db.LoadSegments(taskId);
    if (!emptySegs.empty()) return false;

    db.Close();
    std::filesystem::remove(testDb);
    return true;
}

DOPE_TEST(Database_ProcessRestartRestoration) {
    std::string testDb = "./test_dope_reboot.db";
    std::filesystem::remove(testDb);

    Database& db = Database::Instance();
    if (!db.Open(testDb)) return false;
    if (!db.InitializeSchema()) return false;

    auto t1 = std::make_shared<DownloadTask>("task-active", Protocol::DirectHttp, "https://example.com/file1.iso", "C:\\file1.iso");
    t1->ForceState(DownloadState::Downloading);
    t1->UpdateProgress(4000, 10000, 1000, 4);
    db.SaveTask(t1);

    auto t2 = std::make_shared<DownloadTask>("task-connecting", Protocol::DirectHttp, "https://example.com/file2.iso", "C:\\file2.iso");
    t2->ForceState(DownloadState::Connecting);
    db.SaveTask(t2);

    auto t3 = std::make_shared<DownloadTask>("task-completed", Protocol::DirectHttp, "https://example.com/file3.iso", "C:\\file3.iso");
    t3->ForceState(DownloadState::Completed);
    t3->UpdateProgress(5000, 5000, 0, 0);
    db.SaveTask(t3);

    // Simulate process death and reboot: close and reopen
    db.Close();

    if (!db.Open(testDb)) return false;
    auto restored = db.LoadAllTasks();
    if (restored.size() != 3) return false;

    for (const auto& t : restored) {
        if (t->GetId() == "task-active") {
            // Must have been restored as Paused so it can resume cleanly
            if (t->GetState() != DownloadState::Paused) return false;
            if (t->GetProgress().completedBytes != 4000) return false;
        } else if (t->GetId() == "task-connecting") {
            if (t->GetState() != DownloadState::Paused) return false;
        } else if (t->GetId() == "task-completed") {
            if (t->GetState() != DownloadState::Completed) return false;
        }
    }

    db.Close();
    std::filesystem::remove(testDb);
    return true;
}
