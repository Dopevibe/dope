#include "DownloadProgressDialog.hpp"
#include "core/DownloadManager.hpp"
#include "direct/DirectDownloader.hpp"
#include "ui/TransferTableModel.hpp"
#include "ui/IconProvider.hpp"
#include "ui/Win32Chrome.hpp"
#include "common/Config.hpp"
#include "common/Sha256.hpp"
#include "db/Database.hpp"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QDesktopServices>
#include <QInputDialog>
#include <QMessageBox>
#include <QProcess>
#include <QFileInfo>
#include <QDir>
#include <QUrl>
#include <QEvent>
#include <QCloseEvent>
#include <QPainter>
#include <QFontMetrics>
#include <QTimer>
#include <thread>

namespace dope::ui {

DownloadProgressDialog::DownloadProgressDialog(dope::TaskId taskId, QWidget* parent)
    : QDialog(parent),
      taskId_(std::move(taskId)),
      task_(DownloadManager::Instance().GetTask(taskId_)) {
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::WindowMinimizeButtonHint);
    setMinimumSize(820, 520);
    resize(850, 595);

    dark_ = Config::Instance().GetString("ui.theme", "obsidian") != "paper";
    ApplyNativeTitleBarTheme(this, dark_);
    if (dark_) {
        backdrop_.load(QStringLiteral(":/art/bg_progress.jpg"));
    }

    SetupUi();

    updateTimer_ = new QTimer(this);
    connect(updateTimer_, &QTimer::timeout, this, &DownloadProgressDialog::OnTimerTick);
    updateTimer_->start(120);
    OnTimerTick();
}

DownloadProgressDialog::~DownloadProgressDialog() {
    if (updateTimer_) updateTimer_->stop();
}

void DownloadProgressDialog::paintEvent(QPaintEvent* event) {
    if (dark_ && !backdrop_.isNull()) {
        QPainter p(this);
        PaintObsidianBackdrop(p, rect(), backdrop_, 0.44);
    } else {
        QDialog::paintEvent(event);
    }
}

void DownloadProgressDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    UpdateElidedUrl();
}

void DownloadProgressDialog::UpdateElidedUrl() {
    if (!urlLabel_) return;
    int avail = std::max(260, width() - 74);
    QFontMetrics fm(urlLabel_->font());
    urlLabel_->setText(fm.elidedText(rawUrl_, Qt::ElideMiddle, avail));
    urlLabel_->setToolTip(rawUrl_);
}

