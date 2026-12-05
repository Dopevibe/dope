#pragma once

#include <QAbstractTableModel>
#include <vector>
#include <memory>
#include "model/DownloadTask.hpp"

namespace dope::ui {

class TransferTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column {
        ColName = 0,
        ColSize,
        ColProgress,
        ColStatus,
        ColDownSpeed,
        ColUpSpeed,
        ColEta,
        ColConnections,
        ColCategory,
        ColumnCount
    };

    explicit TransferTableModel(QObject* parent = nullptr);
    ~TransferTableModel() override = default;

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    void SetTasks(std::vector<DownloadTaskPtr> tasks);
    void AddTask(const DownloadTaskPtr& task);
    void UpdateTaskState(const TaskId& taskId, DownloadState newState);
    void UpdateTaskProgress(const TaskId& taskId, const TaskProgress& progress);
    void RemoveTask(const TaskId& taskId);
    void RefreshAllIcons();

    DownloadTaskPtr GetTaskAt(int row) const;

    static QString FormatBytes(uint64_t bytes);
    static QString FormatSpeed(uint64_t bytesPerSec);
    static QString FormatEta(int64_t seconds);

private:
    std::vector<DownloadTaskPtr> tasks_;
};

} // namespace dope::ui
