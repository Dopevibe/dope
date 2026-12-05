#include "MainWindow.hpp"
#include "DopeTheme.hpp"
#include "IconProvider.hpp"
#include "SegmentDelegate.hpp"
#include "Win32Chrome.hpp"
#include "dialogs/AddUrlDialog.hpp"
#include "dialogs/AddTorrentDialog.hpp"
#include "dialogs/SettingsDialog.hpp"
#include "dialogs/MediaSelectionDialog.hpp"
#include "dialogs/DownloadProgressDialog.hpp"
#include "dialogs/DownloadConfirmDialog.hpp"
#include "dialogs/DownloadCompleteDialog.hpp"
#include "dialogs/DeleteConfirmDialog.hpp"
#include "dialogs/AboutDialog.hpp"
#include "ipc/NamedPipeBridge.hpp"
#include "torrent/TorrentEngine.hpp"
#include "common/Config.hpp"
#include "common/Version.hpp"
#include "common/Sha256.hpp"
#include "common/UpdateChecker.hpp"
#include "core/DownloadManager.hpp"
#include "common/EventBus.hpp"
#include "common/Logger.hpp"
#include "db/Database.hpp"

#include <QToolBar>
#include <QMenuBar>
#include <QToolButton>
#include <QApplication>
#include <QAction>
#include <QDateTime>
#include <QSplitter>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFrame>
#include <QScrollArea>
#include <QHeaderView>
#include <QStatusBar>
#include <QMessageBox>
#include <QInputDialog>
#include <QFileDialog>
#include <QDesktopServices>
#include <QUrl>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QFileInfo>
#include <QDir>
#include <QClipboard>
#include <QProcess>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QShortcut>
#include <QPainter>
#include <QFontMetrics>
#include <QMap>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QSaveFile>
#include <thread>
#include <functional>
#include <QPointer>

namespace dope::ui {

namespace {

// Custom backdrop-painted container for the General Info inspector panel (subtle misty matte obsidian art)
class BackdropPanelWidget : public QWidget {
public:
    explicit BackdropPanelWidget(const QString& resourcePath, QWidget* parent = nullptr)
        : QWidget(parent) {
        bg_.load(resourcePath);
    }
    void SetDarkMode(bool dark) {
        dark_ = dark;
        update();
    }
protected:
    void paintEvent(QPaintEvent* event) override {
        if (dark_ && !bg_.isNull()) {
            QPainter p(this);
            PaintObsidianBackdrop(p, rect(), bg_, 0.42);
        } else {
            QWidget::paintEvent(event);
        }
    }
private:
    QPixmap bg_;
    bool dark_{true};
};

QString ResolveCategoryFolder(const QString& baseDir, const QString& fileName, bool isMediaStream) {
    QString ext = QFileInfo(fileName).suffix().toLower();
    QString subfolder;

    if (isMediaStream || ext == "mp4" || ext == "mkv" || ext == "webm" || ext == "avi" || ext == "flv" || ext == "mov" || ext == "wmv" || ext == "m4v") {
        subfolder = "Video";
    } else if (ext == "mp3" || ext == "wav" || ext == "m4a" || ext == "aac" || ext == "flac" || ext == "opus" || ext == "ogg") {
        subfolder = "Music";
    } else if (ext == "exe" || ext == "msi" || ext == "apk" || ext == "apks" || ext == "bat" || ext == "cmd") {
        subfolder = "Programs";
    } else if (ext == "pkg" || ext == "zip" || ext == "rar" || ext == "7z" || ext == "tar" || ext == "gz" || ext == "iso" || ext == "torrent") {
        subfolder = "Games & Archives";
    } else if (ext == "pdf" || ext == "doc" || ext == "docx" || ext == "xls" || ext == "xlsx" || ext == "ppt" || ext == "pptx" || ext == "txt") {
        subfolder = "Documents";
    }

    if (!subfolder.isEmpty()) {
        QString custom = QString::fromStdString(Config::Instance().GetString(("downloads.cat_dir." + subfolder).toStdString(), ""));
        QString catPath = custom.isEmpty() ? (baseDir + "/" + subfolder) : QDir::fromNativeSeparators(custom);
        QDir().mkpath(catPath);
        return catPath;
    }
    QDir().mkpath(baseDir);
    return baseDir;
}

QString FormatDurationHMS(int64_t sec) {
    if (sec <= 0) return QStringLiteral("0s");
    int64_t d = sec / 86400;
    int64_t h = (sec % 86400) / 3600;
    int64_t m = (sec % 3600) / 60;
    int64_t s = sec % 60;
    if (d > 0) return QString("%1d %2h").arg(d).arg(h);
    if (h > 0) return QString("%1h %2m").arg(h).arg(m);
    if (m > 0) return QString("%1m %2s").arg(m).arg(s);
    return QString("%1s").arg(s);
}

QString PriorityToLabel(int prio) {
    if (prio <= 0) return QStringLiteral("Do not download");
    if (prio >= 7) return QStringLiteral("Maximum");
    if (prio >= 5) return QStringLiteral("High");
    return QStringLiteral("Normal");
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("DOPE Download Manager"));
    resize(1240, 780);
    setMinimumSize(980, 640);
    setAcceptDrops(true);
    setWindowIcon(IconProvider::AppLogo());

    SetupUi();
    ApplyTheme(QString::fromStdString(Config::Instance().GetString("ui.theme", "obsidian")));
    SetupSystemTray();
    SetupBrowserBridge();
    WireEngineEvents();
    RefreshTasksFromDatabase();

    // Silent 24h-throttled GitHub Release check on launch (same single-handed update model as IDM)
    QTimer::singleShot(4000, this, [this]() {
        if (!Config::Instance().GetBool("updates.auto_check", true)) return;
        qint64 nowSec = QDateTime::currentSecsSinceEpoch();
        qint64 lastSec = Config::Instance().GetInt("updates.last_checked_ts", 0);
        if (lastSec > 0 && (nowSec - lastSec) < 86400) return;
        CheckForUpdatesAsync(false);
    });
}

MainWindow::~MainWindow() {
    if (inspectorTimer_) inspectorTimer_->stop();
    for (auto& dlg : activeProgressDialogs_) {
        if (dlg) dlg->close();
    }
}

void MainWindow::ApplyTheme(const QString& themeName) {
    bool dark = DopeTheme::IsDarkTheme(themeName);
    IconProvider::SetDarkMode(dark);
    QString qss = DopeTheme::GetStylesheet(themeName);
    if (qApp) {
        qApp->setStyleSheet(qss);
    } else {
        setStyleSheet(qss);
    }
    ApplyNativeTitleBarTheme(this, dark);
    if (segmentDelegate_) segmentDelegate_->SetDarkMode(dark);
    if (inspectorSpeedGraph_) inspectorSpeedGraph_->SetDarkMode(dark);
    if (inspectorSegmentMap_) inspectorSegmentMap_->SetDarkMode(dark);
    if (emptyIllustrationLabel_) emptyIllustrationLabel_->setPixmap(IconProvider::EmptyStateIllustration(dark));
    if (auto* bp = dynamic_cast<BackdropPanelWidget*>(generalPanelWidget_)) {
        bp->SetDarkMode(dark);
    }
    RefreshThemeIcons();
    if (tableModel_) tableModel_->RefreshAllIcons();
    if (tableView_) tableView_->viewport()->update();
    UpdateStorageHealthCard();
}

void MainWindow::RefreshThemeIcons() {
    if (tbAddUrlBtn_)   tbAddUrlBtn_->setIcon(IconProvider::AddUrl());
    if (tbTorrentBtn_)  tbTorrentBtn_->setIcon(IconProvider::AddTorrent());
    if (tbStartBtn_)    tbStartBtn_->setIcon(IconProvider::Start());
    if (tbPauseBtn_)    tbPauseBtn_->setIcon(IconProvider::Pause());
    if (tbStopBtn_)     tbStopBtn_->setIcon(IconProvider::Stop());
    if (tbRemoveBtn_)   tbRemoveBtn_->setIcon(IconProvider::Remove());
    if (speedLimitBtn_) speedLimitBtn_->setIcon(IconProvider::SpeedLimit());
    if (tbSettingsBtn_) tbSettingsBtn_->setIcon(IconProvider::Settings());
    if (emptyAddUrlBtn_) emptyAddUrlBtn_->setIcon(IconProvider::AddUrl());
    if (emptyAddTorBtn_) emptyAddTorBtn_->setIcon(IconProvider::AddTorrent());
    if (genOpenFolderBtn_) genOpenFolderBtn_->setIcon(IconProvider::Folder());
    if (verifyHashBtn_) verifyHashBtn_->setIcon(IconProvider::Shield());

    if (sidebarList_) {
        for (int i = 0; i < sidebarList_->count(); ++i) {
            auto* item = sidebarList_->item(i);
            if (!item) continue;
            QString key = item->data(Qt::UserRole).toString();
            if (key == QStringLiteral("All Downloads"))      item->setIcon(IconProvider::SidebarAll());
            else if (key == QStringLiteral("Downloading"))   item->setIcon(IconProvider::SidebarDownloading());
            else if (key == QStringLiteral("Queued"))        item->setIcon(IconProvider::SidebarQueued());
            else if (key == QStringLiteral("Completed"))     item->setIcon(IconProvider::SidebarCompleted());
            else if (key == QStringLiteral("Paused"))        item->setIcon(IconProvider::SidebarPaused());
            else if (key == QStringLiteral("Failed"))        item->setIcon(IconProvider::SidebarFailed());
            else if (key == QStringLiteral("Active Torrents")) item->setIcon(IconProvider::AddTorrent());
            else if (key == QStringLiteral("Seeding"))       item->setIcon(IconProvider::SidebarSeeding());
            else if (key == QStringLiteral("Paused Torrents")) item->setIcon(IconProvider::SidebarPaused());
            else if (key == QStringLiteral("Video"))         item->setIcon(IconProvider::SidebarVideo());
            else if (key == QStringLiteral("Games & Archives")) item->setIcon(IconProvider::SidebarArchive());
            else if (key == QStringLiteral("Programs"))      item->setIcon(IconProvider::SidebarProgram());
            else if (key == QStringLiteral("Audio"))         item->setIcon(IconProvider::SidebarAudio());
            else if (key == QStringLiteral("Documents"))     item->setIcon(IconProvider::SidebarDocs());
        }
    }
}

void MainWindow::SetupUi() {
    SetupMenuBar();
    SetupToolBar();

    auto* mainSplitter = new QSplitter(Qt::Horizontal, this);
    mainSplitter->setHandleWidth(1);

    SetupSidebar();
    mainSplitter->addWidget(sidebarContainer_);

    auto* rightSplitter = new QSplitter(Qt::Vertical, mainSplitter);
    rightSplitter->setHandleWidth(1);

    SetupDownloadTable();
    SetupInspectorPanel();

    rightSplitter->addWidget(tableStack_);
    rightSplitter->addWidget(inspectorTabs_);
    rightSplitter->setStretchFactor(0, 3);
    rightSplitter->setStretchFactor(1, 2);
    rightSplitter->setSizes({420, 260});

    mainSplitter->addWidget(rightSplitter);
    mainSplitter->setStretchFactor(0, 0);
    mainSplitter->setStretchFactor(1, 1);
    mainSplitter->setSizes({235, 1005});

    setCentralWidget(mainSplitter);
    SetupStatusBar();

    new QShortcut(QKeySequence::Delete, tableView_, this, &MainWindow::OnDeleteClicked);
    new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Delete), tableView_, this, &MainWindow::OnDeleteWithFilesClicked);
    new QShortcut(QKeySequence::Find, this, [this]() {
        if (searchEdit_) {
            searchEdit_->setFocus();
            searchEdit_->selectAll();
        }
    });
}

void MainWindow::SetupMenuBar() {
    auto* tasksMenu = menuBar()->addMenu(QStringLiteral("&Tasks"));
    tasksMenu->addAction(IconProvider::AddUrl(), QStringLiteral("Add Download URL..."), QKeySequence::New, this, SLOT(OnAddUrlClicked()));
    tasksMenu->addAction(IconProvider::AddTorrent(), QStringLiteral("Add Torrent / Magnet..."), QKeySequence::Open, this, SLOT(OnAddTorrentClicked()));
    tasksMenu->addSeparator();
    tasksMenu->addAction(IconProvider::Start(), QStringLiteral("Resume All"), this, []() { DownloadManager::Instance().ResumeAllTasks(); });
    tasksMenu->addAction(IconProvider::Pause(), QStringLiteral("Pause All"), this, []() { DownloadManager::Instance().PauseAllTasks(); });
    tasksMenu->addSeparator();
    tasksMenu->addAction(QStringLiteral("Minimize to Tray"), this, [this]() { hide(); });
    tasksMenu->addAction(QStringLiteral("Exit DOPE"), this, [this]() {
        isQuitting_ = true;
        if (trayIcon_) trayIcon_->hide();
        if (activeDownloadsTrayIcon_) activeDownloadsTrayIcon_->hide();
        close();
        qApp->quit();
    });

    auto* dlMenu = menuBar()->addMenu(QStringLiteral("&Downloads"));
    dlMenu->addAction(IconProvider::Start(), QStringLiteral("Start / Resume"), this, SLOT(OnStartClicked()));
    dlMenu->addAction(IconProvider::Pause(), QStringLiteral("Pause"), this, SLOT(OnPauseClicked()));
    dlMenu->addAction(IconProvider::Stop(), QStringLiteral("Stop"), this, SLOT(OnStopClicked()));
    dlMenu->addSeparator();
    dlMenu->addAction(IconProvider::Refresh(), QStringLiteral("Refresh Download Address..."), this, SLOT(OnRefreshUrlClicked()));
    dlMenu->addAction(IconProvider::Shield(), QStringLiteral("Verify SHA-256 Checksum"), this, SLOT(OnVerifyHashClicked()));
    dlMenu->addSeparator();
    dlMenu->addAction(IconProvider::Remove(), QStringLiteral("Remove... (Del)"), this, SLOT(OnDeleteClicked()));
    dlMenu->addAction(QStringLiteral("Remove All Completed"), this, SLOT(OnRemoveCompletedClicked()));
    dlMenu->addAction(QStringLiteral("Remove All Failed"), this, SLOT(OnRemoveFailedClicked()));

    auto* viewMenu = menuBar()->addMenu(QStringLiteral("&View"));
    viewMenu->addAction(QStringLiteral("Toggle Inspector Panel"), this, [this]() {
        if (inspectorTabs_) inspectorTabs_->setVisible(!inspectorTabs_->isVisible());
    });
    viewMenu->addAction(QStringLiteral("Theme: Obsidian Studio (Dark)"), this, [this]() {
        Config::Instance().SetString("ui.theme", "obsidian");
        if (Database::Instance().IsOpen()) Database::Instance().SetConfigValue("ui.theme", "obsidian");
        ApplyTheme(QStringLiteral("obsidian"));
    });
    viewMenu->addAction(QStringLiteral("Theme: Warm Paper (Light)"), this, [this]() {
        Config::Instance().SetString("ui.theme", "paper");
        if (Database::Instance().IsOpen()) Database::Instance().SetConfigValue("ui.theme", "paper");
        ApplyTheme(QStringLiteral("paper"));
    });

    auto* helpMenu = menuBar()->addMenu(QStringLiteral("&Help"));
    helpMenu->addAction(IconProvider::Folder(), QStringLiteral("Open Logs Folder"), this, []() {
        QString logDir = QString::fromStdString(Config::Instance().GetString("app.data_dir")) + "/logs";
        QDesktopServices::openUrl(QUrl::fromLocalFile(logDir));
    });
    helpMenu->addAction(IconProvider::Settings(), QStringLiteral("Settings && Browser Integration..."), this, SLOT(OnSettingsClicked()));
    helpMenu->addAction(IconProvider::Refresh(), QStringLiteral("Check for Updates..."), this, SLOT(OnCheckForUpdatesClicked()));
    helpMenu->addAction(QStringLiteral("Report a Bug / Issue..."), this, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/Dopevibe/dope/issues/new/choose")));
    });
    helpMenu->addSeparator();
    helpMenu->addAction(IconProvider::AboutInfo(), QStringLiteral("About DOPE Download Manager..."), this, SLOT(OnAboutClicked()));
}

