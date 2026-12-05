#include "TransferTableModel.hpp"
#include "ui/IconProvider.hpp"
#include <QString>
#include <QColor>
#include <sstream>
#include <iomanip>

namespace dope::ui {

TransferTableModel::TransferTableModel(QObject* parent)
    : QAbstractTableModel(parent) {}

int TransferTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return static_cast<int>(tasks_.size());
}

int TransferTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return ColumnCount;
}

QString TransferTableModel::FormatBytes(uint64_t bytes) {
    constexpr double KB = 1024.0;
    constexpr double MB = KB * 1024.0;
    constexpr double GB = MB * 1024.0;

    std::stringstream ss;
    ss << std::fixed << std::setprecision(2);
    if (bytes >= GB) {
        ss << (bytes / GB) << " GB";
    } else if (bytes >= MB) {
        ss << (bytes / MB) << " MB";
    } else if (bytes >= KB) {
        ss << (bytes / KB) << " KB";
    } else {
        ss << bytes << " B";
    }
    return QString::fromStdString(ss.str());
}

QString TransferTableModel::FormatSpeed(uint64_t bytesPerSec) {
    if (bytesPerSec == 0) return QStringLiteral("--");
    return FormatBytes(bytesPerSec) + QStringLiteral("/s");
}

QString TransferTableModel::FormatEta(int64_t seconds) {
    if (seconds < 0) return QStringLiteral("--");
    if (seconds == 0) return QStringLiteral("< 1s");

    int64_t hrs = seconds / 3600;
    int64_t mins = (seconds % 3600) / 60;
    int64_t secs = seconds % 60;

    if (hrs > 0) {
        return QString("%1h %2m").arg(hrs).arg(mins);
    } else if (mins > 0) {
        return QString("%1m %2s").arg(mins).arg(secs);
    }
    return QString("%1s").arg(secs);
}

QVariant TransferTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= static_cast<int>(tasks_.size())) {
        return QVariant();
    }

    const auto& task = tasks_[index.row()];
    auto progress = task->GetProgress();
    auto state = task->GetState();

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case ColName:
                return QString::fromStdString(task->GetFileName());
            case ColSize:
                if (progress.totalBytes > 0) {
                    return FormatBytes(progress.totalBytes);
                } else if (progress.completedBytes > 0) {
                    if (state == DownloadState::Seeding || state == DownloadState::Completed) {
                        return FormatBytes(progress.completedBytes);
                    }
                    return FormatBytes(progress.completedBytes) + " (chunked)";
                }
                return QStringLiteral("--");
            case ColProgress: {
                double pct = (state == DownloadState::Seeding || state == DownloadState::Completed)
                    ? 100.0
                    : progress.progressPercent;
                return QString::number(pct, 'f', 1) + "%";
            }
            case ColStatus:
                if (state == DownloadState::Error) {
                    std::string err = task->GetErrorMessage();
                    if (!err.empty()) {
                        return QString("Error: %1").arg(QString::fromStdString(err));
                    }
                    return QStringLiteral("Error");
                }
                if (state == DownloadState::Checking && task->GetProtocol() == Protocol::DirectHttp) {
                    return QStringLiteral("Rebuilding...");
                }
                return QString::fromStdString(DownloadStateToString(state));
            case ColDownSpeed:
                if (state == DownloadState::Checking && task->GetProtocol() == Protocol::DirectHttp && progress.mergeDiskSpeedBps > 0) {
                    return FormatSpeed(progress.mergeDiskSpeedBps) + QStringLiteral(" (disk)");
                }
                return (state == DownloadState::Downloading) ? FormatSpeed(progress.downloadSpeedBytesPerSec) : QStringLiteral("--");
            case ColUpSpeed:
                return ((state == DownloadState::Downloading || state == DownloadState::Seeding) && task->GetProtocol() == Protocol::BitTorrent)
                    ? FormatSpeed(progress.uploadSpeedBytesPerSec) : QStringLiteral("--");
            case ColEta:
                if (state == DownloadState::Checking && task->GetProtocol() == Protocol::DirectHttp) {
                    return FormatEta(progress.mergeEtaSeconds);
                }
                return (state == DownloadState::Downloading) ? FormatEta(progress.etaSeconds) : QStringLiteral("--");
            case ColConnections:
                if (task->GetProtocol() == Protocol::BitTorrent) {
                    return QString("%1 (%2)").arg(progress.seeds).arg(progress.peers);
                }
                return QString::number(progress.activeConnections);
            case ColCategory:
                switch (task->GetProtocol()) {
                    case Protocol::DirectHttp: return QStringLiteral("Direct / Web");
                    case Protocol::BitTorrent: return QStringLiteral("Torrent");
                    case Protocol::MediaStream: return QStringLiteral("Media Stream");
                }
                break;
        }
    } else if (role == Qt::ForegroundRole) {
        if (index.column() == ColStatus) {
            switch (state) {
                case DownloadState::Downloading: return QColor(96, 165, 250);
                case DownloadState::Connecting:  return QColor(147, 197, 253);
                case DownloadState::Completed:   return QColor(34, 197, 94);
                case DownloadState::Paused:      return QColor(156, 163, 175);
                case DownloadState::Error:       return QColor(248, 113, 113);
                default:                         return QColor(209, 213, 219);
            }
        }
    } else if (role == Qt::DecorationRole && index.column() == ColName) {
        return IconProvider::FileIconForName(QString::fromStdString(task->GetFileName()), task->GetProtocol());
    } else if (role == Qt::UserRole) {
        // Raw progress percentage for SegmentDelegate painting (force 100.0% on Completed/Seeding)
        if (state == DownloadState::Seeding || state == DownloadState::Completed) {
            return 100.0;
        }
        return progress.progressPercent;
    } else if (role == Qt::UserRole + 1) {
        return state == DownloadState::Downloading || state == DownloadState::Connecting || state == DownloadState::Checking;
    } else if (role == Qt::ToolTipRole) {
        if (index.column() == ColStatus && state == DownloadState::Error) {
            return QString("Error Detail: %1").arg(QString::fromStdString(task->GetErrorMessage().empty() ? "Transfer failed" : task->GetErrorMessage()));
        }
        if (index.column() == ColName) {
            return QString("Source: %1\nTarget: %2").arg(
                QString::fromStdString(task->GetSourceUrl()),
                QString::fromStdString(task->GetTargetPath()));
        }
    }

    return QVariant();
}

