#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QProgressBar>
#include <QPixmap>
#include "model/DownloadTask.hpp"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace dope::ui {

class DownloadConfirmDialog : public QDialog {
    Q_OBJECT

public:
    explicit DownloadConfirmDialog(const QString& url,
                                   const QString& fileName,
                                   const QString& baseDir,
                                   bool isMediaStream,
                                   uint64_t estimatedBytes,
                                   const QString& quality,
                                   const QString& format,
                                   QWidget* parent = nullptr,
                                   const std::string& referrer = {},
                                   const std::string& cookies = {},
                                   const std::string& userAgent = {});
    ~DownloadConfirmDialog() override;

    QString GetDestinationPath() const;
    QString GetFileName() const;
    QString GetCategory() const;
    uint32_t GetSelectedConnections() const;
    bool ShouldStartImmediately() const { return startImmediately_; }
    bool ShouldConfirmFutureDownloads() const;
    bool ShouldRememberCategoryDir() const;
    QString TakeSpeculativeTempPath();
    DownloadTask::CachedHttpProbe GetCachedProbe() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private slots:
    void OnCategoryChanged(int index);
    void OnBrowseSaveAs();
    void OnSavePathEdited(const QString& path);

private:
    void TryAutoSelectDriveWithSpace();
    void UpdateDriveSpaceReadout();
    void UpdateElidedTitle();
    void StartSpeculativePrefetch();
    void AbortAndCleanPrefetch();
    QString InferCategoryForFile(const QString& fileName, bool isMediaStream) const;
    QString BuildPathForCategory(const QString& category, const QString& fileName) const;

    QString sourceUrl_;
    QString fullFileName_;
    QString baseDir_;
    std::string referrer_;
    std::string cookies_;
    std::string userAgent_;
    bool isMediaStream_{false};
    bool startImmediately_{true};
    bool userEditedPath_{false};
    bool dark_{true};
    QString autoSwitchedDriveNote_;
    uint64_t estimatedBytes_{0};

    // Speculative background pre-download state
    struct PrefetchState {
        std::atomic<bool> abort{false};
        std::atomic<bool> completed{false};
        std::atomic<uint64_t> fetchedBytes{0};
        std::string tempPath;
    };
    std::shared_ptr<PrefetchState> prefetch_;
    bool prefetchHandedOff_{false};
    struct ProbeCacheState {
        std::mutex mtx;
        DownloadTask::CachedHttpProbe probe;
    };
    std::shared_ptr<ProbeCacheState> probeCache_;

    QPixmap backdrop_;
    QLabel* titleLbl_{nullptr};
    QLabel* prefetchStatusLbl_{nullptr};
    QLineEdit* urlEdit_{nullptr};
    QComboBox* categoryCombo_{nullptr};
    QComboBox* connectionsCombo_{nullptr};
    QLineEdit* saveAsEdit_{nullptr};
    QLabel* sizeValueLabel_{nullptr};
    QLabel* infoValueLabel_{nullptr};
    QLabel* spaceStatusLabel_{nullptr};
    QProgressBar* spaceBar_{nullptr};
    QCheckBox* rememberCategoryDirCheck_{nullptr};
    QCheckBox* confirmFutureCheck_{nullptr};
};

} // namespace dope::ui