void DownloadProgressDialog::SetupUi() {
    QString titleName = task_ ? QString::fromStdString(task_->GetFileName()) : QStringLiteral("Download Progress");
    setWindowTitle(QString("0% \u2014 %1").arg(titleName));

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setSpacing(10);
    rootLayout->setContentsMargins(16, 12, 16, 14);

    tabWidget_ = new QTabWidget(this);

    // =========================================================================
    // TAB 1: Download status
    // =========================================================================
    auto* statusTab = new QWidget(this);
    statusTab->setAttribute(Qt::WA_TranslucentBackground, dark_);
    auto* statusLayout = new QVBoxLayout(statusTab);
    statusLayout->setSpacing(10);
    statusLayout->setContentsMargins(12, 12, 12, 12);

    rawUrl_ = task_ ? QString::fromStdString(task_->GetSourceUrl()) : QString();
    urlLabel_ = new QLabel(statusTab);
    urlLabel_->setWordWrap(false);
    urlLabel_->setFixedHeight(22);
    urlLabel_->setStyleSheet(QStringLiteral("color: #60A5FA; font-size: 12px; font-weight: 500; background: transparent;"));
    statusLayout->addWidget(urlLabel_);
    UpdateElidedUrl();

    auto* infoCard = new QFrame(statusTab);
    infoCard->setStyleSheet(dark_
        ? QStringLiteral("QFrame { background-color: rgba(18, 23, 30, 200); border: 1px solid rgba(50, 62, 78, 165); border-radius: 9px; }")
        : QStringLiteral("QFrame { background-color: #FFFDF8; border: 1px solid #D4CCB8; border-radius: 9px; }"));
    auto* grid = new QGridLayout(infoCard);
    grid->setContentsMargins(14, 11, 14, 11);
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(6);

    auto addRow = [&](int row, const QString& labelText, QLabel*& valuePtr, const QString& initialVal = QStringLiteral("--")) {
        auto* lbl = new QLabel(labelText, infoCard);
        lbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 12px; font-weight: 600; background: transparent; border: none;"));
        lbl->setMinimumWidth(128);
        valuePtr = new QLabel(initialVal, infoCard);
        valuePtr->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 600; background: transparent; border: none;"));
        grid->addWidget(lbl, row, 0);
        grid->addWidget(valuePtr, row, 1);
    };

    addRow(0, QStringLiteral("Status"), statusValueLabel_, QStringLiteral("Connecting..."));
    addRow(1, QStringLiteral("File size"), fileSizeValueLabel_, QStringLiteral("--"));
    addRow(2, QStringLiteral("Downloaded"), downloadedValueLabel_, QStringLiteral("0 B (0.00%)"));
    addRow(3, QStringLiteral("Transfer rate"), transferRateValueLabel_, QStringLiteral("--"));
    addRow(4, QStringLiteral("Time left"), timeLeftValueLabel_, QStringLiteral("--"));
    addRow(5, QStringLiteral("Resume capability"), resumeValueLabel_, QStringLiteral("Checking..."));
    addRow(6, QStringLiteral("Storage engine"), storageModeLabel_, QStringLiteral("Auto"));

    grid->setColumnStretch(1, 1);
    statusLayout->addWidget(infoCard);

    mainProgressBar_ = new QProgressBar(statusTab);
    mainProgressBar_->setRange(0, 100);
    mainProgressBar_->setValue(0);
    mainProgressBar_->setFormat(QStringLiteral("%p%"));
    statusLayout->addWidget(mainProgressBar_);

    speedGraph_ = new SpeedGraphWidget(statusTab);
    speedGraph_->SetDarkMode(dark_);
    speedGraph_->setMaximumHeight(92);
    statusLayout->addWidget(speedGraph_);

    // Action Buttons Row
    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(6);

    detailsButton_ = new QPushButton(QStringLiteral("Hide details"), statusTab);
    connect(detailsButton_, &QPushButton::clicked, this, &DownloadProgressDialog::OnToggleDetails);

    trayButton_ = new QPushButton(QStringLiteral("To Tray"), statusTab);
    trayButton_->setToolTip(QStringLiteral("Hide this progress window to the active downloads tray icon"));
    connect(trayButton_, &QPushButton::clicked, this, &DownloadProgressDialog::OnMinimizeToTrayClicked);

    refreshUrlButton_ = new QPushButton(IconProvider::Refresh(), QStringLiteral("  Refresh Link"), statusTab);
    refreshUrlButton_->setIconSize(QSize(16, 16));
    refreshUrlButton_->setToolTip(QStringLiteral("Replace an expired download URL without losing downloaded progress"));
    connect(refreshUrlButton_, &QPushButton::clicked, this, &DownloadProgressDialog::OnRefreshUrlClicked);

    previewButton_ = new QPushButton(IconProvider::Start(), QStringLiteral("  Preview"), statusTab);
    previewButton_->setIconSize(QSize(16, 16));
    previewButton_->setToolTip(QStringLiteral("Play the downloaded portion of this video/audio file in VLC or your media player"));
    connect(previewButton_, &QPushButton::clicked, this, &DownloadProgressDialog::OnPreviewPartialClicked);

    openFolderButton_ = new QPushButton(IconProvider::Folder(), QStringLiteral("  Open Folder"), statusTab);
    openFolderButton_->setIconSize(QSize(16, 16));
    connect(openFolderButton_, &QPushButton::clicked, this, [this]() {
        if (!task_) return;
        QString targetPath = QString::fromStdString(task_->GetTargetPath());
        QFileInfo fi(targetPath);
        QString highlightPath;
        if (fi.exists()) {
            highlightPath = fi.absoluteFilePath();
        } else if (QFileInfo::exists(targetPath + QStringLiteral(".dope.part"))) {
            highlightPath = targetPath + QStringLiteral(".dope.part");
        } else {
            // Check yt-dlp partial files (e.g., Video.f400.mp4.part)
            QDir dir = fi.dir();
            QString stem = fi.completeBaseName();
            QStringList parts = dir.entryList({stem + QStringLiteral("*.part")}, QDir::Files, QDir::Size);
            if (!parts.isEmpty()) highlightPath = dir.absoluteFilePath(parts.first());
        }
#ifdef _WIN32
        if (!highlightPath.isEmpty()) {
            QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(highlightPath)});
            return;
        }
#endif
        QDesktopServices::openUrl(QUrl::fromLocalFile(fi.dir().absolutePath()));
    });

    pauseResumeButton_ = new QPushButton(IconProvider::Pause(), QStringLiteral("  Pause"), statusTab);
    pauseResumeButton_->setIconSize(QSize(16, 16));
    connect(pauseResumeButton_, &QPushButton::clicked, this, &DownloadProgressDialog::OnPauseResumeClicked);

    cancelButton_ = new QPushButton(QStringLiteral("Cancel"), statusTab);
    connect(cancelButton_, &QPushButton::clicked, this, &DownloadProgressDialog::OnCancelClicked);

    btnRow->addWidget(detailsButton_);
    btnRow->addWidget(trayButton_);
    btnRow->addWidget(refreshUrlButton_);
    btnRow->addWidget(previewButton_);
    btnRow->addWidget(openFolderButton_);
    btnRow->addStretch();
    btnRow->addWidget(pauseResumeButton_);
    btnRow->addWidget(cancelButton_);
    statusLayout->addLayout(btnRow);

    // Collapsible Details Panel (SegmentMap + Socket Table OR Stream/Completion Summary Card)
    detailsContainer_ = new QWidget(statusTab);
    auto* detailsLayout = new QVBoxLayout(detailsContainer_);
    detailsLayout->setSpacing(6);
    detailsLayout->setContentsMargins(0, 4, 0, 0);

    segTitleLabel_ = new QLabel(QStringLiteral("Connection Segments & Progress Map"), detailsContainer_);
    segTitleLabel_->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 600; background: transparent;"));
    detailsLayout->addWidget(segTitleLabel_);

    segmentBar_ = new SegmentMapWidget(detailsContainer_);
    segmentBar_->SetDarkMode(dark_);
    detailsLayout->addWidget(segmentBar_);

    connectionsTable_ = new QTableWidget(detailsContainer_);
    connectionsTable_->setColumnCount(4);
    connectionsTable_->setHorizontalHeaderLabels({
        QStringLiteral("Socket"),
        QStringLiteral("Downloaded"),
        QStringLiteral("Speed"),
        QStringLiteral("Status")
    });
    connectionsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    connectionsTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    connectionsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    connectionsTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    connectionsTable_->verticalHeader()->setVisible(false);
    connectionsTable_->setShowGrid(false);
    connectionsTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    connectionsTable_->setSelectionMode(QAbstractItemView::NoSelection);
    connectionsTable_->setAlternatingRowColors(true);
    connectionsTable_->setMinimumHeight(125);
    detailsLayout->addWidget(connectionsTable_);

    summaryCard_ = new QFrame(detailsContainer_);
    summaryCard_->setStyleSheet(dark_
        ? QStringLiteral("QFrame { background-color: rgba(16, 24, 30, 210); border: 1px solid rgba(50, 66, 80, 175); border-radius: 8px; }")
        : QStringLiteral("QFrame { background-color: #F8F5EE; border: 1px solid #D4CCB8; border-radius: 8px; }"));
    auto* sumLay = new QVBoxLayout(summaryCard_);
    sumLay->setContentsMargins(14, 12, 14, 12);
    summaryLabel_ = new QLabel(summaryCard_);
    summaryLabel_->setWordWrap(true);
    summaryLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    summaryLabel_->setStyleSheet(QStringLiteral("font-size: 12px; color: #CBD5E1; background: transparent; border: none;"));
    sumLay->addWidget(summaryLabel_);
    summaryCard_->setVisible(false);
    detailsLayout->addWidget(summaryCard_);

    statusLayout->addWidget(detailsContainer_, 1);
    tabWidget_->addTab(statusTab, QStringLiteral("Download Status"));

    // =========================================================================
    // TAB 2: Speed Limiter
    // =========================================================================
    auto* limiterTab = new QWidget(this);
    auto* limLayout = new QVBoxLayout(limiterTab);
    limLayout->setSpacing(12);
    limLayout->setContentsMargins(16, 16, 16, 16);

    limitEnableCheck_ = new QCheckBox(QStringLiteral("Enable per-download speed limit"), limiterTab);
    uint64_t existingLim = task_ ? task_->GetSpeedLimit() : 0;
    limitEnableCheck_->setChecked(existingLim > 0);
    limLayout->addWidget(limitEnableCheck_);

    auto* limRow = new QHBoxLayout();
    limRow->setSpacing(8);
    limRow->addWidget(new QLabel(QStringLiteral("Maximum transfer rate:"), limiterTab));
    limitValueSpin_ = new QSpinBox(limiterTab);
    limitValueSpin_->setRange(10, 500000);
    limitUnitCombo_ = new QComboBox(limiterTab);
    limitUnitCombo_->addItems({QStringLiteral("KB/s"), QStringLiteral("MB/s")});
    if (existingLim >= 1024 * 1024) {
        limitUnitCombo_->setCurrentIndex(1);
        limitValueSpin_->setValue(static_cast<int>(existingLim / (1024 * 1024)));
    } else if (existingLim > 0) {
        limitUnitCombo_->setCurrentIndex(0);
        limitValueSpin_->setValue(static_cast<int>(existingLim / 1024));
    } else {
        limitUnitCombo_->setCurrentIndex(1);
        limitValueSpin_->setValue(5);
    }
    limRow->addWidget(limitValueSpin_);
    limRow->addWidget(limitUnitCombo_);

    auto* applyLimBtn = new QPushButton(QStringLiteral("Apply Limit"), limiterTab);
    applyLimBtn->setObjectName(QStringLiteral("primaryButton"));
    connect(applyLimBtn, &QPushButton::clicked, this, &DownloadProgressDialog::OnApplySpeedLimit);
    limRow->addWidget(applyLimBtn);
    limRow->addStretch();
    limLayout->addLayout(limRow);

    auto* presetRow = new QHBoxLayout();
    presetRow->setSpacing(6);
    auto addPreset = [&](const QString& label, uint64_t bps) {
        auto* btn = new QPushButton(label, limiterTab);
        btn->setObjectName(QStringLiteral("pillButton"));
        connect(btn, &QPushButton::clicked, this, [this, bps]() {
            if (bps == 0) {
                limitEnableCheck_->setChecked(false);
            } else {
                limitEnableCheck_->setChecked(true);
                if (bps >= 1024 * 1024) {
                    limitUnitCombo_->setCurrentIndex(1);
                    limitValueSpin_->setValue(static_cast<int>(bps / (1024 * 1024)));
                } else {
                    limitUnitCombo_->setCurrentIndex(0);
                    limitValueSpin_->setValue(static_cast<int>(bps / 1024));
                }
            }
            OnApplySpeedLimit();
        });
        presetRow->addWidget(btn);
    };
    addPreset(QStringLiteral("500 KB/s"), 500ULL * 1024);
    addPreset(QStringLiteral("2 MB/s"), 2ULL * 1024 * 1024);
    addPreset(QStringLiteral("5 MB/s"), 5ULL * 1024 * 1024);
    addPreset(QStringLiteral("10 MB/s"), 10ULL * 1024 * 1024);
    addPreset(QStringLiteral("25 MB/s"), 25ULL * 1024 * 1024);
    addPreset(QStringLiteral("Unlimited"), 0);
    presetRow->addStretch();
    limLayout->addLayout(presetRow);

    auto* limNote = new QLabel(QStringLiteral("Speed limit changes apply immediately without pausing the transfer."), limiterTab);
    limNote->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11.5px;"));
    limLayout->addWidget(limNote);
    limLayout->addStretch();
    tabWidget_->addTab(limiterTab, QStringLiteral("Speed Limiter"));

    // =========================================================================
    // TAB 3: Options on completion
    // =========================================================================
    auto* optTab = new QWidget(this);
    auto* optLayout = new QVBoxLayout(optTab);
    optLayout->setSpacing(10);
    optLayout->setContentsMargins(16, 16, 16, 16);

    openFileDoneCheck_ = new QCheckBox(QStringLiteral("Open downloaded file automatically when complete"), optTab);
    openFolderDoneCheck_ = new QCheckBox(QStringLiteral("Open destination folder when complete"), optTab);
    closeWindowDoneCheck_ = new QCheckBox(QStringLiteral("Close this progress window when complete"), optTab);
    verifyHashDoneCheck_ = new QCheckBox(QStringLiteral("Verify SHA-256 checksum on completion"), optTab);
    optLayout->addWidget(openFileDoneCheck_);
    optLayout->addWidget(openFolderDoneCheck_);
    optLayout->addWidget(closeWindowDoneCheck_);
    optLayout->addWidget(verifyHashDoneCheck_);

    auto* powerRow = new QHBoxLayout();
    powerRow->addWidget(new QLabel(QStringLiteral("System power action on completion:"), optTab));
    powerActionCombo_ = new QComboBox(optTab);
    powerActionCombo_->addItems({
        QStringLiteral("Do nothing"),
        QStringLiteral("Sleep PC"),
        QStringLiteral("Hibernate PC"),
        QStringLiteral("Shut down PC")
    });
    powerRow->addWidget(powerActionCombo_);
    powerRow->addStretch();
    optLayout->addLayout(powerRow);
    optLayout->addStretch();
    tabWidget_->addTab(optTab, QStringLiteral("Options on Completion"));

    rootLayout->addWidget(tabWidget_);
}

