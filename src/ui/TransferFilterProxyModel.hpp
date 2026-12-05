#pragma once

#include <QSortFilterProxyModel>
#include "TransferTableModel.hpp"

namespace dope::ui {

class TransferFilterProxyModel : public QSortFilterProxyModel {
public:
    explicit TransferFilterProxyModel(QObject* parent = nullptr)
        : QSortFilterProxyModel(parent) {}

    void SetCategoryFilter(const QString& category) {
        categoryFilter_ = category;
        invalidateFilter();
    }

    void SetSearchText(const QString& text) {
        searchText_ = text;
        invalidateFilter();
    }

    const QString& GetCategoryFilter() const { return categoryFilter_; }

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override {
        Q_UNUSED(sourceParent);
        auto* tm = qobject_cast<TransferTableModel*>(sourceModel());
        if (!tm) return true;

        auto task = tm->GetTaskAt(sourceRow);
        if (!task) return false;

        // Search text matching
        if (!searchText_.isEmpty()) {
            QString name = QString::fromStdString(task->GetFileName());
            if (!name.contains(searchText_, Qt::CaseInsensitive)) {
                return false;
            }
        }

        // Category filter matching
        if (categoryFilter_ == "All Downloads" || categoryFilter_.isEmpty()) {
            return true;
        }

        auto state = task->GetState();
        auto proto = task->GetProtocol();

        if (categoryFilter_ == "Downloading") {
            return state == DownloadState::Downloading || state == DownloadState::Connecting;
        }
        if (categoryFilter_ == "Queued") {
            return state == DownloadState::Queued || state == DownloadState::FetchingMetadata;
        }
        if (categoryFilter_ == "Completed") {
            return state == DownloadState::Completed;
        }
        if (categoryFilter_ == "Paused") {
            return state == DownloadState::Paused;
        }
        if (categoryFilter_ == "Failed") {
            return state == DownloadState::Error;
        }
        if (categoryFilter_ == "Active Torrents") {
            return proto == Protocol::BitTorrent && (state == DownloadState::Downloading || state == DownloadState::FetchingMetadata);
        }
        if (categoryFilter_ == "Seeding") {
            return proto == Protocol::BitTorrent && state == DownloadState::Seeding;
        }
        if (categoryFilter_ == "Paused Torrents") {
            return proto == Protocol::BitTorrent && state == DownloadState::Paused;
        }

        QString fn = QString::fromStdString(task->GetFileName()).toLower();
        if (categoryFilter_ == "Video") {
            return fn.endsWith(".mp4") || fn.endsWith(".mkv") || fn.endsWith(".webm") || fn.endsWith(".avi") || fn.endsWith(".mov") || proto == Protocol::MediaStream;
        }
        if (categoryFilter_ == "Games & Archives") {
            return fn.endsWith(".pkg") || fn.endsWith(".zip") || fn.endsWith(".7z") || fn.endsWith(".rar") || fn.endsWith(".iso") || fn.endsWith(".tar.gz");
        }
        if (categoryFilter_ == "Programs") {
            return fn.endsWith(".exe") || fn.endsWith(".msi") || fn.endsWith(".apk") || fn.endsWith(".apks");
        }
        if (categoryFilter_ == "Audio") {
            return fn.endsWith(".mp3") || fn.endsWith(".m4a") || fn.endsWith(".flac") || fn.endsWith(".ogg") || fn.endsWith(".wav");
        }
        if (categoryFilter_ == "Documents") {
            return fn.endsWith(".pdf") || fn.endsWith(".docx") || fn.endsWith(".xlsx") || fn.endsWith(".txt") || fn.endsWith(".csv");
        }

        return true;
    }

private:
    QString categoryFilter_{"All Downloads"};
    QString searchText_;
};

} // namespace dope::ui