void MainWindow::SetupToolBar() {
    auto* tb = addToolBar(QStringLiteral("Main Toolbar"));
    tb->setMovable(false);
    tb->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tb->setIconSize(QSize(18, 18));

    auto addTbBtn = [&](const QIcon& icon, const QString& text, const char* slot, const QString& objName = QString()) -> QToolButton* {
        auto* btn = new QToolButton(tb);
        btn->setIcon(icon);
        btn->setText(QStringLiteral("  ") + text);
        btn->setIconSize(QSize(18, 18));
        btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        if (!objName.isEmpty()) btn->setObjectName(objName);
        connect(btn, SIGNAL(clicked()), this, slot);
        tb->addWidget(btn);
        return btn;
    };

    tbAddUrlBtn_  = addTbBtn(IconProvider::AddUrl(), QStringLiteral("Add URL"), SLOT(OnAddUrlClicked()), QStringLiteral("primaryToolButton"));
    tbTorrentBtn_ = addTbBtn(IconProvider::AddTorrent(), QStringLiteral("Torrent"), SLOT(OnAddTorrentClicked()));
    tb->addSeparator();
    tbStartBtn_   = addTbBtn(IconProvider::Start(), QStringLiteral("Start"), SLOT(OnStartClicked()));
    tbPauseBtn_   = addTbBtn(IconProvider::Pause(), QStringLiteral("Pause"), SLOT(OnPauseClicked()));
    tbStopBtn_    = addTbBtn(IconProvider::Stop(), QStringLiteral("Stop"), SLOT(OnStopClicked()));

    // Unified Remove button (opens smart qBittorrent-style dialog with lockable disk-delete checkbox; menu only for bulk cleanup)
    tbRemoveBtn_ = new QToolButton(tb);
    tbRemoveBtn_->setIcon(IconProvider::Remove());
    tbRemoveBtn_->setIconSize(QSize(18, 18));
    tbRemoveBtn_->setText(QStringLiteral("  Remove"));
    tbRemoveBtn_->setObjectName(QStringLiteral("dangerToolButton"));
    tbRemoveBtn_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tbRemoveBtn_->setPopupMode(QToolButton::MenuButtonPopup);
    connect(tbRemoveBtn_, &QToolButton::clicked, this, &MainWindow::OnDeleteClicked);

    auto* removeMenu = new QMenu(tbRemoveBtn_);
    removeMenu->addAction(IconProvider::Remove(), QStringLiteral("Remove Selected... (Del)"), this, SLOT(OnDeleteClicked()));
    removeMenu->addSeparator();
    removeMenu->addAction(QStringLiteral("Remove All Completed"), this, SLOT(OnRemoveCompletedClicked()));
    removeMenu->addAction(QStringLiteral("Remove All Failed"), this, SLOT(OnRemoveFailedClicked()));
    tbRemoveBtn_->setMenu(removeMenu);
    tb->addWidget(tbRemoveBtn_);

    tb->addSeparator();

    // Speed Limiter dropdown
    speedLimitBtn_ = new QToolButton(tb);
    speedLimitBtn_->setIcon(IconProvider::SpeedLimit());
    speedLimitBtn_->setIconSize(QSize(18, 18));
    speedLimitBtn_->setText(QStringLiteral("  Speed: Max"));
    speedLimitBtn_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    speedLimitBtn_->setPopupMode(QToolButton::InstantPopup);
    auto* speedMenu = new QMenu(speedLimitBtn_);
    auto addSpeedOpt = [&](const QString& label, uint64_t bps) {
        speedMenu->addAction(label, this, [this, bps, label]() {
            DownloadManager::Instance().SetGlobalSpeedLimit(bps, 0);
            speedLimitBtn_->setText(bps == 0 ? QStringLiteral("  Speed: Max") : QString("  Limit: %1").arg(label));
            UpdateStatusBarSummary();
        });
    };
    addSpeedOpt(QStringLiteral("Unlimited"), 0);
    addSpeedOpt(QStringLiteral("1 MB/s"), 1ULL * 1024 * 1024);
    addSpeedOpt(QStringLiteral("5 MB/s"), 5ULL * 1024 * 1024);
    addSpeedOpt(QStringLiteral("10 MB/s"), 10ULL * 1024 * 1024);
    addSpeedOpt(QStringLiteral("25 MB/s"), 25ULL * 1024 * 1024);
    addSpeedOpt(QStringLiteral("50 MB/s"), 50ULL * 1024 * 1024);
    speedLimitBtn_->setMenu(speedMenu);
    tb->addWidget(speedLimitBtn_);

    tbSettingsBtn_ = addTbBtn(IconProvider::Settings(), QStringLiteral("Settings"), SLOT(OnSettingsClicked()));

    auto* spacer = new QWidget(tb);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);

    searchEdit_ = new QLineEdit(tb);
    searchEdit_->setPlaceholderText(QStringLiteral("Filter... (Ctrl+F)"));
    searchEdit_->setFixedWidth(164);
    searchEdit_->setClearButtonEnabled(true);
    connect(searchEdit_, &QLineEdit::textChanged, this, &MainWindow::OnSearchTextChanged);
    tb->addWidget(searchEdit_);
}