void DownloadProgressDialog::OnApplySpeedLimit() {
    uint64_t bps = 0;
    if (limitEnableCheck_ && limitEnableCheck_->isChecked()) {
        uint64_t mult = (limitUnitCombo_->currentIndex() == 1) ? (1024ULL * 1024ULL) : 1024ULL;
        bps = static_cast<uint64_t>(limitValueSpin_->value()) * mult;
    }
    DownloadManager::Instance().SetTaskSpeedLimit(taskId_, bps);
}

void DownloadProgressDialog::OnTimerTick() {
    if (!task_) {
        task_ = DownloadManager::Instance().GetTask(taskId_);
        if (!task_) return;
    }

    auto prog = task_->GetProgress();
    auto state = task_->GetState();
    UpdateDisplay(prog, state);
}

void DownloadProgressDialog::UpdateDisplay(const dope::TaskProgress& prog, dope::DownloadState state) {
    QString fileName = QString::fromStdString(task_->GetFileName());
    QString curUrl = QString::fromStdString(task_->GetSourceUrl());
    if (curUrl != rawUrl_) {
        rawUrl_ = curUrl;
        UpdateElidedUrl();
    }

    bool isRebuilding = (state == DownloadState::Checking && task_->GetProtocol() == Protocol::DirectHttp);
    int pctInt = std::clamp(static_cast<int>(prog.progressPercent), 0, 100);
    setWindowTitle(isRebuilding
        ? QString("Rebuilding %1% \u2014 %2").arg(pctInt).arg(fileName)
        : QString("%1% \u2014 %2").arg(pctInt).arg(fileName));

    QString statusStr;
    QString statusColor = QStringLiteral("#F0EFEA");
    switch (state) {
        case DownloadState::Queued:     statusStr = QStringLiteral("Queued"); statusColor = QStringLiteral("#9CA3AF"); break;
        case DownloadState::Connecting: statusStr = QStringLiteral("Connecting to server..."); statusColor = QStringLiteral("#60A5FA"); break;
        case DownloadState::Checking:
            statusStr = isRebuilding ? QStringLiteral("Rebuilding file on disk...") : QStringLiteral("Verifying file integrity...");
            statusColor = QStringLiteral("#60A5FA");
            break;
        case DownloadState::Downloading: {
            std::string stage = task_->GetStreamStage();
            statusStr = (task_->GetProtocol() == Protocol::MediaStream && !stage.empty())
                ? QString::fromStdString(stage)
                : QStringLiteral("Receiving data...");
            statusColor = QStringLiteral("#34D399");
            break;
        }
        case DownloadState::Paused:     statusStr = QStringLiteral("Paused"); statusColor = QStringLiteral("#FBBF24"); break;
        case DownloadState::Completed:  statusStr = QStringLiteral("Completed"); statusColor = QStringLiteral("#10B981"); break;
        case DownloadState::Seeding:    statusStr = QStringLiteral("Seeding"); statusColor = QStringLiteral("#34D399"); break;
        case DownloadState::Error:
            statusStr = QString("Error: %1").arg(QString::fromStdString(task_->GetErrorMessage()));
            statusColor = QStringLiteral("#FB7185");
            break;
        default: statusStr = QString::fromStdString(DownloadStateToString(state)); break;
    }
    statusValueLabel_->setText(statusStr);
    statusValueLabel_->setStyleSheet(QString("font-size: 12px; font-weight: 600; color: %1; background: transparent; border: none;").arg(statusColor));

    if (prog.totalBytes > 0) {
        fileSizeValueLabel_->setText(TransferTableModel::FormatBytes(prog.totalBytes));
        if (isRebuilding && prog.mergeBytesTotal > 0) {
            downloadedValueLabel_->setText(QString("Merged %1 / %2 (%3%)")
                .arg(TransferTableModel::FormatBytes(prog.mergeBytesCompleted),
                     TransferTableModel::FormatBytes(prog.mergeBytesTotal),
                     QString::number(prog.progressPercent, 'f', 1)));
        } else {
            downloadedValueLabel_->setText(QString("%1 (%2%)")
                .arg(TransferTableModel::FormatBytes(prog.completedBytes),
                     QString::number(prog.progressPercent, 'f', 2)));
        }
        mainProgressBar_->setValue(pctInt);
    } else if (prog.completedBytes > 0) {
        fileSizeValueLabel_->setText(QStringLiteral("Unknown"));
        downloadedValueLabel_->setText(TransferTableModel::FormatBytes(prog.completedBytes));
        mainProgressBar_->setValue(0);
    }

    if (isRebuilding) {
        transferRateValueLabel_->setText(prog.mergeDiskSpeedBps > 0
            ? (TransferTableModel::FormatSpeed(prog.mergeDiskSpeedBps) + QStringLiteral(" (disk write)"))
            : QStringLiteral("Flushing disk buffers..."));
        timeLeftValueLabel_->setText(TransferTableModel::FormatEta(prog.mergeEtaSeconds));
    } else if (state == DownloadState::Downloading || state == DownloadState::Seeding) {
        QString stage = QString::fromStdString(task_->GetStreamStage());
        if (task_->GetProtocol() == Protocol::MediaStream && stage.contains(QStringLiteral("Merging"), Qt::CaseInsensitive)) {
            transferRateValueLabel_->setText(QStringLiteral("Muxing on disk..."));
            timeLeftValueLabel_->setText(QStringLiteral("Finishing..."));
        } else {
            transferRateValueLabel_->setText(TransferTableModel::FormatSpeed(prog.downloadSpeedBytesPerSec));
            timeLeftValueLabel_->setText(TransferTableModel::FormatEta(prog.etaSeconds));
        }
    } else {
        transferRateValueLabel_->setText(QStringLiteral("--"));
        timeLeftValueLabel_->setText(state == DownloadState::Completed ? QStringLiteral("Done") : QStringLiteral("--"));
    }

    QString storageMode = QString::fromStdString(task_->GetStorageMode());
    if (storageMode.isEmpty() || storageMode == QStringLiteral("Auto")) {
        if (task_->GetProtocol() == Protocol::MediaStream) storageMode = QStringLiteral("Stream Muxer (yt-dlp + FFmpeg)");
        else if (task_->GetProtocol() == Protocol::BitTorrent) storageMode = QStringLiteral("BitTorrent Swarm");
        else if (state == DownloadState::Completed) storageMode = QStringLiteral("Direct Storage");
    }
    storageModeLabel_->setText(storageMode);

    if (speedGraph_) {
        if (state == DownloadState::Downloading) {
            speedGraph_->SetStatusLabel(QString());
            speedGraph_->PushSample(prog.downloadSpeedBytesPerSec, prog.uploadSpeedBytesPerSec);
        } else if (isRebuilding) {
            QString diskLbl = prog.mergeDiskSpeedBps > 0
                ? QString("Disk %1/s").arg(TransferTableModel::FormatBytes(prog.mergeDiskSpeedBps))
                : QStringLiteral("Rebuilding...");
            speedGraph_->SetStatusLabel(diskLbl);
        } else if (state == DownloadState::Completed) {
            speedGraph_->SetStatusLabel(QStringLiteral("Finished · 0 B/s"));
        } else if (state == DownloadState::Paused) {
            speedGraph_->SetStatusLabel(QStringLiteral("Paused · 0 B/s"));
        } else if (state == DownloadState::Error) {
            speedGraph_->SetStatusLabel(QStringLiteral("Stopped · Error"));
        } else {
            speedGraph_->SetStatusLabel(QStringLiteral("0 B/s"));
        }
    }

    auto direct = DownloadManager::Instance().GetDirectDownloader();
    std::vector<Segment> segs = direct ? direct->GetSegments(taskId_) : std::vector<Segment>{};

    // Resume capability readout: never stuck on "Checking..." for MediaStream, BitTorrent, or finished HTTP tasks
    QString resumeText;
    QString resumeCol = QStringLiteral("#94A3B8");
    int cap = task_->GetResumeCapable();
    if (task_->GetProtocol() == Protocol::BitTorrent) {
        resumeText = QStringLiteral("Yes (BitTorrent Swarm)");
        resumeCol = QStringLiteral("#34D399");
    } else if (task_->GetProtocol() == Protocol::MediaStream) {
        resumeText = QStringLiteral("Yes (Stream)");
        resumeCol = QStringLiteral("#34D399");
    } else if (cap == 1 || !segs.empty() || !task_->GetETag().empty()) {
        resumeText = QStringLiteral("Yes (Multi-Socket)");
        resumeCol = QStringLiteral("#34D399");
    } else if (cap == 0) {
        resumeText = QStringLiteral("No (Single Stream)");
        resumeCol = QStringLiteral("#FBBF24");
    } else if (state == DownloadState::Completed) {
        resumeText = QStringLiteral("Completed");
        resumeCol = QStringLiteral("#34D399");
    } else {
        resumeText = QStringLiteral("Checking...");
    }
    resumeValueLabel_->setText(resumeText);
    resumeValueLabel_->setStyleSheet(QString("font-size: 12px; font-weight: 600; color: %1; background: transparent; border: none;").arg(resumeCol));

    // Decide what the details pane renders: active HTTP segments vs MediaStream phase card vs Completed summary card
    bool showSegments = (task_->GetProtocol() == Protocol::DirectHttp && !segs.empty() && state != DownloadState::Completed);
    if (segmentBar_) segmentBar_->setVisible(showSegments);
    if (connectionsTable_) connectionsTable_->setVisible(showSegments);
    if (summaryCard_) summaryCard_->setVisible(!showSegments);

    if (showSegments) {
        if (segTitleLabel_) segTitleLabel_->setText(QStringLiteral("Connection Segments & Work-Stealing Map"));
        if (segmentBar_) {
            segmentBar_->SetSegments(prog.totalBytes, segs);
            if (state == DownloadState::Downloading) segmentBar_->StepAnimation();
        }
        if (connectionsTable_) {
            connectionsTable_->setRowCount(static_cast<int>(segs.size()));
            for (int r = 0; r < static_cast<int>(segs.size()); ++r) {
                const auto& s = segs[r];
                auto* idxItem = connectionsTable_->item(r, 0);
                if (!idxItem) {
                    idxItem = new QTableWidgetItem();
                    connectionsTable_->setItem(r, 0, idxItem);
                    connectionsTable_->setItem(r, 1, new QTableWidgetItem());
                    connectionsTable_->setItem(r, 2, new QTableWidgetItem());
                    connectionsTable_->setItem(r, 3, new QTableWidgetItem());
                }
                idxItem->setText(QString::number(s.index + 1));
                connectionsTable_->item(r, 1)->setText(TransferTableModel::FormatBytes(s.Downloaded()));
                connectionsTable_->item(r, 2)->setText(s.isActive ? TransferTableModel::FormatSpeed(s.speedBytesPerSec) : QStringLiteral("--"));
                QString stText = s.isCompleted ? QStringLiteral("Completed")
                               : !s.statusText.empty() ? QString::fromStdString(s.statusText)
                               : (s.isActive ? QStringLiteral("Receiving data...") : QStringLiteral("Queued"));
                connectionsTable_->item(r, 3)->setText(stText);
            }
        }
    } else if (summaryLabel_) {
        if (state == DownloadState::Completed) {
            if (segTitleLabel_) segTitleLabel_->setText(QStringLiteral("Completed Transfer Summary"));
            QString hash = QString::fromStdString(task_->GetSha256Hash());
            QString savedPath = QDir::toNativeSeparators(QString::fromStdString(task_->GetTargetPath()));
            summaryLabel_->setText(
                QString("File:  %1\nSaved to:  %2\nStorage:  %3\nSHA-256:  %4")
                    .arg(fileName, savedPath, storageMode, hash.isEmpty() ? QStringLiteral("Ready to verify from General Info") : hash));
        } else if (isRebuilding) {
            if (segTitleLabel_) segTitleLabel_->setText(QStringLiteral("Disk Merge Pipeline (16 MB Double-Buffered)"));
            summaryLabel_->setText(
                QString("Rebuilding contiguous file safely on disk.\nMerged: %1 of %2  ·  Disk write: %3\nPause and Cancel are temporarily locked to protect file integrity.")
                    .arg(TransferTableModel::FormatBytes(prog.mergeBytesCompleted),
                         TransferTableModel::FormatBytes(prog.mergeBytesTotal),
                         TransferTableModel::FormatSpeed(prog.mergeDiskSpeedBps)));
        } else if (task_->GetProtocol() == Protocol::MediaStream) {
            if (segTitleLabel_) segTitleLabel_->setText(QStringLiteral("Adaptive Media Stream Pipeline"));
            QString stage = QString::fromStdString(task_->GetStreamStage());
            if (stage.isEmpty()) stage = QStringLiteral("Downloading video and audio streams...");
            summaryLabel_->setText(
                QString("Pipeline:  Video Stream  →  Audio Stream  →  FFmpeg MP4 Muxer\nCurrent Stage:  %1\nDestination:  %2")
                    .arg(stage, QDir::toNativeSeparators(QString::fromStdString(task_->GetTargetPath()))));
        } else {
            if (segTitleLabel_) segTitleLabel_->setText(QStringLiteral("Transfer Status"));
            summaryLabel_->setText(QString("Destination: %1").arg(QDir::toNativeSeparators(QString::fromStdString(task_->GetTargetPath()))));
        }
    }

    // Button state management (locks Pause/Cancel during active disk merge; switches Pause -> Open File on Completed)
    if (isRebuilding) {
        pauseResumeButton_->setText(QStringLiteral("  Rebuilding..."));
        pauseResumeButton_->setIcon(IconProvider::SidebarQueued());
        pauseResumeButton_->setEnabled(false);
        pauseResumeButton_->setToolTip(QStringLiteral("Locked while rebuilding the file on disk to prevent corruption"));
        cancelButton_->setText(QStringLiteral("Cancel"));
        cancelButton_->setEnabled(false);
        cancelButton_->setToolTip(QStringLiteral("Locked while rebuilding the file on disk"));
    } else if (state == DownloadState::Paused || state == DownloadState::Error || state == DownloadState::Queued) {
        pauseResumeButton_->setText(QStringLiteral("  Resume"));
        pauseResumeButton_->setIcon(IconProvider::Start());
        pauseResumeButton_->setEnabled(true);
        pauseResumeButton_->setToolTip(QString());
        cancelButton_->setText(QStringLiteral("Cancel"));
        cancelButton_->setEnabled(true);
        cancelButton_->setToolTip(QString());
    } else if (state == DownloadState::Completed) {
        pauseResumeButton_->setText(QStringLiteral("  Open File"));
        pauseResumeButton_->setIcon(IconProvider::Start());
        pauseResumeButton_->setEnabled(true);
        pauseResumeButton_->setToolTip(QStringLiteral("Open the downloaded file"));
        cancelButton_->setText(QStringLiteral("Close"));
        cancelButton_->setEnabled(true);
        cancelButton_->setToolTip(QString());
        mainProgressBar_->setValue(100);
        if (updateTimer_) updateTimer_->stop();
        if (!completionHandled_) {
            completionHandled_ = true;
            ExecuteCompletionActions();
        }
    } else {
        pauseResumeButton_->setText(QStringLiteral("  Pause"));
        pauseResumeButton_->setIcon(IconProvider::Pause());
        pauseResumeButton_->setEnabled(true);
        pauseResumeButton_->setToolTip(QString());
        cancelButton_->setText(QStringLiteral("Cancel"));
        cancelButton_->setEnabled(true);
        cancelButton_->setToolTip(QString());
    }
}

