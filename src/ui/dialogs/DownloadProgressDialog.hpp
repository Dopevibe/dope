#pragma once

#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QWidget>
#include <QFrame>
#include <QCheckBox>
#include <QSpinBox>
#include <QComboBox>
#include <QPixmap>
#include <memory>
#include <string>
#include <vector>
#include "model/DownloadTask.hpp"
#include "direct/Segment.hpp"
#include "ui/widgets/SpeedGraphWidget.hpp"
#include "ui/widgets/SegmentMapWidget.hpp"

namespace dope::ui {

class DownloadProgressDialog : public QDialog {
    Q_OBJECT

public:
    explicit DownloadProgressDialog(dope::TaskId taskId, QWidget* parent = nullptr);
    ~DownloadProgressDialog() override;

signals:
    void MinimizeToTrayRequested(const dope::TaskId& taskId);

protected:
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private slots:
    void OnTimerTick();
    void OnPauseResumeClicked();
    void OnCancelClicked();
    void OnRefreshUrlClicked();
    void OnPreviewPartialClicked();
    void OnToggleDetails();
    void OnMinimizeToTrayClicked();
    void OnApplySpeedLimit();

private:
    void SetupUi();
    void UpdateElidedUrl();
    void UpdateDisplay(const dope::TaskProgress& prog, dope::DownloadState state);
    void ExecuteCompletionActions();

    dope::TaskId taskId_;
    dope::DownloadTaskPtr task_;
    bool dark_{true};
    QPixmap backdrop_;
    QString rawUrl_;

    QTabWidget* tabWidget_{nullptr};
    QLabel* urlLabel_{nullptr};
    QLabel* statusValueLabel_{nullptr};
    QLabel* fileSizeValueLabel_{nullptr};
    QLabel* downloadedValueLabel_{nullptr};
    QLabel* transferRateValueLabel_{nullptr};
    QLabel* timeLeftValueLabel_{nullptr};
    QLabel* resumeValueLabel_{nullptr};
    QLabel* storageModeLabel_{nullptr};

    QProgressBar* mainProgressBar_{nullptr};
    SpeedGraphWidget* speedGraph_{nullptr};
    QPushButton* detailsButton_{nullptr};
    QPushButton* trayButton_{nullptr};
    QPushButton* refreshUrlButton_{nullptr};
    QPushButton* previewButton_{nullptr};
    QPushButton* openFolderButton_{nullptr};
    QPushButton* pauseResumeButton_{nullptr};
    QPushButton* cancelButton_{nullptr};

    QWidget* detailsContainer_{nullptr};
    QLabel* segTitleLabel_{nullptr};
    SegmentMapWidget* segmentBar_{nullptr};
    QTableWidget* connectionsTable_{nullptr};
    QFrame* summaryCard_{nullptr};
    QLabel* summaryLabel_{nullptr};

    // Speed Limiter tab controls
    QCheckBox* limitEnableCheck_{nullptr};
    QSpinBox* limitValueSpin_{nullptr};
    QComboBox* limitUnitCombo_{nullptr};

    // Options on completion tab controls
    QCheckBox* openFileDoneCheck_{nullptr};
    QCheckBox* openFolderDoneCheck_{nullptr};
    QCheckBox* closeWindowDoneCheck_{nullptr};
    QCheckBox* verifyHashDoneCheck_{nullptr};
    QComboBox* powerActionCombo_{nullptr};

    QTimer* updateTimer_{nullptr};
    bool detailsVisible_{true};
    bool completionHandled_{false};
};

} // namespace dope::ui