void MainWindow::SetupSidebar() {
    sidebarContainer_ = new QWidget(this);
    sidebarContainer_->setMinimumWidth(220);
    sidebarContainer_->setMaximumWidth(280);

    auto* sideLayout = new QVBoxLayout(sidebarContainer_);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(0);

    // Brand header with Sly Anime Globe logo
    auto* brandWidget = new QWidget(sidebarContainer_);
    auto* brandRow = new QHBoxLayout(brandWidget);
    brandRow->setContentsMargins(14, 12, 12, 10);
    brandRow->setSpacing(12);

    auto* logoLbl = new QLabel(brandWidget);
    logoLbl->setPixmap(QPixmap(QStringLiteral(":/logo.png")).scaled(28, 28, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    brandRow->addWidget(logoLbl);

    auto* nameLbl = new QLabel(QStringLiteral("DOPE"), brandWidget);
    nameLbl->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 800; letter-spacing: 0.7px;"));
    brandRow->addWidget(nameLbl);
    brandRow->addStretch();
    sideLayout->addWidget(brandWidget);

    sidebarList_ = new QListWidget(sidebarContainer_);
    sidebarList_->setObjectName(QStringLiteral("sidebarList"));
    sidebarList_->setIconSize(QSize(18, 18));

    auto addSectionHeader = [&](const QString& title) {
        auto* item = new QListWidgetItem(title, sidebarList_);
        item->setFlags(Qt::NoItemFlags);
        QFont f = item->font();
        f.setPointSize(9);
        f.setWeight(QFont::Bold);
        item->setFont(f);
        item->setForeground(QColor(115, 125, 140));
        item->setSizeHint(QSize(0, 26));
    };

    auto addNavItem = [&](const QString& key, const QIcon& icon) {
        auto* item = new QListWidgetItem(icon, key, sidebarList_);
        item->setData(Qt::UserRole, key);
        item->setSizeHint(QSize(0, 32));
        return item;
    };

    addSectionHeader(QStringLiteral("TRANSFERS"));
    auto* allItem = addNavItem(QStringLiteral("All Downloads"), IconProvider::SidebarAll());
    addNavItem(QStringLiteral("Downloading"), IconProvider::SidebarDownloading());
    addNavItem(QStringLiteral("Queued"), IconProvider::SidebarQueued());
    addNavItem(QStringLiteral("Completed"), IconProvider::SidebarCompleted());
    addNavItem(QStringLiteral("Paused"), IconProvider::SidebarPaused());
    addNavItem(QStringLiteral("Failed"), IconProvider::SidebarFailed());

    addSectionHeader(QStringLiteral("TORRENTS"));
    addNavItem(QStringLiteral("Active Torrents"), IconProvider::AddTorrent());
    addNavItem(QStringLiteral("Seeding"), IconProvider::SidebarSeeding());
    addNavItem(QStringLiteral("Paused Torrents"), IconProvider::SidebarPaused());

    addSectionHeader(QStringLiteral("CATEGORIES"));
    addNavItem(QStringLiteral("Video"), IconProvider::SidebarVideo());
    addNavItem(QStringLiteral("Games & Archives"), IconProvider::SidebarArchive());
    addNavItem(QStringLiteral("Programs"), IconProvider::SidebarProgram());
    addNavItem(QStringLiteral("Audio"), IconProvider::SidebarAudio());
    addNavItem(QStringLiteral("Documents"), IconProvider::SidebarDocs());

    sidebarList_->setCurrentItem(allItem);
    connect(sidebarList_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* cur, QListWidgetItem*) {
        OnSidebarItemSelected(cur);
    });
    sideLayout->addWidget(sidebarList_, 1);

    // Real-time Live Storage Panel (per-drive cards, zero bar/label overlap)
    auto* storageWrapper = new QFrame(sidebarContainer_);
    storageWrapper->setStyleSheet(QStringLiteral("QFrame { border-top: 1px solid #222832; background: transparent; }"));
    auto* stOuter = new QVBoxLayout(storageWrapper);
    stOuter->setContentsMargins(10, 9, 10, 10);
    stOuter->setSpacing(6);

    auto* stHdrRow = new QHBoxLayout();
    auto* stHdr = new QLabel(QStringLiteral("STORAGE"), storageWrapper);
    stHdr->setStyleSheet(QStringLiteral("font-size: 10px; font-weight: 700; color: #7C8594; letter-spacing: 0.6px; border: none;"));
    auto* stLiveDot = new QLabel(QStringLiteral("LIVE"), storageWrapper);
    stLiveDot->setStyleSheet(QStringLiteral("font-size: 9px; font-weight: 700; color: #34D399; background: rgba(16,185,129,0.14); border: 1px solid rgba(16,185,129,0.3); border-radius: 3px; padding: 0px 5px;"));
    stHdrRow->addWidget(stHdr);
    stHdrRow->addStretch();
    stHdrRow->addWidget(stLiveDot);
    stOuter->addLayout(stHdrRow);

    storageDrivesHost_ = new QWidget(storageWrapper);
    storageDrivesLayout_ = new QVBoxLayout(storageDrivesHost_);
    storageDrivesLayout_->setContentsMargins(0, 0, 0, 0);
    storageDrivesLayout_->setSpacing(6);
    stOuter->addWidget(storageDrivesHost_);

    sideLayout->addWidget(storageWrapper);

    UpdateStorageHealthCard();
}

void MainWindow::SetupDownloadTable() {
    tableModel_ = new TransferTableModel(this);
    proxyModel_ = new TransferFilterProxyModel(this);
    proxyModel_->setSourceModel(tableModel_);

    tableView_ = new QTableView(this);
    tableView_->setModel(proxyModel_);
    tableView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableView_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tableView_->setAlternatingRowColors(true);
    tableView_->setShowGrid(false);
    tableView_->verticalHeader()->setVisible(false);
    tableView_->verticalHeader()->setDefaultSectionSize(34);
    tableView_->setSortingEnabled(true);
    tableView_->setContextMenuPolicy(Qt::CustomContextMenu);
    tableView_->setIconSize(QSize(20, 20));

    segmentDelegate_ = new SegmentDelegate(this);
    tableView_->setItemDelegateForColumn(TransferTableModel::ColProgress, segmentDelegate_);
    tableView_->setItemDelegateForColumn(TransferTableModel::ColStatus, segmentDelegate_);

    auto* hdr = tableView_->horizontalHeader();
    hdr->setStretchLastSection(true);
    hdr->setMinimumSectionSize(56);
    hdr->resizeSection(TransferTableModel::ColName, 224);
    hdr->resizeSection(TransferTableModel::ColSize, 88);
    hdr->resizeSection(TransferTableModel::ColProgress, 146);
    hdr->resizeSection(TransferTableModel::ColStatus, 130);
    hdr->resizeSection(TransferTableModel::ColDownSpeed, 94);
    hdr->resizeSection(TransferTableModel::ColUpSpeed, 88);
    hdr->resizeSection(TransferTableModel::ColEta, 60);
    hdr->resizeSection(TransferTableModel::ColConnections, 108);

    connect(tableView_->selectionModel(), &QItemSelectionModel::selectionChanged, this, &MainWindow::OnTableSelectionChanged);
    connect(tableView_, &QTableView::customContextMenuRequested, this, &MainWindow::OnTableCustomContextMenu);
    connect(tableView_, &QTableView::doubleClicked, this, [this](const QModelIndex& proxyIdx) {
        if (!proxyIdx.isValid()) return;
        QModelIndex srcIdx = proxyModel_->mapToSource(proxyIdx);
        auto task = tableModel_->GetTaskAt(srcIdx.row());
        if (!task) return;
        if (task->GetState() == DownloadState::Completed) {
            OpenDownloadedFile(task);
        } else {
            ShowProgressDialog(task->GetId());
        }
    });

    // Empty State Widget
    emptyStateWidget_ = new QWidget(this);
    auto* emptyLayout = new QVBoxLayout(emptyStateWidget_);
    emptyLayout->setAlignment(Qt::AlignCenter);
    emptyLayout->setSpacing(10);

    emptyIllustrationLabel_ = new QLabel(emptyStateWidget_);
    emptyIllustrationLabel_->setAlignment(Qt::AlignCenter);
    emptyIllustrationLabel_->setPixmap(IconProvider::EmptyStateIllustration(true));
    emptyLayout->addWidget(emptyIllustrationLabel_);

    auto* emptyTitle = new QLabel(QStringLiteral("No transfers in this view"), emptyStateWidget_);
    emptyTitle->setAlignment(Qt::AlignCenter);
    emptyTitle->setStyleSheet(QStringLiteral("font-size: 14.5px; font-weight: 700;"));
    emptyLayout->addWidget(emptyTitle);

    auto* emptySub = new QLabel(QStringLiteral("Add a URL, drop a .torrent or magnet link, or start a download in your browser."), emptyStateWidget_);
    emptySub->setAlignment(Qt::AlignCenter);
    emptySub->setStyleSheet(QStringLiteral("font-size: 12px; color: #8E96A4;"));
    emptyLayout->addWidget(emptySub);

    auto* emptyBtns = new QHBoxLayout();
    emptyBtns->setAlignment(Qt::AlignCenter);
    emptyBtns->setSpacing(8);
    emptyAddUrlBtn_ = new QPushButton(IconProvider::AddUrl(), QStringLiteral("  Add URL"), emptyStateWidget_);
    emptyAddUrlBtn_->setIconSize(QSize(16, 16));
    emptyAddUrlBtn_->setObjectName(QStringLiteral("primaryButton"));
    connect(emptyAddUrlBtn_, &QPushButton::clicked, this, &MainWindow::OnAddUrlClicked);
    emptyAddTorBtn_ = new QPushButton(IconProvider::AddTorrent(), QStringLiteral("  Add Torrent"), emptyStateWidget_);
    emptyAddTorBtn_->setIconSize(QSize(16, 16));
    connect(emptyAddTorBtn_, &QPushButton::clicked, this, &MainWindow::OnAddTorrentClicked);
    emptyBtns->addWidget(emptyAddUrlBtn_);
    emptyBtns->addWidget(emptyAddTorBtn_);
    emptyLayout->addLayout(emptyBtns);

    tableStack_ = new QStackedWidget(this);
    tableStack_->addWidget(tableView_);
    tableStack_->addWidget(emptyStateWidget_);
}

void MainWindow::SetupInspectorPanel() {
    inspectorTabs_ = new QTabWidget(this);

    // =========================================================================
    // Tab 1: General Info (Studio Telemetry Cards + Subtle Matte Obsidian Backdrop)
    // =========================================================================
    auto* genBackdrop = new BackdropPanelWidget(QStringLiteral(":/art/bg_general.jpg"), this);
    generalPanelWidget_ = genBackdrop;

    auto* genScroll = new QScrollArea(this);
    genScroll->setWidgetResizable(true);
    genScroll->setFrameShape(QFrame::NoFrame);
    genScroll->setWidget(genBackdrop);

    auto* genRoot = new QVBoxLayout(genBackdrop);
    genRoot->setContentsMargins(14, 12, 14, 12);
    genRoot->setSpacing(10);

    // Top Hero Strip
    auto* heroCard = new QFrame(genBackdrop);
    heroCard->setObjectName(QStringLiteral("genCard"));
    auto* heroRow = new QHBoxLayout(heroCard);
    heroRow->setContentsMargins(12, 9, 12, 9);
    heroRow->setSpacing(10);

    genFileIconLabel_ = new QLabel(heroCard);
    genFileIconLabel_->setFixedSize(32, 32);
    genFileIconLabel_->setAlignment(Qt::AlignCenter);
    genFileIconLabel_->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    genFileIconLabel_->setPixmap(IconProvider::AppLogo().pixmap(28, 28));
    heroRow->addWidget(genFileIconLabel_);

    genTitleLabel_ = new QLabel(QStringLiteral("Select a download or torrent to view details"), heroCard);
    genTitleLabel_->setObjectName(QStringLiteral("genHeroTitle"));
    heroRow->addWidget(genTitleLabel_, 1);

    genStorageBadge_ = new QLabel(QStringLiteral("--"), heroCard);
    genStorageBadge_->setStyleSheet(QStringLiteral("font-size: 11px; font-weight: 600; color: #CBD5E1; background: rgba(30, 41, 59, 200); border: 1px solid #334155; border-radius: 5px; padding: 3px 8px;"));
    genStorageBadge_->setVisible(false);
    heroRow->addWidget(genStorageBadge_);

    genStatusBadge_ = new QLabel(QStringLiteral("Idle"), heroCard);
    genStatusBadge_->setStyleSheet(QStringLiteral("font-size: 11px; font-weight: 700; color: #34D399; background: rgba(13, 130, 98, 55); border: 1px solid rgba(16, 185, 129, 120); border-radius: 5px; padding: 3px 9px;"));
    genStatusBadge_->setVisible(false);
    heroRow->addWidget(genStatusBadge_);

    genOpenFolderBtn_ = new QPushButton(IconProvider::Folder(), QStringLiteral("  Folder"), heroCard);
    genOpenFolderBtn_->setIconSize(QSize(14, 14));
    genOpenFolderBtn_->setObjectName(QStringLiteral("pillButton"));
    genOpenFolderBtn_->setVisible(false);
    connect(genOpenFolderBtn_, &QPushButton::clicked, this, [this]() {
        auto sel = tableView_->selectionModel()->selectedRows();
        if (sel.isEmpty()) return;
        auto t = tableModel_->GetTaskAt(proxyModel_->mapToSource(sel.first()).row());
        if (!t) return;
        QFileInfo fi(QString::fromStdString(t->GetTargetPath()));
#ifdef _WIN32
        if (fi.exists()) {
            QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(fi.absoluteFilePath())});
            return;
        }
#endif
        QDesktopServices::openUrl(QUrl::fromLocalFile(fi.dir().absolutePath()));
    });
    heroRow->addWidget(genOpenFolderBtn_);

    genCopyUrlBtn_ = new QPushButton(QStringLiteral("Copy URL"), heroCard);
    genCopyUrlBtn_->setObjectName(QStringLiteral("pillButton"));
    genCopyUrlBtn_->setVisible(false);
    connect(genCopyUrlBtn_, &QPushButton::clicked, this, [this]() {
        auto sel = tableView_->selectionModel()->selectedRows();
        if (sel.isEmpty()) return;
        auto t = tableModel_->GetTaskAt(proxyModel_->mapToSource(sel.first()).row());
        if (t) QApplication::clipboard()->setText(QString::fromStdString(t->GetSourceUrl()));
    });
    heroRow->addWidget(genCopyUrlBtn_);

    verifyHashBtn_ = new QPushButton(IconProvider::Shield(), QStringLiteral("  Verify SHA-256"), heroCard);
    verifyHashBtn_->setIconSize(QSize(14, 14));
    verifyHashBtn_->setObjectName(QStringLiteral("pillButton"));
    verifyHashBtn_->setVisible(false);
    connect(verifyHashBtn_, &QPushButton::clicked, this, &MainWindow::OnVerifyHashClicked);
    heroRow->addWidget(verifyHashBtn_);

    genRoot->addWidget(heroCard);

    // 2-Column Telemetry Grid
    auto* cardsRow = new QHBoxLayout();
    cardsRow->setSpacing(10);

    auto makeTelemetryCard = [&](const QString& heading) -> std::pair<QFrame*, QGridLayout*> {
        auto* card = new QFrame(genBackdrop);
        card->setObjectName(QStringLiteral("genCard"));
        auto* lay = new QVBoxLayout(card);
        lay->setContentsMargins(12, 10, 12, 10);
        lay->setSpacing(6);
        auto* h = new QLabel(heading, card);
        h->setObjectName(QStringLiteral("genCardHeading"));
        lay->addWidget(h);
        auto* grid = new QGridLayout();
        grid->setHorizontalSpacing(12);
        grid->setVerticalSpacing(5);
        grid->setColumnStretch(1, 1);
        lay->addLayout(grid);
        lay->addStretch();
        return {card, grid};
    };

    auto addMetricRow = [](QGridLayout* g, int row, const QString& keyText, QLabel*& valOut, QWidget* parent, bool mono = false) -> QLabel* {
        auto* k = new QLabel(keyText, parent);
        k->setObjectName(QStringLiteral("genMetricKey"));
        k->setMinimumWidth(88);
        valOut = new QLabel(QStringLiteral("--"), parent);
        valOut->setTextInteractionFlags(Qt::TextSelectableByMouse);
        valOut->setWordWrap(false);
        valOut->setObjectName(mono ? QStringLiteral("genMetricMono") : QStringLiteral("genMetricVal"));
        g->addWidget(k, row, 0);
        g->addWidget(valOut, row, 1);
        return k;
    };

    auto [transferCard, tGrid] = makeTelemetryCard(QStringLiteral("TRANSFER METRICS"));
    addMetricRow(tGrid, 0, QStringLiteral("Progress"), genTransferVal_, transferCard);
    addMetricRow(tGrid, 1, QStringLiteral("Transfer Rate"), genSpeedVal_, transferCard);
    addMetricRow(tGrid, 2, QStringLiteral("Time Left"), genEtaVal_, transferCard);
    addMetricRow(tGrid, 3, QStringLiteral("Connections"), genSwarmVal_, transferCard);

    auto [locationCard, lGrid] = makeTelemetryCard(QStringLiteral("DESTINATION & INTEGRITY"));
    addMetricRow(lGrid, 0, QStringLiteral("Saved To"), genTargetVal_, locationCard, true);
    addMetricRow(lGrid, 1, QStringLiteral("Source URL"), genSourceVal_, locationCard, true);
    genHashKeyLabel_ = addMetricRow(lGrid, 2, QStringLiteral("SHA-256"), genHashVal_, locationCard, true);

    cardsRow->addWidget(transferCard, 4);
    cardsRow->addWidget(locationCard, 6);
    genRoot->addLayout(cardsRow, 1);

    inspectorTabs_->addTab(genScroll, QStringLiteral("General Info"));

    // =========================================================================
    // Tab 2: Multi-Socket Chunks
    // =========================================================================
    auto* segTab = new QWidget(this);
    auto* segLayout = new QVBoxLayout(segTab);
    segLayout->setContentsMargins(12, 10, 12, 10);
    segLayout->setSpacing(8);
    inspectorConnsLabel_ = new QLabel(QStringLiteral("No active multi-socket HTTP transfer selected."), segTab);
    inspectorSegmentMap_ = new SegmentMapWidget(segTab);
    inspectorSegTable_ = new QTableWidget(segTab);
    inspectorSegTable_->setColumnCount(4);
    inspectorSegTable_->setHorizontalHeaderLabels({QStringLiteral("Socket"), QStringLiteral("Range"), QStringLiteral("Downloaded"), QStringLiteral("Speed / Status")});
    inspectorSegTable_->verticalHeader()->setVisible(false);
    inspectorSegTable_->setShowGrid(false);
    inspectorSegTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    segLayout->addWidget(inspectorConnsLabel_);
    segLayout->addWidget(inspectorSegmentMap_);
    segLayout->addWidget(inspectorSegTable_, 1);
    inspectorTabs_->addTab(segTab, QStringLiteral("Multi-Socket Chunks"));

    // =========================================================================
    // Tab 3: Live Speed Graph
    // =========================================================================
    auto* graphTab = new QWidget(this);
    auto* graphLayout = new QVBoxLayout(graphTab);
    graphLayout->setContentsMargins(12, 10, 12, 10);
    inspectorSpeedGraph_ = new SpeedGraphWidget(graphTab);
    graphLayout->addWidget(inspectorSpeedGraph_, 1);
    inspectorTabs_->addTab(graphTab, QStringLiteral("Speed Graph"));

    // =========================================================================
    // Tab 4: Peers Swarm
    // =========================================================================
    peersTable_ = new QTableWidget(this);
    peersTable_->setColumnCount(5);
    peersTable_->setHorizontalHeaderLabels({QStringLiteral("IP:Port"), QStringLiteral("Client"), QStringLiteral("Flags"), QStringLiteral("Down"), QStringLiteral("Up")});
    peersTable_->verticalHeader()->setVisible(false);
    peersTable_->setShowGrid(false);
    peersTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    inspectorTabs_->addTab(peersTable_, QStringLiteral("Peers Swarm"));

    // =========================================================================
    // Tab 5: Trackers
    // =========================================================================
    trackersTable_ = new QTableWidget(this);
    trackersTable_->setColumnCount(4);
    trackersTable_->setHorizontalHeaderLabels({QStringLiteral("Tracker URL"), QStringLiteral("Status"), QStringLiteral("Seeds"), QStringLiteral("Peers")});
    trackersTable_->verticalHeader()->setVisible(false);
    trackersTable_->setShowGrid(false);
    trackersTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    inspectorTabs_->addTab(trackersTable_, QStringLiteral("Trackers"));

    // =========================================================================
    // Tab 6: Hierarchical Content Tree (works for ALL HTTP, Media, & BitTorrent transfers!)
    // =========================================================================
    auto* contentTab = new QWidget(this);
    auto* contentLay = new QVBoxLayout(contentTab);
    contentLay->setContentsMargins(10, 8, 10, 8);
    contentLay->setSpacing(6);

    auto* cToolRow = new QHBoxLayout();
    cToolRow->setSpacing(6);
    auto* cAllBtn = new QPushButton(QStringLiteral("Select All"), contentTab);
    cAllBtn->setObjectName(QStringLiteral("pillButton"));
    connect(cAllBtn, &QPushButton::clicked, this, [this]() {
        if (!contentTree_) return;
        std::function<void(QTreeWidgetItem*)> setAll = [&](QTreeWidgetItem* it) {
            if (!it) return;
            if (it->flags() & Qt::ItemIsUserCheckable) it->setCheckState(0, Qt::Checked);
            for (int i = 0; i < it->childCount(); ++i) setAll(it->child(i));
        };
        for (int i = 0; i < contentTree_->topLevelItemCount(); ++i) setAll(contentTree_->topLevelItem(i));
    });

    auto* cNoneBtn = new QPushButton(QStringLiteral("Select None"), contentTab);
    cNoneBtn->setObjectName(QStringLiteral("pillButton"));
    connect(cNoneBtn, &QPushButton::clicked, this, [this]() {
        if (!contentTree_) return;
        std::function<void(QTreeWidgetItem*)> setNone = [&](QTreeWidgetItem* it) {
            if (!it) return;
            if (it->flags() & Qt::ItemIsUserCheckable) it->setCheckState(0, Qt::Unchecked);
            for (int i = 0; i < it->childCount(); ++i) setNone(it->child(i));
        };
        for (int i = 0; i < contentTree_->topLevelItemCount(); ++i) setNone(contentTree_->topLevelItem(i));
    });

    contentFilterEdit_ = new QLineEdit(contentTab);
    contentFilterEdit_->setPlaceholderText(QStringLiteral("Filter files..."));
    contentFilterEdit_->setMaximumWidth(260);
    connect(contentFilterEdit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (!contentTree_) return;
        QString q = text.trimmed().toLower();
        std::function<bool(QTreeWidgetItem*)> filterRec = [&](QTreeWidgetItem* it) -> bool {
            if (!it) return false;
            bool selfMatch = q.isEmpty() || it->text(0).toLower().contains(q);
            bool childMatch = false;
            for (int i = 0; i < it->childCount(); ++i) {
                if (filterRec(it->child(i))) childMatch = true;
            }
            bool show = selfMatch || childMatch;
            it->setHidden(!show);
            return show;
        };
        for (int i = 0; i < contentTree_->topLevelItemCount(); ++i) filterRec(contentTree_->topLevelItem(i));
    });

    cToolRow->addWidget(cAllBtn);
    cToolRow->addWidget(cNoneBtn);
    cToolRow->addStretch();
    cToolRow->addWidget(contentFilterEdit_);
    contentLay->addLayout(cToolRow);

    contentTree_ = new QTreeWidget(contentTab);
    contentTree_->setColumnCount(5);
    contentTree_->setHeaderLabels({
        QStringLiteral("Name"),
        QStringLiteral("Total Size"),
        QStringLiteral("Progress"),
        QStringLiteral("Download Priority"),
        QStringLiteral("Remaining")
    });
    contentTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    contentTree_->header()->resizeSection(1, 95);
    contentTree_->header()->resizeSection(2, 85);
    contentTree_->header()->resizeSection(3, 130);
    contentTree_->header()->resizeSection(4, 95);
    contentTree_->setAlternatingRowColors(true);
    contentTree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(contentTree_, &QTreeWidget::customContextMenuRequested, this, &MainWindow::OnContentTreeContextMenu);
    connect(contentTree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int col) {
        if (col != 0 || !item) return;
        int fileIdx = item->data(0, Qt::UserRole).toInt();
        if (fileIdx >= 0 && !lastContentTreeTaskId_.empty()) {
            int newPrio = (item->checkState(0) == Qt::Checked) ? 4 : 0;
            ApplyTorrentFilePriority(lastContentTreeTaskId_, fileIdx, newPrio);
            item->setText(3, PriorityToLabel(newPrio));
        }
    });
    contentLay->addWidget(contentTree_, 1);
    inspectorTabs_->addTab(contentTab, QStringLiteral("Content"));

    // =========================================================================
    // Tab 7: Transfer Log
    // =========================================================================
    logTextEdit_ = new QPlainTextEdit(this);
    logTextEdit_->setReadOnly(true);
    logTextEdit_->appendPlainText(QString("[%1] DOPE Download Manager ready.").arg(QDateTime::currentDateTime().toString("hh:mm:ss")));
    inspectorTabs_->addTab(logTextEdit_, QStringLiteral("Transfer Log"));

    inspectorTimer_ = new QTimer(this);
    connect(inspectorTimer_, &QTimer::timeout, this, &MainWindow::UpdateStatusBarSummary);
    inspectorTimer_->start(450);
}

void MainWindow::SetupStatusBar() {
    auto* sb = statusBar();
    versionStatusLabel_ = new QLabel(QStringLiteral("DOPE"), this);
    versionStatusLabel_->setStyleSheet(QStringLiteral("padding: 0 8px; font-weight: 700; color: #34D399;"));
    connStatusLabel_ = new QLabel(QStringLiteral("Browser Bridge: Starting..."), this);
    connStatusLabel_->setStyleSheet(QStringLiteral("padding: 0 8px;"));
    statusActiveCountLabel_ = new QLabel(QStringLiteral("Active: 0 | Total: 0"), this);
    statusActiveCountLabel_->setStyleSheet(QStringLiteral("padding: 0 8px;"));
    statusLimitLabel_ = new QLabel(QStringLiteral("Limit: Max"), this);
    statusLimitLabel_->setStyleSheet(QStringLiteral("padding: 0 8px;"));
    statusDownloadSpeedLabel_ = new QLabel(QStringLiteral("↓ --"), this);
    statusDownloadSpeedLabel_->setStyleSheet(QStringLiteral("padding: 0 8px; color: #34D399; font-weight: 700;"));
    statusUploadSpeedLabel_ = new QLabel(QStringLiteral("↑ --"), this);
    statusUploadSpeedLabel_->setStyleSheet(QStringLiteral("padding: 0 8px; color: #60A5FA; font-weight: 700;"));

    sb->addWidget(versionStatusLabel_);
    sb->addWidget(connStatusLabel_);
    sb->addWidget(statusActiveCountLabel_);
    sb->addPermanentWidget(statusLimitLabel_);
    sb->addPermanentWidget(statusDownloadSpeedLabel_);
    sb->addPermanentWidget(statusUploadSpeedLabel_);
}