void DownloadProgressDialog::ExecuteCompletionActions() {
    if (!task_) return;
    QString filePath = QDir::fromNativeSeparators(QString::fromStdString(task_->GetTargetPath()));
    QFileInfo fi(filePath);

    if (verifyHashDoneCheck_ && verifyHashDoneCheck_->isChecked() && fi.exists()) {
        std::string targetStd = filePath.toStdString();
        auto tPtr = task_;
        std::thread([tPtr, targetStd]() {
            std::string h = Sha256::ComputeFile(targetStd);
            if (!h.empty()) {
                tPtr->SetSha256Hash(h);
                if (Database::Instance().IsOpen()) Database::Instance().SaveTask(tPtr);
            }
        }).detach();
    }

    if (openFileDoneCheck_ && openFileDoneCheck_->isChecked() && fi.exists()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()));
    } else if (openFolderDoneCheck_ && openFolderDoneCheck_->isChecked()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(fi.dir().absolutePath()));
    }

    if (powerActionCombo_ && powerActionCombo_->currentIndex() > 0) {
        int actionIdx = powerActionCombo_->currentIndex();
        QString actionName = powerActionCombo_->currentText();
        auto res = QMessageBox::question(this, QStringLiteral("Scheduled Power Action"),
            QString("Download finished. Execute '%1' now?").arg(actionName),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (res == QMessageBox::Yes) {
#ifdef _WIN32
            if (actionIdx == 1) QProcess::startDetached(QStringLiteral("rundll32.exe"), {QStringLiteral("powrprof.dll,SetSuspendState"), QStringLiteral("0,1,0")});
            else if (actionIdx == 2) QProcess::startDetached(QStringLiteral("shutdown.exe"), {QStringLiteral("/h")});
            else if (actionIdx == 3) QProcess::startDetached(QStringLiteral("shutdown.exe"), {QStringLiteral("/s"), QStringLiteral("/t"), QStringLiteral("5")});
#endif
        }
    }

    if (closeWindowDoneCheck_ && closeWindowDoneCheck_->isChecked()) {
        accept();
    }
}

