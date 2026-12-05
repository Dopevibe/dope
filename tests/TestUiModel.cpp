#include "ui/TransferTableModel.hpp"
#include <QSortFilterProxyModel>
#include <iostream>

#define DOPE_TEST(name) \
    bool Test_##name(); \
    namespace test { extern void RegisterTest(const std::string&, std::function<bool()>); } \
    struct Register_##name { \
        Register_##name() { test::RegisterTest(#name, Test_##name); } \
    } global_register_##name; \
    bool Test_##name()

using namespace dope;
using namespace dope::ui;

DOPE_TEST(TransferTableModel_PopulateAndFormat) {
    TransferTableModel model;

    auto task = std::make_shared<DownloadTask>("task-100", Protocol::DirectHttp, "https://example.com/archive.zip", "C:\\Downloads\\archive.zip");
    task->SetFileName("archive.zip");
    task->UpdateProgress(50 * 1024 * 1024, 100 * 1024 * 1024, 5 * 1024 * 1024, 16);
    task->ForceState(DownloadState::Downloading);

    model.AddTask(task);

    if (model.rowCount() != 1) return false;
    if (model.columnCount() != TransferTableModel::ColumnCount) return false;

    // Check File Name
    QModelIndex nameIdx = model.index(0, TransferTableModel::ColName);
    if (model.data(nameIdx).toString() != "archive.zip") return false;

    // Check Size formatted (100 MB)
    QModelIndex sizeIdx = model.index(0, TransferTableModel::ColSize);
    if (!model.data(sizeIdx).toString().contains("100.00 MB")) return false;

    // Check Progress percent
    QModelIndex progIdx = model.index(0, TransferTableModel::ColProgress);
    if (model.data(progIdx).toString() != "50.0%") return false;

    // Check Speed formatted (5 MB/s)
    QModelIndex speedIdx = model.index(0, TransferTableModel::ColDownSpeed);
    if (!model.data(speedIdx).toString().contains("5.00 MB/s")) return false;

    return true;
}

DOPE_TEST(TransferTableModel_FilteringAndSearch) {
    TransferTableModel model;

    auto t1 = std::make_shared<DownloadTask>("t1", Protocol::DirectHttp, "https://example.com/ubuntu.iso", "C:\\Downloads\\ubuntu.iso");
    t1->SetFileName("ubuntu.iso");
    t1->ForceState(DownloadState::Downloading);

    auto t2 = std::make_shared<DownloadTask>("t2", Protocol::BitTorrent, "magnet:?xt=urn:btih:arch", "C:\\Downloads\\arch.iso");
    t2->SetFileName("archlinux.iso");
    t2->ForceState(DownloadState::Completed);

    model.AddTask(t1);
    model.AddTask(t2);

    QSortFilterProxyModel proxy;
    proxy.setSourceModel(&model);
    proxy.setFilterKeyColumn(TransferTableModel::ColName);
    proxy.setFilterCaseSensitivity(Qt::CaseInsensitive);

    // Initial: both rows visible
    if (proxy.rowCount() != 2) return false;

    // Search "ubuntu": should filter to 1 row
    proxy.setFilterFixedString("ubuntu");
    if (proxy.rowCount() != 1) return false;

    // Filter by category: BitTorrent
    proxy.setFilterFixedString("");
    proxy.setFilterKeyColumn(TransferTableModel::ColCategory);
    proxy.setFilterFixedString("Torrent");
    if (proxy.rowCount() != 1) return false;

    return true;
}

DOPE_TEST(TransferTableModel_ProgressAndSizePropagation) {
    TransferTableModel model;
    auto task = std::make_shared<DownloadTask>("t-prog", Protocol::MediaStream, "https://example.com/stream.m3u8", "C:\\Downloads\\movie.mp4");
    task->SetFileName("movie.mp4");
    task->ForceState(DownloadState::Downloading);
    model.AddTask(task);

    // Clamping before completion
    task->UpdateProgress(1000, 1000, 100, 4);
    if (task->GetProgress().progressPercent >= 100.0) return false;
    if (task->GetProgress().etaSeconds != -1) return false;

    // UpdateTaskProgress propagates both size and progress cleanly
    TaskProgress prog;
    prog.completedBytes = 50 * 1024 * 1024;
    prog.totalBytes = 200 * 1024 * 1024;
    prog.downloadSpeedBytesPerSec = 4 * 1024 * 1024;
    prog.progressPercent = 25.0;
    prog.etaSeconds = 37;
    prog.activeConnections = 4;

    model.UpdateTaskProgress("t-prog", prog);
    QString sizeText = model.data(model.index(0, TransferTableModel::ColSize)).toString();
    QString progText = model.data(model.index(0, TransferTableModel::ColProgress)).toString();
    if (!sizeText.contains("200.00 MB")) return false;
    if (progText != "25.0%") return false;

    return true;
}