void MainWindow::SetupSystemTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        DOPE_LOG_WARN("MainWindow", "System tray unavailable on this desktop session.");
        return;
    }

    // 1. Primary DOPE App Tray Icon
    trayIcon_ = new QSystemTrayIcon(QIcon(QStringLiteral(":/icons/tray_idle.png")), this);
    trayIcon_->setToolTip(QStringLiteral("DOPE Download Manager \u2014 Idle"));

    auto* trayMenu = new QMenu(this);
    trayMenu->addAction(IconProvider::AppLogo(), QStringLiteral("Open DOPE"), this, [this]() { ShowMainWindowFromTray(); });
    trayMenu->addAction(IconProvider::AddUrl(), QStringLiteral("Add Download URL..."), this, SLOT(OnAddUrlClicked()));
    trayMenu->addAction(IconProvider::AddTorrent(), QStringLiteral("Add Torrent / Magnet..."), this, SLOT(OnAddTorrentClicked()));
    trayMenu->addSeparator();
    trayMenu->addAction(IconProvider::Pause(), QStringLiteral("Pause All"), this, []() { DownloadManager::Instance().PauseAllTasks(); });
    trayMenu->addAction(IconProvider::Start(), QStringLiteral("Resume All"), this, []() { DownloadManager::Instance().ResumeAllTasks(); });

    auto* traySpeedMenu = trayMenu->addMenu(IconProvider::SpeedLimit(), QStringLiteral("Speed Limit"));
    auto addTrayLimit = [&](const QString& label, uint64_t bps) {
        traySpeedMenu->addAction(label, this, [this, bps, label]() {
            DownloadManager::Instance().SetGlobalSpeedLimit(bps, 0);
            if (speedLimitBtn_) {
                speedLimitBtn_->setText(bps == 0 ? QStringLiteral("  Speed: Max") : QString("  Limit: %1").arg(label));
            }
            UpdateStatusBarSummary();
        });
    };
    addTrayLimit(QStringLiteral("Unlimited"), 0);
    addTrayLimit(QStringLiteral("2 MB/s"), 2ULL * 1024 * 1024);
    addTrayLimit(QStringLiteral("5 MB/s"), 5ULL * 1024 * 1024);
    addTrayLimit(QStringLiteral("10 MB/s"), 10ULL * 1024 * 1024);
    addTrayLimit(QStringLiteral("25 MB/s"), 25ULL * 1024 * 1024);

    trayMenu->addSeparator();
    trayMenu->addAction(IconProvider::Settings(), QStringLiteral("Settings..."), this, SLOT(OnSettingsClicked()));
    trayMenu->addAction(QStringLiteral("Exit DOPE"), this, [this]() {
        isQuitting_ = true;
        if (trayIcon_) trayIcon_->hide();
        if (activeDownloadsTrayIcon_) activeDownloadsTrayIcon_->hide();
        qApp->quit();
    });

    trayIcon_->setContextMenu(trayMenu);
    connect(trayIcon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::DoubleClick || reason == QSystemTrayIcon::Trigger) {
            ShowMainWindowFromTray();
        }
    });
    trayIcon_->show();

    // 2. Dedicated IDM-style Active-Downloads Tray Icon (shows live % list & restores progress windows)
    activeDownloadsTrayIcon_ = new QSystemTrayIcon(QIcon(QStringLiteral(":/icons/tray_active_dl.png")), this);
    activeDownloadsTrayMenu_ = new QMenu(this);
    activeDownloadsTrayIcon_->setContextMenu(activeDownloadsTrayMenu_);
    connect(activeDownloadsTrayIcon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            if (activeDownloadsTrayMenu_ && !activeDownloadsTrayMenu_->isEmpty()) {
                activeDownloadsTrayMenu_->popup(QCursor::pos());
            }
        }
    });
    activeDownloadsTrayIcon_->hide();
}

void MainWindow::UpdateActiveDownloadsTray(const std::vector<DownloadTaskPtr>& activeTasks) {
    if (!activeDownloadsTrayIcon_ || !activeDownloadsTrayMenu_) return;
    if (activeTasks.empty()) {
        lastTrayProgressBucket_ = -1;
        if (activeDownloadsTrayIcon_->isVisible()) activeDownloadsTrayIcon_->hide();
        return;
    }

    // Compute live aggregate progress & speed for the tray progress ring and tooltip
    double pctSum = 0.0;
    uint64_t totalSpeed = 0;
    QStringList tipLines;
    for (const auto& t : activeTasks) {
        if (!t) continue;
        auto p = t->GetProgress();
        auto st = t->GetState();
        double pct = std::clamp(p.progressPercent, 0.0, 100.0);
        pctSum += pct;
        if (st == DownloadState::Downloading) {
            totalSpeed += p.downloadSpeedBytesPerSec;
        }
        QString fn = QString::fromStdString(t->GetFileName());
        if (fn.length() > 38) fn = fn.left(20) + QStringLiteral("...") + fn.right(15);
        QString spd = (st == DownloadState::Checking && p.mergeDiskSpeedBps > 0)
            ? (TransferTableModel::FormatSpeed(p.mergeDiskSpeedBps) + QStringLiteral(" disk"))
            : TransferTableModel::FormatSpeed(p.downloadSpeedBytesPerSec);
        tipLines << QString("%1% · %2 · %3").arg(static_cast<int>(pct)).arg(spd, fn);
    }

    int avgPct = std::clamp(static_cast<int>(pctSum / static_cast<double>(activeTasks.size())), 0, 100);
    if (avgPct != lastTrayProgressBucket_) {
        lastTrayProgressBucket_ = avgPct;
        activeDownloadsTrayIcon_->setIcon(IconProvider::ActiveTrayIconWithProgress(avgPct));
    }

    QString headerTip = QString("DOPE Downloads (%1 active · %2% · %3)\n%4")
        .arg(activeTasks.size())
        .arg(avgPct)
        .arg(TransferTableModel::FormatSpeed(totalSpeed), tipLines.join(QStringLiteral("\n")));
    activeDownloadsTrayIcon_->setToolTip(headerTip);
    if (!activeDownloadsTrayIcon_->isVisible()) {
        activeDownloadsTrayIcon_->show();
    }

    QFontMetrics fm(activeDownloadsTrayMenu_->font());
    auto formatTaskRow = [&](const DownloadTaskPtr& t) -> QString {
        auto p = t->GetProgress();
        auto st = t->GetState();
        int pct = std::clamp(static_cast<int>(p.progressPercent), 0, 100);
        QString fn = fm.elidedText(QString::fromStdString(t->GetFileName()), Qt::ElideMiddle, 230);
        if (st == DownloadState::Checking && t->GetProtocol() == Protocol::DirectHttp) {
            return QString("%1% · Rebuilding · %2").arg(pct).arg(fn);
        }
        QString spd = (st == DownloadState::Downloading && p.downloadSpeedBytesPerSec > 0)
            ? TransferTableModel::FormatSpeed(p.downloadSpeedBytesPerSec)
            : QString::fromStdString(DownloadStateToString(st));
        return QString("%1% · %2 · %3").arg(pct).arg(spd, fn);
    };

    // Live IN-PLACE update while menu is open so percentages & speeds tick continuously without closing/flickering
    if (activeDownloadsTrayMenu_->isVisible()) {
        QHash<QString, DownloadTaskPtr> byId;
        for (const auto& t : activeTasks) {
            if (t) byId.insert(QString::fromStdString(t->GetId()), t);
        }
        for (QAction* act : activeDownloadsTrayMenu_->actions()) {
            QString tid = act->data().toString();
            if (!tid.isEmpty() && byId.contains(tid)) {
                act->setText(formatTaskRow(byId.value(tid)));
            }
        }
        return;
    }

    activeDownloadsTrayMenu_->clear();
    activeDownloadsTrayMenu_->addAction(IconProvider::SidebarDownloading(), QStringLiteral("  Restore all download windows"), this, [this]() {
        auto all = DownloadManager::Instance().GetAllTasks();
        for (const auto& t : all) {
            if (!t) continue;
            auto st = t->GetState();
            if (st == DownloadState::Downloading || st == DownloadState::Connecting ||
                st == DownloadState::Checking || st == DownloadState::FetchingMetadata) {
                ShowProgressDialog(t->GetId());
            }
        }
    });
    activeDownloadsTrayMenu_->addSeparator();

    for (const auto& t : activeTasks) {
        if (!t) continue;
        QString fn = QString::fromStdString(t->GetFileName());
        TaskId tid = t->GetId();
        QAction* act = activeDownloadsTrayMenu_->addAction(
            IconProvider::FileIconForName(fn, t->GetProtocol()),
            formatTaskRow(t),
            this,
            [this, tid]() { ShowProgressDialog(tid); });
        act->setData(QString::fromStdString(tid));
    }
}

void MainWindow::ShowMainWindowFromTray() {
    ForceBringWindowToFront(this);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!isQuitting_ && trayIcon_ && trayIcon_->isVisible() &&
        Config::Instance().GetBool("ui.close_to_tray", true)) {
        hide();
        event->ignore();
        if (!trayNoticeShown_) {
            trayNoticeShown_ = true;
            trayIcon_->showMessage(QStringLiteral("DOPE is still running"),
                                   QStringLiteral("Minimized to system tray. Double-click the tray icon to reopen."),
                                   QSystemTrayIcon::Information, 2500);
        }
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::WindowStateChange) {
        if (isMinimized() && trayIcon_ && trayIcon_->isVisible() &&
            Config::Instance().GetBool("ui.minimize_to_tray", true)) {
            QTimer::singleShot(0, this, &QWidget::hide);
        }
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls() || event->mimeData()->hasText()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    const QMimeData* md = event->mimeData();
    if (md->hasUrls()) {
        for (const QUrl& u : md->urls()) {
            if (u.isLocalFile() && u.toLocalFile().endsWith(".torrent", Qt::CaseInsensitive)) {
                AddTorrentSource(u.toLocalFile());
            } else {
                QString s = u.toString();
                if (s.startsWith("magnet:?", Qt::CaseInsensitive)) AddTorrentSource(s);
                else if (s.startsWith("http", Qt::CaseInsensitive)) AddDownloadUrl(s);
            }
        }
    } else if (md->hasText()) {
        QString t = md->text().trimmed();
        if (t.startsWith("magnet:?", Qt::CaseInsensitive)) AddTorrentSource(t);
        else if (t.startsWith("http", Qt::CaseInsensitive)) AddDownloadUrl(t);
    }
}

void MainWindow::RefreshTasksFromDatabase() {
    auto tasks = DownloadManager::Instance().GetAllTasks();
    tableModel_->SetTasks(tasks);
    UpdateSidebarCounts();
    UpdateEmptyStateVisibility();
    UpdateStatusBarSummary();
    if (tableView_ && proxyModel_ && proxyModel_->rowCount() > 0 && !tableView_->selectionModel()->hasSelection()) {
        int bestRow = 0;
        for (int r = 0; r < proxyModel_->rowCount(); ++r) {
            auto t = tableModel_->GetTaskAt(proxyModel_->mapToSource(proxyModel_->index(r, 0)).row());
            if (t && t->GetProgress().totalBytes >= 1024ULL * 1024 * 1024) {
                bestRow = r;
                break;
            }
        }
        tableView_->selectRow(bestRow);
    }
}

void MainWindow::UpdateEmptyStateVisibility() {
    if (!tableStack_ || !proxyModel_) return;
    tableStack_->setCurrentWidget(proxyModel_->rowCount() == 0 ? emptyStateWidget_ : static_cast<QWidget*>(tableView_));
}

void MainWindow::UpdateSidebarCounts() {
    if (!sidebarList_) return;
    auto tasks = DownloadManager::Instance().GetAllTasks();
    QHash<QString, int> counts;
    counts["All Downloads"] = static_cast<int>(tasks.size());
    for (const auto& t : tasks) {
        if (!t) continue;
        auto st = t->GetState();
        auto p = t->GetProtocol();
        if (st == DownloadState::Downloading || st == DownloadState::Connecting || st == DownloadState::Checking) counts["Downloading"]++;
        else if (st == DownloadState::Queued || st == DownloadState::FetchingMetadata) counts["Queued"]++;
        else if (st == DownloadState::Completed) counts["Completed"]++;
        else if (st == DownloadState::Paused) counts["Paused"]++;
        else if (st == DownloadState::Error) counts["Failed"]++;

        if (p == Protocol::BitTorrent) {
            if (st == DownloadState::Downloading || st == DownloadState::FetchingMetadata) counts["Active Torrents"]++;
            else if (st == DownloadState::Seeding) counts["Seeding"]++;
            else if (st == DownloadState::Paused) counts["Paused Torrents"]++;
        }
    }
    for (int i = 0; i < sidebarList_->count(); ++i) {
        auto* item = sidebarList_->item(i);
        QString key = item->data(Qt::UserRole).toString();
        if (key.isEmpty()) continue;
        int c = counts.value(key, -1);
        item->setText(c >= 0 ? QString("%1 (%2)").arg(key).arg(c) : key);
    }
}

void MainWindow::UpdateStorageHealthCard() {
    if (!storageDrivesLayout_ || !storageDrivesHost_) return;

    while (QLayoutItem* old = storageDrivesLayout_->takeAt(0)) {
        if (old->widget()) old->widget()->deleteLater();
        delete old;
    }

    bool dark = Config::Instance().GetString("ui.theme", "obsidian") != "paper";
    QSet<QString> seenRoots;
    int shown = 0;

    for (const QStorageInfo& vol : QStorageInfo::mountedVolumes()) {
        if (!vol.isValid() || !vol.isReady() || vol.isReadOnly()) continue;
        QString root = QDir::toNativeSeparators(vol.rootPath());
        if (seenRoots.contains(root)) continue;
        seenRoots.insert(root);
        if (++shown > 3) break;

        qint64 total = vol.bytesTotal();
        qint64 avail = vol.bytesAvailable();
        int usedPct = (total > 0) ? std::clamp(static_cast<int>(((total - avail) * 100) / total), 0, 100) : 0;
        QString fs = QString::fromLatin1(vol.fileSystemType());
        QString freeStr = TransferTableModel::FormatBytes(static_cast<uint64_t>(std::max<qint64>(0, avail)));

        auto* card = new QFrame(storageDrivesHost_);
        card->setStyleSheet(dark
            ? QStringLiteral("QFrame { background-color: #161A21; border: 1px solid #242C38; border-radius: 7px; }")
            : QStringLiteral("QFrame { background-color: #FFFDF8; border: 1px solid #CFC6B4; border-radius: 7px; }"));
        auto* cLay = new QVBoxLayout(card);
        cLay->setContentsMargins(8, 6, 8, 7);
        cLay->setSpacing(5);

        auto* topRow = new QHBoxLayout();
        topRow->setSpacing(4);
        auto* driveLbl = new QLabel(QString("%1 %2").arg(root, fs), card);
        driveLbl->setStyleSheet(QStringLiteral("font-size: 11px; font-weight: 700; border: none; background: transparent;"));
        auto* freeLbl = new QLabel(QString("%1 free").arg(freeStr), card);
        freeLbl->setStyleSheet(usedPct >= 90
            ? QStringLiteral("font-size: 10.5px; font-weight: 700; color: #FB7185; border: none; background: transparent;")
            : QStringLiteral("font-size: 10.5px; font-weight: 600; color: #34D399; border: none; background: transparent;"));
        topRow->addWidget(driveLbl);
        topRow->addStretch();
        topRow->addWidget(freeLbl);
        cLay->addLayout(topRow);

        auto* bar = new QProgressBar(card);
        bar->setRange(0, 100);
        bar->setValue(usedPct);
        bar->setTextVisible(false);
        bar->setFixedHeight(5);
        QString barColor = (usedPct >= 92) ? QStringLiteral("#E11D48")
                         : (usedPct >= 80) ? QStringLiteral("#F59E0B")
                                           : QStringLiteral("#10B981");
        bar->setStyleSheet(QString(
            "QProgressBar { background-color: %1; border: none; border-radius: 2px; min-height: 5px; max-height: 5px; }"
            "QProgressBar::chunk { background-color: %2; border-radius: 2px; }")
            .arg(dark ? QStringLiteral("#232A36") : QStringLiteral("#E2DAC8"), barColor));
        cLay->addWidget(bar);

        storageDrivesLayout_->addWidget(card);
    }
}