void DownloadProgressDialog::OnPreviewPartialClicked() {
    if (!task_) return;
    QString targetPath = QString::fromStdString(task_->GetTargetPath());
    QFileInfo fi(targetPath);
    QString ext = fi.suffix().toLower();

    // Locate the active file or partial file on disk
    QString candidate;
    if (fi.exists() && fi.size() > 0) {
        candidate = fi.absoluteFilePath();
    } else if (QFileInfo::exists(targetPath + QStringLiteral(".dope.part")) &&
               QFileInfo(targetPath + QStringLiteral(".dope.part")).size() > 0) {
        candidate = targetPath + QStringLiteral(".dope.part");
    } else {
        // Check yt-dlp fragmented/stream partial files (e.g., Video.f400.mp4.part)
        QDir dir = fi.dir();
        QString stem = fi.completeBaseName();
        QStringList parts = dir.entryList({stem + QStringLiteral("*.part")}, QDir::Files, QDir::Size);
        if (!parts.isEmpty()) {
            candidate = dir.absoluteFilePath(parts.first());
        } else {
            // Check exFAT segmented seg_0.part
            QString seg0 = dir.absolutePath() + QStringLiteral("/.dope_parts/") +
                           QString::fromStdString(taskId_) + QStringLiteral("/seg_0.part");
            if (QFileInfo::exists(seg0) && QFileInfo(seg0).size() > 0) {
                candidate = seg0;
            }
        }
    }

    if (candidate.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Preview Not Ready Yet"),
            QStringLiteral("No downloaded bytes are on disk yet. Wait a moment for the download to write data first."));
        return;
    }

    static const QStringList kMediaExts = {
        QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("webm"), QStringLiteral("mov"),
        QStringLiteral("avi"), QStringLiteral("flv"), QStringLiteral("ts"), QStringLiteral("m4v"),
        QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("wav"), QStringLiteral("flac"),
        QStringLiteral("ogg"), QStringLiteral("opus"), QStringLiteral("aac")
    };
    const bool isMedia = kMediaExts.contains(ext) || task_->GetProtocol() == Protocol::MediaStream;

    if (fi.exists() && candidate == fi.absoluteFilePath()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(candidate));
        return;
    }

    if (!isMedia) {
        QMessageBox::information(this, QStringLiteral("Partial Preview"),
            QStringLiteral("Only video and audio downloads can be played while partially downloaded.\n"
                           "Archives, installers, and game packages (.zip, .rar, .exe, .pkg) require all bytes before opening.\n\n"
                           "Partial file location:\n%1").arg(QDir::toNativeSeparators(candidate)));
        return;
    }

    // Launch VLC / mpv / MPC-HC / ffplay directly on the .part file so it plays from 0:00 up to current progress without touching resume state!
    QString nativePath = QDir::toNativeSeparators(candidate);
    QStringList playerCandidates = {
        QStringLiteral("C:/Program Files/VideoLAN/VLC/vlc.exe"),
        QStringLiteral("C:/Program Files (x86)/VideoLAN/VLC/vlc.exe"),
        QStringLiteral("C:/Program Files/MPC-HC/mpc-hc64.exe"),
        QStringLiteral("C:/Program Files/mpv/mpv.exe")
    };
    for (const QString& player : playerCandidates) {
        if (QFileInfo::exists(player)) {
            if (QProcess::startDetached(player, {nativePath})) {
                return;
            }
        }
    }
    if (QProcess::startDetached(QStringLiteral("vlc"), {nativePath}) ||
        QProcess::startDetached(QStringLiteral("mpv"), {nativePath}) ||
        QProcess::startDetached(QStringLiteral("ffplay"), {QStringLiteral("-autoexit"), nativePath})) {
        return;
    }

    QDesktopServices::openUrl(QUrl::fromLocalFile(candidate));
}