QVariant TransferTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
        switch (section) {
            case ColName:        return QStringLiteral("File Name");
            case ColSize:        return QStringLiteral("Size");
            case ColProgress:    return QStringLiteral("Progress");
            case ColStatus:      return QStringLiteral("Status");
            case ColDownSpeed:   return QStringLiteral("Down Speed");
            case ColUpSpeed:     return QStringLiteral("Up Speed");
            case ColEta:         return QStringLiteral("ETA");
            case ColConnections: return QStringLiteral("Peers / Sockets");
            case ColCategory:    return QStringLiteral("Category");
        }
    }
    return QVariant();
}

void TransferTableModel::SetTasks(std::vector<DownloadTaskPtr> tasks) {
    beginResetModel();
    tasks_ = std::move(tasks);
    endResetModel();
}

void TransferTableModel::AddTask(const DownloadTaskPtr& task) {
    beginInsertRows(QModelIndex(), static_cast<int>(tasks_.size()), static_cast<int>(tasks_.size()));
    tasks_.push_back(task);
    endInsertRows();
}

void TransferTableModel::UpdateTaskState(const TaskId& taskId, DownloadState newState) {
    for (size_t i = 0; i < tasks_.size(); ++i) {
        if (tasks_[i]->GetId() == taskId) {
            tasks_[i]->ForceState(newState);
            emit dataChanged(index(static_cast<int>(i), ColSize), index(static_cast<int>(i), ColConnections));
            break;
        }
    }
}

void TransferTableModel::UpdateTaskProgress(const TaskId& taskId, const TaskProgress& progress) {
    for (size_t i = 0; i < tasks_.size(); ++i) {
        if (tasks_[i]->GetId() == taskId) {
            tasks_[i]->SetProgress(progress);
            emit dataChanged(index(static_cast<int>(i), ColSize), index(static_cast<int>(i), ColConnections));
            break;
        }
    }
}

void TransferTableModel::RemoveTask(const TaskId& taskId) {
    for (size_t i = 0; i < tasks_.size(); ++i) {
        if (tasks_[i]->GetId() == taskId) {
            beginRemoveRows(QModelIndex(), static_cast<int>(i), static_cast<int>(i));
            tasks_.erase(tasks_.begin() + i);
            endRemoveRows();
            break;
        }
    }
}

void TransferTableModel::RefreshAllIcons() {
    if (tasks_.empty()) return;
    emit dataChanged(index(0, ColName), index(static_cast<int>(tasks_.size()) - 1, ColName), {Qt::DecorationRole});
}

DownloadTaskPtr TransferTableModel::GetTaskAt(int row) const {
    if (row >= 0 && row < static_cast<int>(tasks_.size())) {
        return tasks_[row];
    }
    return nullptr;
}

} // namespace dope::ui