void MainWindow::OnAddUrlClicked() {
    AddUrlDialog dlg(this);
    if (dlg.exec() == QDialog::Accepted) {
        QString url = dlg.GetUrl();
        QString dest = dlg.GetDestinationPath();
        if (url.isEmpty()) return;

        auto task = DownloadManager::Instance().CreateTask(Protocol::DirectHttp, url.toStdString(), dest.toStdString());
        if (task) {
            if (!dlg.GetFileName().isEmpty()) {
                task->SetFileName(dlg.GetFileName().toStdString());
                if (Database::Instance().IsOpen()) Database::Instance().SaveTask(task);
            }
            if (dlg.ShouldStartImmediately()) {
                DownloadManager::Instance().StartTask(task->GetId());
                if (Config::Instance().GetBool("ui.show_progress_dialog", true)) {
                    ShowProgressDialog(task->GetId());
                }
            }
        }
    }
}

void MainWindow::OnAddTorrentClicked() {
    AddTorrentSource(QString());
}

void MainWindow::AddTorrentSource(const QString& source) {
    QString trimmed = source.trimmed();

    // If an HTTP/HTTPS .torrent link was sent (e.g., right-click "Download with DOPE"), fetch it to a temp .torrent first so AddTorrentDialog displays its full file tree!
    if (trimmed.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) ||
        trimmed.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        auto* nam = new QNetworkAccessManager(this);
        QNetworkRequest req{QUrl(trimmed)};
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(DOPE_USER_AGENT));
        QNetworkReply* reply = nam->get(req);
        connect(reply, &QNetworkReply::finished, this, [this, nam, reply, trimmed]() {
            reply->deleteLater();
            nam->deleteLater();
            if (reply->error() == QNetworkReply::NoError) {
                QByteArray data = reply->readAll();
                if (!data.isEmpty()) {
                    QString tmpDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/dope_torrents";
                    QDir().mkpath(tmpDir);
                    QString tmpFile = tmpDir + QString("/fetch_%1.torrent").arg(QDateTime::currentMSecsSinceEpoch());
                    QFile f(tmpFile);
                    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                        f.write(data);
                        f.close();
                        AddTorrentSource(tmpFile);
                        return;
                    }
                }
            }
            AddDownloadUrl(trimmed);
        });
        return;
    }

    // Non-modal qBittorrent-style AddTorrentDialog brought cleanly to front (never blocks other popups!)
    auto* dlg = new AddTorrentDialog(nullptr);
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    if (!trimmed.isEmpty()) {
        dlg->SetTorrentSource(trimmed);
    }
    connect(dlg, &QDialog::accepted, this, [this, dlg]() {
        QString src = dlg->GetTorrentSource();
        QString dest = dlg->GetDestinationPath();
        if (src.isEmpty()) return;

        // Deduplicate by BitTorrent info_hash (qBittorrent behavior: merge trackers & select existing row instead of duplicating!)
        if (auto bt = DownloadManager::Instance().GetTorrentEngine()) {
            std::string hashHex = dlg->GetResolvedInfoHash().trimmed().toStdString();
            if (hashHex.empty()) {
                if (src.startsWith(QStringLiteral("magnet:?"), Qt::CaseInsensitive)) {
                    auto info = TorrentEngine::InspectMagnetUri(src.toStdString());
                    if (info.valid) hashHex = info.infoHash;
                } else {
                    auto info = TorrentEngine::InspectTorrentFile(src.toStdString());
                    if (info.valid) hashHex = info.infoHash;
                }
            }
            if (!hashHex.empty()) {
                TaskId existingId = bt->FindTaskByInfoHash(hashHex);
                if (!existingId.empty()) {
                    bt->MergeTrackersFromSource(existingId, src.toStdString());
                    auto existingTask = DownloadManager::Instance().GetTask(existingId);
                    if (existingTask && existingTask->GetState() == DownloadState::Paused && dlg->ShouldStartImmediately()) {
                        DownloadManager::Instance().ResumeTask(existingId);
                    }
                    // Highlight the existing torrent row
                    if (tableModel_ && proxyModel_ && tableView_) {
                        for (int r = 0; r < proxyModel_->rowCount(); ++r) {
                            auto t = tableModel_->GetTaskAt(proxyModel_->mapToSource(proxyModel_->index(r, 0)).row());
                            if (t && t->GetId() == existingId) {
                                tableView_->selectRow(r);
                                break;
                            }
                        }
                    }
                    if (trayIcon_ && trayIcon_->isVisible()) {
                        QString fn = existingTask ? QString::fromStdString(existingTask->GetFileName()) : QStringLiteral("Torrent");
                        trayIcon_->showMessage(QStringLiteral("Torrent Already Added"),
                                               QString("%1 is already in your list. Trackers were refreshed.").arg(fn),
                                               QSystemTrayIcon::Information, 3000);
                    }
                    if (logTextEdit_) {
                        logTextEdit_->appendPlainText(QString("[%1] Duplicate torrent detected — merged trackers into existing task.")
                            .arg(QDateTime::currentDateTime().toString("hh:mm:ss")));
                    }
                    return;
                }
            }
        }

        auto task = DownloadManager::Instance().CreateTask(Protocol::BitTorrent, src.toStdString(), dest.toStdString());
        if (task) {
            task->SetCategory(dlg->GetCategory().toStdString());
            if (Database::Instance().IsOpen()) Database::Instance().SaveTask(task);

            if (dlg->ShouldStartImmediately()) {
                DownloadManager::Instance().StartTask(task->GetId());
                if (auto bt = DownloadManager::Instance().GetTorrentEngine()) {
                    if (dlg->IsSequentialStreamingEnabled()) {
                        bt->SetSequentialDownload(task->GetId(), true);
                    }
                    if (dlg->IsFirstLastPiecePriorityEnabled()) {
                        bt->SetFirstLastPiecePriority(task->GetId(), true);
                    }
                    auto prios = dlg->GetSelectedFilePriorities();
                    if (!prios.empty()) {
                        bt->SetFilePriorities(task->GetId(), prios);
                    }
                }
            }
        }
    });
    ForceBringWindowToFront(dlg);
}

void MainWindow::AddDownloadUrl(const QString& url) {
    AddUrlDialog dlg(this);
    dlg.SetInitialValues(url, QString(), QString(), 0);
    if (dlg.exec() == QDialog::Accepted) {
        QString finalUrl = dlg.GetUrl();
        QString dest = dlg.GetDestinationPath();
        if (finalUrl.isEmpty()) return;
        auto task = DownloadManager::Instance().CreateTask(Protocol::DirectHttp, finalUrl.toStdString(), dest.toStdString());
        if (task && dlg.ShouldStartImmediately()) {
            DownloadManager::Instance().StartTask(task->GetId());
            ShowProgressDialog(task->GetId());
        }
    }
}

void MainWindow::OnStartClicked() {
    for (const auto& idx : tableView_->selectionModel()->selectedRows()) {
        auto task = tableModel_->GetTaskAt(proxyModel_->mapToSource(idx).row());
        if (task) DownloadManager::Instance().StartTask(task->GetId());
    }
}

void MainWindow::OnPauseClicked() {
    for (const auto& idx : tableView_->selectionModel()->selectedRows()) {
        auto task = tableModel_->GetTaskAt(proxyModel_->mapToSource(idx).row());
        if (!task) continue;
        if (task->GetProtocol() == Protocol::DirectHttp && task->GetState() == DownloadState::Checking) {
            QMessageBox::information(this, QStringLiteral("Rebuild in Progress"),
                QStringLiteral("Cannot pause while DOPE is rebuilding the downloaded file on disk."));
            continue;
        }
        DownloadManager::Instance().PauseTask(task->GetId());
    }
}

void MainWindow::OnResumeClicked() {
    OnStartClicked();
}

void MainWindow::OnStopClicked() {
    for (const auto& idx : tableView_->selectionModel()->selectedRows()) {
        auto task = tableModel_->GetTaskAt(proxyModel_->mapToSource(idx).row());
        if (!task) continue;
        if (task->GetProtocol() == Protocol::DirectHttp && task->GetState() == DownloadState::Checking) {
            QMessageBox::information(this, QStringLiteral("Rebuild in Progress"),
                QStringLiteral("Cannot stop while DOPE is rebuilding the downloaded file on disk."));
            continue;
        }
        DownloadManager::Instance().CancelTask(task->GetId());
    }
}

void MainWindow::PromptDeleteSelected(bool precheckDeleteDisk) {
    auto selected = tableView_->selectionModel()->selectedRows();
    if (selected.isEmpty()) return;

    QStringList names;
    std::vector<TaskId> ids;
    for (const auto& idx : selected) {
        auto task = tableModel_->GetTaskAt(proxyModel_->mapToSource(idx).row());
        if (task) {
            if (task->GetProtocol() == Protocol::DirectHttp && task->GetState() == DownloadState::Checking) {
                QMessageBox::warning(this, QStringLiteral("Rebuild in Progress"),
                    QStringLiteral("\"%1\" is currently being rebuilt on disk. Wait for the merge to complete before removing it.")
                        .arg(QString::fromStdString(task->GetFileName())));
                continue;
            }
            names << QString::fromStdString(task->GetFileName());
            ids.push_back(task->GetId());
        }
    }
    if (ids.empty()) return;

    DeleteConfirmDialog dlg(names, precheckDeleteDisk, QString(), this);
    if (dlg.exec() == QDialog::Accepted) {
        bool delDisk = dlg.ShouldDeleteFromDisk();
        for (const auto& id : ids) {
            DownloadManager::Instance().DeleteTask(id, delDisk);
        }
    }
}

void MainWindow::OnDeleteClicked() {
    PromptDeleteSelected(false);
}

void MainWindow::OnDeleteWithFilesClicked() {
    PromptDeleteSelected(true);
}

void MainWindow::OnRemoveCompletedClicked() {
    int n = DownloadManager::Instance().DeleteCompletedTasks(false);
    if (logTextEdit_ && n > 0) {
        logTextEdit_->appendPlainText(QString("[%1] Removed %2 completed task(s) from list.")
            .arg(QDateTime::currentDateTime().toString("hh:mm:ss")).arg(n));
    }
}

void MainWindow::OnRemoveFailedClicked() {
    int n = DownloadManager::Instance().DeleteFailedTasks(true);
    if (logTextEdit_ && n > 0) {
        logTextEdit_->appendPlainText(QString("[%1] Cleaned up %2 failed task(s) and partial segments.")
            .arg(QDateTime::currentDateTime().toString("hh:mm:ss")).arg(n));
    }
}

void MainWindow::OnRefreshUrlClicked() {
    auto selected = tableView_->selectionModel()->selectedRows();
    if (selected.isEmpty()) return;
    auto task = tableModel_->GetTaskAt(proxyModel_->mapToSource(selected.first()).row());
    if (!task) return;

    bool ok = false;
    QString curUrl = QString::fromStdString(task->GetSourceUrl());
    QString newUrl = QInputDialog::getText(this, QStringLiteral("Refresh Download Address"),
        QStringLiteral("Paste fresh URL for \"%1\":\nDownloaded segments will be preserved.")
            .arg(QString::fromStdString(task->GetFileName())),
        QLineEdit::Normal, curUrl, &ok).trimmed();
    if (ok && !newUrl.isEmpty() && newUrl != curUrl) {
        DownloadManager::Instance().RefreshTaskUrl(task->GetId(), newUrl.toStdString());
        ShowProgressDialog(task->GetId());
    }
}