void DownloadProgressDialog::OnRefreshUrlClicked() {
    if (!task_) return;
    bool ok = false;
    QString currentUrl = QString::fromStdString(task_->GetSourceUrl());
    QString newUrl = QInputDialog::getText(this,
        QStringLiteral("Refresh Download Address"),
        QStringLiteral("Paste a fresh download URL for this file.\nDOPE will keep all already-downloaded segments intact:"),
        QLineEdit::Normal, currentUrl, &ok).trimmed();
    if (ok && !newUrl.isEmpty() && newUrl != currentUrl) {
        DownloadManager::Instance().RefreshTaskUrl(taskId_, newUrl.toStdString());
        rawUrl_ = newUrl;
        UpdateElidedUrl();
    }
}

void DownloadProgressDialog::OnPauseResumeClicked() {
    if (!task_) return;
    auto state = task_->GetState();
    if (state == DownloadState::Checking && task_->GetProtocol() == Protocol::DirectHttp) {
        return; // Protect active disk merge
    }
    if (state == DownloadState::Completed) {
        QFileInfo fi(QString::fromStdString(task_->GetTargetPath()));
        if (fi.exists()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()));
        }
        return;
    }
    if (state == DownloadState::Paused || state == DownloadState::Error || state == DownloadState::Queued) {
        DownloadManager::Instance().ResumeTask(taskId_);
    } else {
        DownloadManager::Instance().PauseTask(taskId_);
    }
}

