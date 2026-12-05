#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QPixmap>
#include <QTimer>
#include <string>
#include <vector>

namespace dope {
struct TorrentPreviewInfo;
}

namespace dope::ui {

class AddTorrentDialog : public QDialog {
    Q_OBJECT

public:
    explicit AddTorrentDialog(QWidget* parent = nullptr);
    ~AddTorrentDialog() override;

    void SetTorrentSource(const QString& src);
    QString GetTorrentSource() const;
    QString GetResolvedInfoHash() const;
    QString GetDestinationPath() const;
    QString GetCategory() const;
    bool IsSequentialStreamingEnabled() const;
    bool IsFirstLastPiecePriorityEnabled() const;
    bool ShouldStartImmediately() const;
    std::vector<int> GetSelectedFilePriorities() const;

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void OnBrowseTorrentFile();
    void OnBrowseDestination();
    void OnSourceChanged(const QString& text);
    void OnFilterFilesChanged(const QString& filter);
    void OnSelectAllFiles();
    void OnSelectNoFiles();
    void OnPollMagnetMetadata();

private:
    void UpdateDriveFreeSpace();
    void PopulatePreviewFromSource(const QString& src);
    void PopulateFileTree(const dope::TorrentPreviewInfo& info);
    void StopMetadataPreview();
    void SetTreeCheckStateRecursive(QTreeWidgetItem* item, Qt::CheckState state);

    bool dark_{true};
    QPixmap backdrop_;
    int totalTorrentFiles_{0};
    std::string activePreviewHash_;
    QString resolvedInfoHash_;
    QTimer* metadataPollTimer_{nullptr};
    int metadataPollTicks_{0};

    QLineEdit* sourceEdit_{nullptr};
    QLineEdit* destEdit_{nullptr};
    QLabel* freeSpaceLabel_{nullptr};
    QComboBox* categoryCombo_{nullptr};
    QCheckBox* startNowCheck_{nullptr};
    QCheckBox* sequentialCheck_{nullptr};
    QCheckBox* firstLastCheck_{nullptr};

    QLabel* metaNameLabel_{nullptr};
    QLabel* metaSizeLabel_{nullptr};
    QLabel* metaHashLabel_{nullptr};
    QLabel* metaCommentLabel_{nullptr};

    QLineEdit* fileFilterEdit_{nullptr};
    QTreeWidget* fileTree_{nullptr};
    QPushButton* startButton_{nullptr};
};

} // namespace dope::ui