void MainWindow::OnVerifyHashClicked() {
    auto selected = tableView_->selectionModel()->selectedRows();
    if (selected.isEmpty()) return;
    auto task = tableModel_->GetTaskAt(proxyModel_->mapToSource(selected.first()).row());
    if (!task) return;

    QString path = QString::fromStdString(task->GetTargetPath());
    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, QStringLiteral("Verify SHA-256"), QStringLiteral("Target file does not exist on disk yet."));
        return;
    }
    if (verifyHashBtn_) {
        verifyHashBtn_->setEnabled(false);
        verifyHashBtn_->setText(QStringLiteral("Hashing..."));
    }
    QPointer<MainWindow> guard(this);
    std::string stdPath = path.toStdString();
    std::thread([guard, task, stdPath]() {
        std::string hash = Sha256::ComputeFile(stdPath);
        if (!hash.empty()) {
            task->SetSha256Hash(hash);
            if (Database::Instance().IsOpen()) Database::Instance().SaveTask(task);
        }
        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard]() {
            if (!guard) return;
            if (guard->verifyHashBtn_) {
                guard->verifyHashBtn_->setEnabled(true);
                guard->verifyHashBtn_->setText(QStringLiteral("Verify SHA-256"));
            }
            guard->OnTableSelectionChanged();
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::OnSettingsClicked() {
    SettingsDialog dlg(this);
    connect(&dlg, &SettingsDialog::ThemeChanged, this, &MainWindow::ApplyTheme);
    if (dlg.exec() == QDialog::Accepted) {
        UpdateStorageHealthCard();
        UpdateStatusBarSummary();
    }
}

void MainWindow::OnAboutClicked() {
    AboutDialog dlg(this);
    dlg.exec();
}

void MainWindow::OnCheckForUpdatesClicked() {
    CheckForUpdatesAsync(true);
}

void MainWindow::CheckForUpdatesAsync(bool manualTrigger) {
    QPointer<MainWindow> guard(this);
    std::thread([guard, manualTrigger]() {
        auto info = UpdateChecker::CheckLatestRelease();
        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, info, manualTrigger]() {
            if (!guard) return;
            if (info.ok) {
                qint64 nowSec = QDateTime::currentSecsSinceEpoch();
                Config::Instance().SetInt("updates.last_checked_ts", nowSec);
                if (Database::Instance().IsOpen()) {
                    Database::Instance().SetConfigValue("updates.last_checked_ts", std::to_string(nowSec));
                }
            }

            if (!info.ok) {
                if (manualTrigger) {
                    const bool preReleaseNotPublished = (info.errorMsg == "HTTP 404");
                    QMessageBox::information(
                        guard,
                        QStringLiteral("Check for Updates — DOPE"),
                        preReleaseNotPublished
                            ? QStringLiteral("You are running DOPE %1.\n\nNo newer public release is published yet on GitHub.")
                                  .arg(QStringLiteral(DOPE_VERSION_TAG))
                            : QStringLiteral("Could not check for updates right now (%1).\n\nYou are running DOPE %2.")
                                  .arg(QString::fromStdString(info.errorMsg), QStringLiteral(DOPE_VERSION_TAG)));
                }
                return;
            }

            if (info.updateAvailable) {
                QString notes = QString::fromStdString(info.releaseNotes).trimmed();
                if (notes.length() > 420) {
                    notes = notes.left(420) + QStringLiteral("...");
                }
                QMessageBox box(guard);
                box.setIcon(QMessageBox::Information);
                box.setWindowTitle(QStringLiteral("Update Available — DOPE"));
                box.setText(QStringLiteral("<b>DOPE v%1 is available</b> (you are on v%2).")
                                .arg(QString::fromStdString(info.latestVersion),
                                     QString::fromStdString(info.currentVersion)));
                if (!notes.isEmpty()) {
                    box.setInformativeText(notes);
                }
                auto* dlBtn = box.addButton(QStringLiteral("Download Update"), QMessageBox::AcceptRole);
                box.addButton(QStringLiteral("Later"), QMessageBox::RejectRole);
                box.exec();
                if (box.clickedButton() == dlBtn) {
                    if (!info.installerDownloadUrl.empty()) {
                        guard->AddDownloadUrl(QString::fromStdString(info.installerDownloadUrl));
                    } else if (!info.htmlUrl.empty()) {
                        QDesktopServices::openUrl(QUrl(QString::fromStdString(info.htmlUrl)));
                    }
                }
            } else if (manualTrigger) {
                QMessageBox::information(
                    guard,
                    QStringLiteral("Up to Date — DOPE"),
                    QStringLiteral("You are running the latest version of DOPE (%1).")
                        .arg(QStringLiteral(DOPE_VERSION_TAG)));
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::OnSearchTextChanged(const QString& text) {
    proxyModel_->SetSearchText(text);
    UpdateEmptyStateVisibility();
}

void MainWindow::OnSidebarItemSelected(QListWidgetItem* current) {
    if (!current) return;
    QString key = current->data(Qt::UserRole).toString();
    if (key.isEmpty()) return;
    currentFilterCategory_ = key;
    proxyModel_->SetCategoryFilter(currentFilterCategory_);
    UpdateEmptyStateVisibility();
}

void MainWindow::ApplyTorrentFilePriority(const TaskId& taskId, int fileIndex, int priority) {
    auto bt = DownloadManager::Instance().GetTorrentEngine();
    if (!bt) return;
    auto files = bt->GetFiles(taskId);
    if (files.empty() || fileIndex < 0 || fileIndex >= static_cast<int>(files.size())) return;
    std::vector<int> prios;
    prios.reserve(files.size());
    for (const auto& f : files) prios.push_back(f.priority);
    prios[static_cast<size_t>(fileIndex)] = priority;
    bt->SetFilePriorities(taskId, prios);
}

void MainWindow::UpdateContentTreeForTask(const DownloadTaskPtr& task) {
    if (!contentTree_) return;
    if (!task) {
        contentTree_->clear();
        lastContentTreeTaskId_.clear();
        lastContentTreeFileCount_ = -1;
        return;
    }

    if (task->GetProtocol() == Protocol::BitTorrent && DownloadManager::Instance().GetTorrentEngine()) {
        auto files = DownloadManager::Instance().GetTorrentEngine()->GetFiles(task->GetId());
        if (lastContentTreeTaskId_ == task->GetId() && lastContentTreeFileCount_ == static_cast<int>(files.size())) {
            // Live-update progress/remaining in place without destroying expanded state
            std::function<void(QTreeWidgetItem*)> updateNodes = [&](QTreeWidgetItem* it) {
                if (!it) return;
                int idx = it->data(0, Qt::UserRole).toInt();
                if (idx >= 0 && idx < static_cast<int>(files.size())) {
                    const auto& f = files[static_cast<size_t>(idx)];
                    uint64_t rem = (f.size > f.completed) ? (f.size - f.completed) : 0;
                    it->setText(2, QString("%1%").arg(QString::number(f.progress, 'f', 1)));
                    it->setText(3, PriorityToLabel(f.priority));
                    it->setText(4, TransferTableModel::FormatBytes(rem));
                }
                for (int i = 0; i < it->childCount(); ++i) updateNodes(it->child(i));
            };
            for (int i = 0; i < contentTree_->topLevelItemCount(); ++i) updateNodes(contentTree_->topLevelItem(i));
            return;
        }

        contentTree_->blockSignals(true);
        contentTree_->clear();
        lastContentTreeTaskId_ = task->GetId();
        lastContentTreeFileCount_ = static_cast<int>(files.size());

        if (files.empty()) {
            auto* item = new QTreeWidgetItem(contentTree_);
            item->setText(0, QString::fromStdString(task->GetFileName()));
            item->setText(1, QStringLiteral("Pending metadata..."));
            item->setIcon(0, IconProvider::SidebarTorrentFile());
            contentTree_->blockSignals(false);
            return;
        }

        QMap<QString, QTreeWidgetItem*> folders;
        for (const auto& f : files) {
            QString rel = QString::fromStdString(f.path);
            rel.replace('\\', '/');
            QStringList parts = rel.split('/', Qt::SkipEmptyParts);
            QTreeWidgetItem* parent = nullptr;
            QString cur;
            for (int i = 0; i < parts.size() - 1; ++i) {
                cur = cur.isEmpty() ? parts[i] : (cur + "/" + parts[i]);
                if (!folders.contains(cur)) {
                    auto* fn = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(contentTree_);
                    fn->setText(0, parts[i]);
                    fn->setIcon(0, IconProvider::Folder());
                    fn->setData(0, Qt::UserRole, -1);
                    fn->setData(0, Qt::UserRole + 1, cur);
                    folders.insert(cur, fn);
                }
                parent = folders.value(cur);
            }
            QString leafName = parts.isEmpty() ? rel : parts.last();
            uint64_t rem = (f.size > f.completed) ? (f.size - f.completed) : 0;
            auto* leaf = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(contentTree_);
            leaf->setText(0, leafName);
            leaf->setText(1, TransferTableModel::FormatBytes(f.size));
            leaf->setText(2, QString("%1%").arg(QString::number(f.progress, 'f', 1)));
            leaf->setText(3, PriorityToLabel(f.priority));
            leaf->setText(4, TransferTableModel::FormatBytes(rem));
            leaf->setIcon(0, IconProvider::FileIconForName(leafName, Protocol::DirectHttp));
            leaf->setFlags(leaf->flags() | Qt::ItemIsUserCheckable);
            leaf->setCheckState(0, f.priority > 0 ? Qt::Checked : Qt::Unchecked);
            leaf->setData(0, Qt::UserRole, f.index);
            leaf->setData(0, Qt::UserRole + 1, rel);
        }
        contentTree_->expandAll();
        contentTree_->blockSignals(false);
        return;
    }

    // Direct HTTP & MediaStream: ALWAYS populate Content Tree with parent folder -> file item
    auto prog = task->GetProgress();
    QString targetPath = QDir::fromNativeSeparators(QString::fromStdString(task->GetTargetPath()));
    QFileInfo fi(targetPath);
    QString folderName = fi.dir().absolutePath();
    QString fileName = fi.fileName().isEmpty() ? QString::fromStdString(task->GetFileName()) : fi.fileName();
    uint64_t total = prog.totalBytes > 0 ? prog.totalBytes : static_cast<uint64_t>(std::max<qint64>(0, fi.exists() ? fi.size() : 0));
    uint64_t done = (task->GetState() == DownloadState::Completed) ? total : prog.completedBytes;
    uint64_t rem = (total > done) ? (total - done) : 0;
    double pct = (task->GetState() == DownloadState::Completed) ? 100.0 : prog.progressPercent;

    if (lastContentTreeTaskId_ == task->GetId() && contentTree_->topLevelItemCount() == 1 && contentTree_->topLevelItem(0)->childCount() == 1) {
        auto* leaf = contentTree_->topLevelItem(0)->child(0);
        leaf->setText(1, total > 0 ? TransferTableModel::FormatBytes(total) : QStringLiteral("--"));
        leaf->setText(2, QString("%1%").arg(QString::number(pct, 'f', 1)));
        leaf->setText(4, TransferTableModel::FormatBytes(rem));
        return;
    }

    contentTree_->blockSignals(true);
    contentTree_->clear();
    lastContentTreeTaskId_ = task->GetId();
    lastContentTreeFileCount_ = 1;

    auto* folderNode = new QTreeWidgetItem(contentTree_);
    folderNode->setText(0, QDir::toNativeSeparators(folderName));
    folderNode->setText(1, total > 0 ? TransferTableModel::FormatBytes(total) : QStringLiteral("--"));
    folderNode->setText(2, QString("%1%").arg(QString::number(pct, 'f', 1)));
    folderNode->setIcon(0, IconProvider::Folder());
    folderNode->setData(0, Qt::UserRole, -1);
    folderNode->setData(0, Qt::UserRole + 1, folderName);

    auto* fileNode = new QTreeWidgetItem(folderNode);
    fileNode->setText(0, fileName);
    fileNode->setText(1, total > 0 ? TransferTableModel::FormatBytes(total) : QStringLiteral("--"));
    fileNode->setText(2, QString("%1%").arg(QString::number(pct, 'f', 1)));
    fileNode->setText(3, QStringLiteral("Normal"));
    fileNode->setText(4, TransferTableModel::FormatBytes(rem));
    fileNode->setIcon(0, IconProvider::FileIconForName(fileName, task->GetProtocol()));
    fileNode->setData(0, Qt::UserRole, -2);
    fileNode->setData(0, Qt::UserRole + 1, targetPath);

    contentTree_->expandAll();
    contentTree_->blockSignals(false);
}

void MainWindow::OnContentTreeContextMenu(const QPoint& pos) {
    auto* item = contentTree_ ? contentTree_->itemAt(pos) : nullptr;
    if (!item || lastContentTreeTaskId_.empty()) return;
    auto task = DownloadManager::Instance().GetTask(lastContentTreeTaskId_);
    if (!task) return;

    QMenu menu(this);
    int fileIdx = item->data(0, Qt::UserRole).toInt();
    QString storedPath = item->data(0, Qt::UserRole + 1).toString();
    QString fullLocalPath = (task->GetProtocol() == Protocol::BitTorrent)
        ? QDir::cleanPath(QString::fromStdString(task->GetTargetPath()) + "/" + storedPath)
        : storedPath;

    menu.addAction(QStringLiteral("Open"), this, [fullLocalPath]() {
        if (QFileInfo::exists(fullLocalPath)) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(fullLocalPath));
        }
    });
    menu.addAction(IconProvider::Folder(), QStringLiteral("Open Containing Folder"), this, [fullLocalPath]() {
        QFileInfo fi(fullLocalPath);
#ifdef _WIN32
        if (fi.exists()) {
            QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(fi.absoluteFilePath())});
            return;
        }
#endif
        QDesktopServices::openUrl(QUrl::fromLocalFile(fi.dir().absolutePath()));
    });

    if (task->GetProtocol() == Protocol::BitTorrent && fileIdx >= 0) {
        menu.addSeparator();
        menu.addAction(QStringLiteral("Rename..."), this, [this, task, fileIdx, storedPath]() {
            bool ok = false;
            QString newRel = QInputDialog::getText(this, QStringLiteral("Rename File"),
                QStringLiteral("New relative file path:"), QLineEdit::Normal, storedPath, &ok).trimmed();
            if (ok && !newRel.isEmpty() && DownloadManager::Instance().GetTorrentEngine()) {
                DownloadManager::Instance().GetTorrentEngine()->RenameFile(task->GetId(), fileIdx, newRel.toStdString());
                lastContentTreeFileCount_ = -1;
                UpdateContentTreeForTask(task);
            }
        });
        auto* prioMenu = menu.addMenu(QStringLiteral("Download Priority"));
        auto addPrio = [&](const QString& lbl, int val) {
            prioMenu->addAction(lbl, this, [this, task, fileIdx, val, item]() {
                ApplyTorrentFilePriority(task->GetId(), fileIdx, val);
                item->setText(3, PriorityToLabel(val));
                contentTree_->blockSignals(true);
                item->setCheckState(0, val > 0 ? Qt::Checked : Qt::Unchecked);
                contentTree_->blockSignals(false);
            });
        };
        addPrio(QStringLiteral("Do not download"), 0);
        addPrio(QStringLiteral("Normal"), 4);
        addPrio(QStringLiteral("High"), 6);
        addPrio(QStringLiteral("Maximum"), 7);
    }

    menu.exec(contentTree_->viewport()->mapToGlobal(pos));
}

void MainWindow::OnTableSelectionChanged() {
    auto selected = tableView_->selectionModel()->selectedRows();
    if (selected.isEmpty()) {
        if (genTitleLabel_) genTitleLabel_->setText(QStringLiteral("Select a download or torrent to view details"));
        if (genFileIconLabel_) genFileIconLabel_->setPixmap(IconProvider::AppLogo().pixmap(28, 28));
        if (genStatusBadge_) genStatusBadge_->setVisible(false);
        if (genStorageBadge_) genStorageBadge_->setVisible(false);
        if (genOpenFolderBtn_) genOpenFolderBtn_->setVisible(false);
        if (genCopyUrlBtn_) genCopyUrlBtn_->setVisible(false);
        if (verifyHashBtn_) verifyHashBtn_->setVisible(false);
        if (genTransferVal_) genTransferVal_->setText(QStringLiteral("--"));
        if (genSpeedVal_) genSpeedVal_->setText(QStringLiteral("--"));
        if (genEtaVal_) genEtaVal_->setText(QStringLiteral("--"));
        if (genSwarmVal_) genSwarmVal_->setText(QStringLiteral("--"));
        if (genTargetVal_) genTargetVal_->setText(QStringLiteral("--"));
        if (genSourceVal_) genSourceVal_->setText(QStringLiteral("--"));
        if (genHashVal_) genHashVal_->setText(QStringLiteral("--"));
        UpdateContentTreeForTask(nullptr);
        return;
    }

    auto task = tableModel_->GetTaskAt(proxyModel_->mapToSource(selected.first()).row());
    if (!task) return;

    auto prog = task->GetProgress();
    auto st = task->GetState();
    bool isRebuilding = (st == DownloadState::Checking && task->GetProtocol() == Protocol::DirectHttp);

    QString fileName = QString::fromStdString(task->GetFileName());
    QString targetNative = QDir::toNativeSeparators(QString::fromStdString(task->GetTargetPath()));
    QString sourceUrl = QString::fromStdString(task->GetSourceUrl());
    QString storageMode = QString::fromStdString(task->GetStorageMode());
    QString stateStr = isRebuilding ? QStringLiteral("Rebuilding...") : QString::fromStdString(DownloadStateToString(st));

    // Zero chained .arg() calls on URLs/paths so URL-encoded %5B / %5D NEVER corrupts!
    if (genFileIconLabel_) {
        genFileIconLabel_->setPixmap(IconProvider::FileIconForName(fileName, task->GetProtocol()).pixmap(28, 28));
    }
    if (genTitleLabel_) {
        QFontMetrics fm(genTitleLabel_->font());
        genTitleLabel_->setText(fm.elidedText(fileName, Qt::ElideMiddle, std::max(260, width() - 620)));
        genTitleLabel_->setToolTip(fileName);
    }
    if (genStorageBadge_) {
        genStorageBadge_->setText(storageMode.isEmpty() ? QStringLiteral("Direct") : storageMode);
        genStorageBadge_->setVisible(true);
    }
    if (genStatusBadge_) {
        genStatusBadge_->setText(stateStr);
        genStatusBadge_->setVisible(true);
    }
    if (genOpenFolderBtn_) genOpenFolderBtn_->setVisible(true);
    if (genCopyUrlBtn_) genCopyUrlBtn_->setVisible(true);
    if (verifyHashBtn_) verifyHashBtn_->setVisible(st == DownloadState::Completed && task->GetProtocol() != Protocol::BitTorrent);

    if (genTransferVal_) {
        if (isRebuilding && prog.mergeBytesTotal > 0) {
            genTransferVal_->setText(QString("%1 / %2 (%3% rebuilt)")
                .arg(TransferTableModel::FormatBytes(prog.mergeBytesCompleted),
                     TransferTableModel::FormatBytes(prog.mergeBytesTotal),
                     QString::number(prog.progressPercent, 'f', 1)));
        } else {
            uint64_t effTotal = prog.totalBytes;
            uint64_t effDone = prog.completedBytes;
            double effPct = prog.progressPercent;
            if (st == DownloadState::Seeding || st == DownloadState::Completed) {
                if (effTotal == 0 && effDone > 0) effTotal = effDone;
                if (effTotal > 0) effDone = effTotal;
                effPct = 100.0;
            }
            genTransferVal_->setText(QString("%1 / %2 (%3%)")
                .arg(TransferTableModel::FormatBytes(effDone),
                     TransferTableModel::FormatBytes(effTotal),
                     QString::number(effPct, 'f', 1)));
        }
    }
    if (genSpeedVal_) {
        if (isRebuilding) {
            genSpeedVal_->setText(QString("Disk %1").arg(TransferTableModel::FormatSpeed(prog.mergeDiskSpeedBps)));
        } else {
            genSpeedVal_->setText(QString("↓ %1   ↑ %2")
                .arg(TransferTableModel::FormatSpeed(st == DownloadState::Downloading ? prog.downloadSpeedBytesPerSec : 0),
                     TransferTableModel::FormatSpeed(prog.uploadSpeedBytesPerSec)));
        }
    }
    if (genEtaVal_) {
        int64_t eta = isRebuilding ? prog.mergeEtaSeconds : (st == DownloadState::Downloading ? prog.etaSeconds : -1);
        genEtaVal_->setText(st == DownloadState::Completed ? QStringLiteral("Completed") : TransferTableModel::FormatEta(eta));
    }

    if (genTargetVal_) {
        QFontMetrics fm(genTargetVal_->font());
        genTargetVal_->setText(fm.elidedText(targetNative, Qt::ElideMiddle, 460));
        genTargetVal_->setToolTip(targetNative);
    }
    if (genSourceVal_) {
        QFontMetrics fm(genSourceVal_->font());
        genSourceVal_->setText(fm.elidedText(sourceUrl, Qt::ElideMiddle, 460));
        genSourceVal_->setToolTip(sourceUrl);
    }

    if (task->GetProtocol() == Protocol::BitTorrent && DownloadManager::Instance().GetTorrentEngine()) {
        auto bt = DownloadManager::Instance().GetTorrentEngine();
        auto stats = bt->GetStats(task->GetId());
        if (genSwarmVal_) {
            genSwarmVal_->setText(QString("Seeds: %1 (%2) · Peers: %3 (%4) · Ratio: %5 · Active: %6")
                .arg(stats.seedCount).arg(stats.totalSeedsInSwarm)
                .arg(stats.peerCount).arg(stats.totalPeersInSwarm)
                .arg(QString::number(stats.shareRatio, 'f', 2), FormatDurationHMS(stats.activeTimeSeconds)));
        }
        if (genHashKeyLabel_) genHashKeyLabel_->setText(QStringLiteral("Info Hash v1"));
        if (genHashVal_) {
            QString pieceNote = stats.totalPieces > 0
                ? QString("  (%1 / %2 pieces)").arg(stats.completedPieces).arg(stats.totalPieces)
                : QString();
            genHashVal_->setText(QString::fromStdString(stats.infoHash.empty() ? "--" : stats.infoHash) + pieceNote);
            genHashVal_->setToolTip(QString::fromStdString(stats.infoHash));
        }

        auto peers = bt->GetPeers(task->GetId());
        peersTable_->setRowCount(static_cast<int>(peers.size()));
        for (int r = 0; r < static_cast<int>(peers.size()); ++r) {
            peersTable_->setItem(r, 0, new QTableWidgetItem(QString("%1:%2").arg(QString::fromStdString(peers[r].ip)).arg(peers[r].port)));
            peersTable_->setItem(r, 1, new QTableWidgetItem(QString::fromStdString(peers[r].client)));
            peersTable_->setItem(r, 2, new QTableWidgetItem(QString::fromStdString(peers[r].flags)));
            peersTable_->setItem(r, 3, new QTableWidgetItem(TransferTableModel::FormatSpeed(peers[r].downSpeed)));
            peersTable_->setItem(r, 4, new QTableWidgetItem(TransferTableModel::FormatSpeed(peers[r].upSpeed)));
        }
        auto trackers = bt->GetTrackers(task->GetId());
        trackersTable_->setRowCount(static_cast<int>(trackers.size()));
        for (int r = 0; r < static_cast<int>(trackers.size()); ++r) {
            trackersTable_->setItem(r, 0, new QTableWidgetItem(QString::fromStdString(trackers[r].url)));
            trackersTable_->setItem(r, 1, new QTableWidgetItem(QString::fromStdString(trackers[r].status)));
            trackersTable_->setItem(r, 2, new QTableWidgetItem(QString::number(trackers[r].seeds)));
            trackersTable_->setItem(r, 3, new QTableWidgetItem(QString::number(trackers[r].peers)));
        }
    } else {
        if (genSwarmVal_) {
            genSwarmVal_->setText(QString("%1 active socket(s)").arg(prog.activeConnections));
        }
        if (genHashKeyLabel_) genHashKeyLabel_->setText(QStringLiteral("SHA-256"));
        if (genHashVal_) {
            QString hashStr = QString::fromStdString(task->GetSha256Hash());
            genHashVal_->setText(hashStr.isEmpty() ? QStringLiteral("Not computed yet (click Verify SHA-256)") : hashStr);
            genHashVal_->setToolTip(hashStr);
        }
        if (task->GetProtocol() == Protocol::DirectHttp && DownloadManager::Instance().GetDirectDownloader()) {
            auto segs = DownloadManager::Instance().GetDirectDownloader()->GetSegments(task->GetId());
            inspectorConnsLabel_->setText(QString("Active Segments: %1 · Mode: %2").arg(segs.size()).arg(storageMode));
            if (inspectorSegmentMap_) inspectorSegmentMap_->SetSegments(prog.totalBytes, segs);
            if (inspectorSegTable_) {
                inspectorSegTable_->setRowCount(static_cast<int>(segs.size()));
                for (int r = 0; r < static_cast<int>(segs.size()); ++r) {
                    const auto& s = segs[r];
                    inspectorSegTable_->setItem(r, 0, new QTableWidgetItem(QString("#%1").arg(s.index + 1)));
                    inspectorSegTable_->setItem(r, 1, new QTableWidgetItem(QString("%1 - %2").arg(s.startByte).arg(s.endByte)));
                    inspectorSegTable_->setItem(r, 2, new QTableWidgetItem(TransferTableModel::FormatBytes(s.Downloaded())));
                    QString sTxt = s.isCompleted ? QStringLiteral("Completed")
                                 : s.isActive ? QString("%1 (%2)").arg(TransferTableModel::FormatSpeed(s.speedBytesPerSec), QString::fromStdString(s.statusText))
                                              : QString::fromStdString(s.statusText);
                    inspectorSegTable_->setItem(r, 3, new QTableWidgetItem(sTxt));
                }
            }
        }
    }

    UpdateContentTreeForTask(task);
}

void MainWindow::OnTableCustomContextMenu(const QPoint& pos) {
    QModelIndex proxyIdx = tableView_->indexAt(pos);
    QMenu menu(this);

    if (proxyIdx.isValid()) {
        auto task = tableModel_->GetTaskAt(proxyModel_->mapToSource(proxyIdx).row());
        if (task) {
            if (task->GetState() == DownloadState::Completed) {
                menu.addAction(QStringLiteral("Open File"), this, [this, task]() { OpenDownloadedFile(task); });
            }
            menu.addAction(IconProvider::Folder(), QStringLiteral("Open Destination Folder"), this, [task]() {
                QFileInfo fi(QString::fromStdString(task->GetTargetPath()));
#ifdef _WIN32
                if (fi.exists()) {
                    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(fi.absoluteFilePath())});
                    return;
                }
#endif
                QDesktopServices::openUrl(QUrl::fromLocalFile(fi.dir().absolutePath()));
            });
            menu.addAction(QStringLiteral("Show Live Progress Window"), this, [this, task]() { ShowProgressDialog(task->GetId()); });
            menu.addSeparator();
            menu.addAction(IconProvider::Start(), QStringLiteral("Start / Resume"), this, SLOT(OnStartClicked()));
            if (task->GetProtocol() == Protocol::BitTorrent) {
                menu.addAction(IconProvider::Start(), QStringLiteral("Force Start"), this, [task]() {
                    if (auto bt = DownloadManager::Instance().GetTorrentEngine()) bt->ForceStart(task->GetId());
                });
            }
            menu.addAction(IconProvider::Pause(), QStringLiteral("Pause"), this, SLOT(OnPauseClicked()));
            menu.addAction(IconProvider::Stop(), QStringLiteral("Stop"), this, SLOT(OnStopClicked()));

            if (task->GetProtocol() == Protocol::DirectHttp) {
                menu.addAction(IconProvider::Refresh(), QStringLiteral("Refresh Download Address..."), this, SLOT(OnRefreshUrlClicked()));
            }
            if (task->GetProtocol() == Protocol::BitTorrent) {
                menu.addSeparator();
                menu.addAction(QStringLiteral("Set Location..."), this, [this, task]() {
                    QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Set Torrent Location"),
                                                                    QString::fromStdString(task->GetTargetPath()));
                    if (!dir.isEmpty() && DownloadManager::Instance().GetTorrentEngine()) {
                        DownloadManager::Instance().GetTorrentEngine()->MoveStorage(task->GetId(), dir.toStdString());
                        OnTableSelectionChanged();
                    }
                });
                menu.addAction(QStringLiteral("Rename..."), this, [this, task]() {
                    bool ok = false;
                    QString newName = QInputDialog::getText(this, QStringLiteral("Rename Torrent"),
                        QStringLiteral("Display name:"), QLineEdit::Normal,
                        QString::fromStdString(task->GetFileName()), &ok).trimmed();
                    if (ok && !newName.isEmpty()) {
                        task->SetFileName(newName.toStdString());
                        if (Database::Instance().IsOpen()) Database::Instance().SaveTask(task);
                        RefreshTasksFromDatabase();
                    }
                });
                menu.addAction(QStringLiteral("Edit Trackers..."), this, [this, task]() {
                    auto bt = DownloadManager::Instance().GetTorrentEngine();
                    if (!bt) return;
                    auto trs = bt->GetTrackers(task->GetId());
                    QStringList lines;
                    for (const auto& t : trs) lines << QString::fromStdString(t.url);
                    bool ok = false;
                    QString edited = QInputDialog::getMultiLineText(this, QStringLiteral("Edit Trackers"),
                        QStringLiteral("One tracker URL per line:"), lines.join('\n'), &ok);
                    if (ok) {
                        std::vector<std::string> urls;
                        for (const QString& ln : edited.split('\n', Qt::SkipEmptyParts)) {
                            QString t = ln.trimmed();
                            if (!t.isEmpty()) urls.push_back(t.toStdString());
                        }
                        bt->SetTrackers(task->GetId(), urls);
                    }
                });
                menu.addAction(QStringLiteral("Force Recheck"), this, [task]() {
                    if (auto bt = DownloadManager::Instance().GetTorrentEngine()) bt->ForceRecheck(task->GetId());
                });
                menu.addAction(QStringLiteral("Force Reannounce"), this, [task]() {
                    if (auto bt = DownloadManager::Instance().GetTorrentEngine()) bt->ForceReannounce(task->GetId());
                });
                menu.addAction(QStringLiteral("Export .torrent..."), this, [this, task]() {
                    QString out = QFileDialog::getSaveFileName(this, QStringLiteral("Export Torrent File"),
                        QString::fromStdString(task->GetFileName()) + QStringLiteral(".torrent"),
                        QStringLiteral("Torrent Files (*.torrent)"));
                    if (!out.isEmpty() && DownloadManager::Instance().GetTorrentEngine()) {
                        DownloadManager::Instance().GetTorrentEngine()->ExportTorrentFile(task->GetId(), out.toStdString());
                    }
                });

                auto* copyMenu = menu.addMenu(QStringLiteral("Copy"));
                copyMenu->addAction(QStringLiteral("Name"), this, [task]() {
                    QApplication::clipboard()->setText(QString::fromStdString(task->GetFileName()));
                });
                copyMenu->addAction(QStringLiteral("Info Hash v1"), this, [task]() {
                    if (auto bt = DownloadManager::Instance().GetTorrentEngine()) {
                        QApplication::clipboard()->setText(QString::fromStdString(bt->GetStats(task->GetId()).infoHash));
                    }
                });
                copyMenu->addAction(QStringLiteral("Magnet Link"), this, [task]() {
                    if (auto bt = DownloadManager::Instance().GetTorrentEngine()) {
                        QString mag = QString::fromStdString(bt->GetMagnetUri(task->GetId()));
                        QApplication::clipboard()->setText(mag.isEmpty() ? QString::fromStdString(task->GetSourceUrl()) : mag);
                    }
                });
                copyMenu->addAction(QStringLiteral("Content Path"), this, [task]() {
                    QApplication::clipboard()->setText(QDir::toNativeSeparators(QString::fromStdString(task->GetTargetPath())));
                });
            } else {
                menu.addSeparator();
                menu.addAction(QStringLiteral("Copy Download URL"), this, [task]() {
                    QApplication::clipboard()->setText(QString::fromStdString(task->GetSourceUrl()));
                });
            }

            if (task->GetState() == DownloadState::Completed && task->GetProtocol() != Protocol::BitTorrent) {
                menu.addAction(IconProvider::Shield(), QStringLiteral("Verify SHA-256 Checksum"), this, SLOT(OnVerifyHashClicked()));
            }
            menu.addSeparator();
            // Single clean qBittorrent-style Remove action (dialog has lockable disk-delete checkbox)
            menu.addAction(IconProvider::Remove(), QStringLiteral("Remove... (Del)"), this, SLOT(OnDeleteClicked()));
            menu.addSeparator();
        }
    }

    menu.addAction(QStringLiteral("Remove All Completed"), this, SLOT(OnRemoveCompletedClicked()));
    menu.addAction(QStringLiteral("Remove All Failed"), this, SLOT(OnRemoveFailedClicked()));
    menu.exec(tableView_->viewport()->mapToGlobal(pos));
}