void DownloadProgressDialog::OnCancelClicked() {
    if (task_) {
        auto st = task_->GetState();
        if (st == DownloadState::Checking && task_->GetProtocol() == Protocol::DirectHttp) {
            QMessageBox::information(this, QStringLiteral("Rebuild in Progress"),
                QStringLiteral("This file is currently being rebuilt on disk. Wait for the merge to finish to avoid corrupting the file."));
            return;
        }
        if (st != DownloadState::Completed) {
            DownloadManager::Instance().PauseTask(taskId_);
        }
    }
    accept();
}

void DownloadProgressDialog::OnToggleDetails() {
    detailsVisible_ = !detailsVisible_;
    detailsContainer_->setVisible(detailsVisible_);
    detailsButton_->setText(detailsVisible_ ? QStringLiteral("Hide details") : QStringLiteral("Show details"));
}

void DownloadProgressDialog::OnMinimizeToTrayClicked() {
    emit MinimizeToTrayRequested(taskId_);
    hide();
}

void DownloadProgressDialog::closeEvent(QCloseEvent* event) {
    // IDM-style behavior: clicking X closes/hides the progress window while keeping active downloads running in background!
    if (task_) {
        auto st = task_->GetState();
        if (st == DownloadState::Downloading || st == DownloadState::Connecting ||
            st == DownloadState::Checking || st == DownloadState::FetchingMetadata ||
            st == DownloadState::Seeding) {
            emit MinimizeToTrayRequested(taskId_);
            hide();
            event->ignore();
            return;
        }
    }
    QDialog::closeEvent(event);
}

void DownloadProgressDialog::changeEvent(QEvent* event) {
    if (event->type() == QEvent::WindowStateChange) {
        if (isMinimized() && Config::Instance().GetBool("ui.minimize_progress_to_tray", true)) {
            QTimer::singleShot(0, this, [this]() {
                emit MinimizeToTrayRequested(taskId_);
                hide();
            });
        }
    }
    QDialog::changeEvent(event);
}

} // namespace dope::ui