void MainWindow::ShowProgressDialog(const TaskId& taskId) {
    QString key = QString::fromStdString(taskId);
    if (activeProgressDialogs_.contains(key) && activeProgressDialogs_[key]) {
        ForceBringWindowToFront(activeProgressDialogs_[key]);
        return;
    }
    auto* dlg = new DownloadProgressDialog(taskId, nullptr);
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    activeProgressDialogs_[key] = dlg;
    connect(dlg, &DownloadProgressDialog::MinimizeToTrayRequested, this, [this](const TaskId& tid) {
        if (trayIcon_ && trayIcon_->isVisible()) {
            auto t = DownloadManager::Instance().GetTask(tid);
            QString fn = t ? QString::fromStdString(t->GetFileName()) : QStringLiteral("Download");
            trayIcon_->showMessage(QStringLiteral("Download Running in Background"),
                                   QString("%1 continues downloading. Use the Active Downloads tray icon to reopen.").arg(fn),
                                   QSystemTrayIcon::Information, 2200);
        }
    });
    ForceBringWindowToFront(dlg);
}

void MainWindow::ShowCompleteDialog(const TaskId& taskId) {
    QString key = QString::fromStdString(taskId);
    // Auto-close the task's DownloadProgressDialog so it never lingers behind Download Complete!
    if (activeProgressDialogs_.contains(key)) {
        if (auto pDlg = activeProgressDialogs_[key]) {
            pDlg->deleteLater();
        }
        activeProgressDialogs_.remove(key);
    }

    if (completedDialogShown_.contains(key)) return;
    completedDialogShown_.insert(key);

    auto task = DownloadManager::Instance().GetTask(taskId);
    if (!task) return;

    auto* dlg = new DownloadCompleteDialog(
        QString::fromStdString(task->GetSourceUrl()),
        QString::fromStdString(task->GetTargetPath()),
        task->GetProgress().totalBytes,
        nullptr);
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    ForceBringWindowToFront(dlg);
}

void MainWindow::OpenDownloadedFile(const DownloadTaskPtr& task) {
    if (!task) return;
    QFileInfo fi(QString::fromStdString(task->GetTargetPath()));
    if (fi.exists()) QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()));
}

void MainWindow::UpdateStatusBarSummary() {
    auto tasks = DownloadManager::Instance().GetAllTasks();
    uint64_t totalDown = 0;
    uint64_t totalUp = 0;
    int activeCount = 0;
    int activeDownloadCount = 0;
    int pausedCount = 0;
    std::vector<DownloadTaskPtr> activeDownloadsTrayList;

    for (const auto& t : tasks) {
        if (!t) continue;
        auto st = t->GetState();
        auto p = t->GetProgress();
        if (st == DownloadState::Downloading || st == DownloadState::Connecting ||
            st == DownloadState::Seeding || st == DownloadState::Checking ||
            st == DownloadState::FetchingMetadata) {
            ++activeCount;
            // Dedicated Active-Downloads Tray ONLY displays transfers actively downloading / rebuilding / fetching metadata (NEVER completed/seeding torrents!)
            if (st != DownloadState::Seeding) {
                ++activeDownloadCount;
                activeDownloadsTrayList.push_back(t);
            }
            // Exclude Checking (exFAT disk rebuild) from network download speed totals!
            if (st == DownloadState::Downloading) {
                totalDown += p.downloadSpeedBytesPerSec;
            }
            if (st == DownloadState::Downloading || st == DownloadState::Seeding) {
                totalUp += p.uploadSpeedBytesPerSec;
            }
        } else if (st == DownloadState::Paused) {
            ++pausedCount;
        }
    }

    if (activeCount > 0) {
        if (segmentDelegate_) segmentDelegate_->StepAnimation();
        if (tableView_) tableView_->viewport()->update();
        if (inspectorSpeedGraph_) {
            inspectorSpeedGraph_->SetStatusLabel(QString());
            inspectorSpeedGraph_->PushSample(totalDown, totalUp);
        }
        if (inspectorSegmentMap_) inspectorSegmentMap_->StepAnimation();
        OnTableSelectionChanged();

        // Live-refresh STORAGE panel every ~1.8s (4 ticks) while downloads/merges are actively writing to disk!
        if (++storageTickCounter_ >= 4) {
            storageTickCounter_ = 0;
            UpdateStorageHealthCard();
        }
    } else if (inspectorSpeedGraph_) {
        inspectorSpeedGraph_->SetStatusLabel(QStringLiteral("Idle · 0 B/s"));
    }

    UpdateActiveDownloadsTray(activeDownloadsTrayList);
    UpdateSidebarCounts();

    connStatusLabel_->setText(ipcBridgeListening_ ? QStringLiteral("Browser Bridge: Ready") : QStringLiteral("Browser Bridge: Offline"));
    connStatusLabel_->setStyleSheet(ipcBridgeListening_ ? QStringLiteral("padding: 0 8px; color: #34D399;") : QStringLiteral("padding: 0 8px; color: #FB7185;"));
    statusActiveCountLabel_->setText(QString("Active: %1 | Total: %2").arg(activeCount).arg(tasks.size()));

    uint64_t gLim = static_cast<uint64_t>(std::max<int64_t>(0, Config::Instance().GetInt("network.global_download_limit", 0)));
    statusLimitLabel_->setText(gLim > 0 ? QString("Limit: %1/s").arg(TransferTableModel::FormatBytes(gLim)) : QStringLiteral("Limit: Max"));
    statusDownloadSpeedLabel_->setText(QString("↓ %1").arg(TransferTableModel::FormatSpeed(totalDown)));
    statusUploadSpeedLabel_->setText(QString("↑ %1").arg(TransferTableModel::FormatSpeed(totalUp)));

    if (trayIcon_) {
        if (activeDownloadCount > 0) {
            trayIcon_->setIcon(QIcon(QStringLiteral(":/icons/tray_active.png")));
            trayIcon_->setToolTip(QString("DOPE \u2014 %1 downloading · ↓ %2")
                .arg(activeDownloadCount).arg(TransferTableModel::FormatSpeed(totalDown)));
        } else if (activeCount > 0) {
            trayIcon_->setIcon(QIcon(QStringLiteral(":/icons/tray_active.png")));
            trayIcon_->setToolTip(QString("DOPE \u2014 %1 seeding · ↑ %2")
                .arg(activeCount).arg(TransferTableModel::FormatSpeed(totalUp)));
        } else if (pausedCount > 0) {
            trayIcon_->setIcon(QIcon(QStringLiteral(":/icons/tray_paused.png")));
            trayIcon_->setToolTip(QString("DOPE \u2014 %1 paused").arg(pausedCount));
        } else {
            trayIcon_->setIcon(QIcon(QStringLiteral(":/icons/tray_idle.png")));
            trayIcon_->setToolTip(QStringLiteral("DOPE Download Manager \u2014 Idle"));
        }
    }
}

void MainWindow::WireEngineEvents() {
    auto& bus = EventBus::Instance();

    bus.Subscribe<TaskAddedEvent>([this](const TaskAddedEvent& ev) {
        QMetaObject::invokeMethod(this, [this, task = ev.task]() {
            tableModel_->AddTask(task);
            UpdateSidebarCounts();
            UpdateEmptyStateVisibility();
            if (logTextEdit_) {
                logTextEdit_->appendPlainText(QString("[%1] Added: %2")
                    .arg(QDateTime::currentDateTime().toString("hh:mm:ss"),
                         QString::fromStdString(task->GetFileName())));
            }
        }, Qt::QueuedConnection);
    });

    bus.Subscribe<TaskRemovedEvent>([this](const TaskRemovedEvent& ev) {
        QMetaObject::invokeMethod(this, [this, id = ev.taskId]() {
            QString key = QString::fromStdString(id);
            if (activeProgressDialogs_.contains(key)) {
                if (auto d = activeProgressDialogs_[key]) d->deleteLater();
                activeProgressDialogs_.remove(key);
            }
            tableModel_->RemoveTask(id);
            UpdateSidebarCounts();
            UpdateEmptyStateVisibility();
            UpdateStorageHealthCard();
        }, Qt::QueuedConnection);
    });

    bus.Subscribe<TaskStateChangedEvent>([this](const TaskStateChangedEvent& ev) {
        QMetaObject::invokeMethod(this, [this, id = ev.taskId, ns = ev.newState]() {
            tableModel_->UpdateTaskState(id, ns);
            UpdateSidebarCounts();
            if (ns == DownloadState::Completed) {
                UpdateStorageHealthCard();
                if (Config::Instance().GetBool("ui.show_complete_dialog", true)) {
                    ShowCompleteDialog(id);
                } else {
                    QString key = QString::fromStdString(id);
                    if (activeProgressDialogs_.contains(key)) {
                        if (auto pDlg = activeProgressDialogs_[key]) pDlg->deleteLater();
                        activeProgressDialogs_.remove(key);
                    }
                }
            } else if (ns == DownloadState::Seeding) {
                QString key = QString::fromStdString(id);
                if (activeProgressDialogs_.contains(key)) {
                    if (auto pDlg = activeProgressDialogs_[key]) pDlg->deleteLater();
                    activeProgressDialogs_.remove(key);
                }
                UpdateStorageHealthCard();
                UpdateStatusBarSummary();
                if (trayIcon_ && trayIcon_->isVisible()) {
                    auto t = DownloadManager::Instance().GetTask(id);
                    QString fn = t ? QString::fromStdString(t->GetFileName()) : QStringLiteral("Torrent");
                    trayIcon_->showMessage(QStringLiteral("Torrent Download Finished"),
                                           QString("%1 finished downloading and is now seeding.").arg(fn),
                                           QSystemTrayIcon::Information, 3500);
                }
            }
        }, Qt::QueuedConnection);
    });

    bus.Subscribe<TaskProgressUpdatedEvent>([this](const TaskProgressUpdatedEvent& ev) {
        QMetaObject::invokeMethod(this, [this, id = ev.taskId, prog = ev.progress]() {
            tableModel_->UpdateTaskProgress(id, prog);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::SetupBrowserBridge() {
    // Pass nullptr Qt parent so std::shared_ptr inside DownloadManager has sole ownership (prevents double-free on exit!)
    auto bridge = std::make_shared<NamedPipeBridge>(nullptr);
    bridge->StartListening([this](const BrowserDownloadRequest& req) {
        QMetaObject::invokeMethod(this, [this, req]() {
            QString defaultDl = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + "/DOPE";
            std::string baseSaveDir = Config::Instance().GetString("downloads.default_path", defaultDl.toStdString());
            QString suggestedName = QString::fromStdString(req.suggestedFileName.empty() ? "download.bin" : req.suggestedFileName);
            QString urlQ = QString::fromStdString(req.url);
            QString urlLow = urlQ.toLower();
            bool needsStreamMuxer = req.isYouTube || !req.masterUrl.empty() || !req.audioUrl.empty() ||
                                    urlLow.contains(QStringLiteral(".m3u8")) ||
                                    urlLow.contains(QStringLiteral(".mpd")) ||
                                    urlLow.contains(QStringLiteral("/dash/")) ||
                                    urlLow.contains(QStringLiteral("youtube.com")) ||
                                    urlLow.contains(QStringLiteral("youtu.be")) ||
                                    urlLow.contains(QStringLiteral("googlevideo.com")) ||
                                    urlLow.contains(QStringLiteral("dailymotion.com")) ||
                                    urlLow.contains(QStringLiteral("facebook.com/reel")) ||
                                    urlLow.contains(QStringLiteral("facebook.com/watch")) ||
                                    urlLow.contains(QStringLiteral("fb.watch/"));
            bool isMediaCategory = req.isMediaStream || needsStreamMuxer;

            auto spawnTask = [this, req, needsStreamMuxer](const QString& finalDest, const QString& finalName,
                                                           bool startNow, uint32_t selectedConns, const QString& specTempPath,
                                                           const DownloadTask::CachedHttpProbe& cachedProbe) {
                // Direct progressive MP4/WebM/M4A links go straight through native C++ DirectDownloader
                // (instant ~150ms multi-connection start instead of 3-5s yt-dlp cold boot!).
                Protocol proto = needsStreamMuxer ? Protocol::MediaStream : Protocol::DirectHttp;
                auto task = DownloadManager::Instance().CreateTask(proto, req.url, finalDest.toStdString());
                if (!task) return;
                task->SetFileName(finalName.toStdString());
                if (!req.referrer.empty()) task->SetReferrer(req.referrer);
                if (!req.cookies.empty()) task->SetCookies(req.cookies);
                if (!req.userAgent.empty()) task->SetUserAgent(req.userAgent);
                if (!req.masterUrl.empty()) task->SetMasterUrl(req.masterUrl);
                if (!req.audioUrl.empty()) task->SetAudioUrl(req.audioUrl);
                if (selectedConns > 0) task->SetMaxConnections(selectedConns);
                if (!specTempPath.isEmpty()) task->SetSpeculativeTempPath(specTempPath.toStdString());
                if (cachedProbe.valid) task->SetCachedProbe(cachedProbe);
                if (req.contentLength > 0) {
                    TaskProgress p = task->GetProgress();
                    p.totalBytes = req.contentLength;
                    task->SetProgress(p);
                } else if (cachedProbe.valid && cachedProbe.totalBytes > 0) {
                    TaskProgress p = task->GetProgress();
                    p.totalBytes = cachedProbe.totalBytes;
                    task->SetProgress(p);
                }
                if (Database::Instance().IsOpen()) Database::Instance().SaveTask(task);

                if (startNow) {
                    if (proto == Protocol::MediaStream && DownloadManager::Instance().GetStreamDownloader()) {
                        DownloadManager::Instance().GetStreamDownloader()->Start(task, req.quality);
                    } else {
                        DownloadManager::Instance().StartTask(task->GetId());
                    }
                    if (Config::Instance().GetBool("ui.show_progress_dialog", true)) {
                        ShowProgressDialog(task->GetId());
                    }
                }
            };

            if (Config::Instance().GetBool("ui.confirm_browser_download", true)) {
                // Non-modal + Win32 foreground activation: closes instantaneously on first X click and ALWAYS pops above Brave!
                // Pass needsStreamMuxer (not isMediaCategory) so direct .mp4/.webm files ALSO pre-probe & pre-fetch for 0ms start!
                auto* confirmDlg = new DownloadConfirmDialog(urlQ, suggestedName, QString::fromStdString(baseSaveDir),
                                                             needsStreamMuxer, req.contentLength,
                                                             QString::fromStdString(req.quality),
                                                             QString::fromStdString(req.mediaFormat), nullptr,
                                                             req.referrer, req.cookies, req.userAgent);
                confirmDlg->setAttribute(Qt::WA_DeleteOnClose, true);
                connect(confirmDlg, &QDialog::accepted, this, [confirmDlg, spawnTask]() {
                    if (!confirmDlg->ShouldConfirmFutureDownloads()) {
                        Config::Instance().SetBool("ui.confirm_browser_download", false);
                        if (Database::Instance().IsOpen()) Database::Instance().SetConfigValue("ui.confirm_browser_download", "0");
                    }
                    QString specPath = confirmDlg->ShouldStartImmediately() ? confirmDlg->TakeSpeculativeTempPath() : QString();
                    auto cachedProbe = confirmDlg->ShouldStartImmediately() ? confirmDlg->GetCachedProbe() : DownloadTask::CachedHttpProbe{};
                    spawnTask(confirmDlg->GetDestinationPath(), confirmDlg->GetFileName(),
                              confirmDlg->ShouldStartImmediately(), confirmDlg->GetSelectedConnections(), specPath, cachedProbe);
                });
                ForceBringWindowToFront(confirmDlg);
            } else {
                QString catDir = ResolveCategoryFolder(QString::fromStdString(baseSaveDir), suggestedName, isMediaCategory);
                spawnTask(catDir + "/" + suggestedName, suggestedName, true, 0, QString(), DownloadTask::CachedHttpProbe{});
            }
        }, Qt::QueuedConnection);
    });
    ipcBridgeListening_ = true;

    bridge->SetShowMainCallback([this]() {
        QMetaObject::invokeMethod(this, [this]() { ShowMainWindowFromTray(); }, Qt::QueuedConnection);
    });

    bridge->SetTorrentCallback([this](const std::string& source) {
        QMetaObject::invokeMethod(this, [this, source]() {
            AddTorrentSource(QString::fromStdString(source));
        }, Qt::QueuedConnection);
    });

    bridge->SetDialogCallback([this](const std::string& title, const std::string& tabUrl, const std::vector<MediaStreamCandidate>& streams) {
        QMetaObject::invokeMethod(this, [this, title, tabUrl, streams]() {
            // Non-modal + Win32 foreground activation so Media Inspector always pops above Brave immediately!
            auto* dlg = new MediaSelectionDialog(title, tabUrl, streams, nullptr);
            dlg->setAttribute(Qt::WA_DeleteOnClose, true);
            connect(dlg, &QDialog::accepted, this, [this, dlg, tabUrl]() {
                auto sel = dlg->GetSelectedStream();
                QString dest = dlg->GetDestinationPath();
                std::string dlUrl = !sel.masterUrl.empty() ? sel.masterUrl : sel.url;
                auto task = DownloadManager::Instance().CreateTask(Protocol::MediaStream, dlUrl, dest.toStdString());
                if (task) {
                    task->SetMasterUrl(sel.masterUrl);
                    task->SetAudioUrl(sel.audioUrl);
                    task->SetReferrer(sel.referer.empty() ? tabUrl : sel.referer);
                    if (dlg->ShouldStartImmediately() && DownloadManager::Instance().GetStreamDownloader()) {
                        DownloadManager::Instance().GetStreamDownloader()->Start(task, sel.quality);
                        ShowProgressDialog(task->GetId());
                    }
                }
            });
            ForceBringWindowToFront(dlg);
        }, Qt::QueuedConnection);
    });

    DownloadManager::Instance().SetBrowserBridge(bridge);
    UpdateStatusBarSummary();

    // Process only fresh (< 60s) offline pending downloads, deduplicated by URL
    QString defaultData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QString pendingPath = QString::fromStdString(Config::Instance().GetString("app.data_dir", defaultData.toStdString())) + "/pending_downloads.json";
    QFile pFile(pendingPath);
    if (pFile.exists() && pFile.open(QIODevice::ReadOnly)) {
        QJsonDocument pDoc = QJsonDocument::fromJson(pFile.readAll());
        pFile.close();
        pFile.remove();
        if (pDoc.isArray()) {
            qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            QSet<QString> seenUrls;
            for (const auto& item : pDoc.array()) {
                if (!item.isObject()) continue;
                QJsonObject obj = item.toObject();
                qint64 queuedAt = obj.value("queued_at").toInteger(0);
                if (queuedAt <= 0 || (nowMs - queuedAt) > 60000) continue;
                QString uQ = obj.value("url").toString().trimmed();
                if (uQ.isEmpty() || seenUrls.contains(uQ)) continue;
                seenUrls.insert(uQ);

                std::string u = uQ.toStdString();
                std::string fn = obj.value("fileName").toString().toStdString();
                std::string ref = obj.value("referer").toString().toStdString();
                std::string ck = obj.value("cookies").toString().toStdString();
                std::string ua = obj.value("userAgent").toString().toStdString();
                QString defaultDl = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + "/DOPE";
                std::string baseSaveDir = Config::Instance().GetString("downloads.default_path", defaultDl.toStdString());
                std::string cleanFn = fn.empty() ? "download.bin" : fn;
                bool isMedia = (u.find("youtube.com") != std::string::npos || u.find("googlevideo.com") != std::string::npos);
                QString catDir = ResolveCategoryFolder(QString::fromStdString(baseSaveDir), QString::fromStdString(cleanFn), isMedia);
                std::string dest = (catDir + "/" + QString::fromStdString(cleanFn)).toStdString();
                auto task = DownloadManager::Instance().CreateTask(isMedia ? Protocol::MediaStream : Protocol::DirectHttp, u, dest);
                if (task) {
                    if (!fn.empty()) task->SetFileName(fn);
                    if (!ref.empty()) task->SetReferrer(ref);
                    if (!ck.empty()) task->SetCookies(ck);
                    if (!ua.empty()) task->SetUserAgent(ua);
                    DownloadManager::Instance().StartTask(task->GetId());
                }
            }
        }
    }
}

} // namespace dope::ui
