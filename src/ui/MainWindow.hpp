#pragma once

#include <QMainWindow>
#include <QTableView>
#include <QListWidget>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTreeWidget>
#include <QLineEdit>
#include <QLabel>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QTableWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QTimer>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QPixmap>
#include "TransferTableModel.hpp"
#include "TransferFilterProxyModel.hpp"
#include "widgets/SpeedGraphWidget.hpp"
#include "widgets/SegmentMapWidget.hpp"

namespace dope::ui {

class DownloadProgressDialog;
class SegmentDelegate;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    void AddTorrentSource(const QString& source);
    void AddDownloadUrl(const QString& url);
    void ApplyTheme(const QString& themeName);
    void RefreshTasksFromDatabase();

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private slots:
    void OnAddUrlClicked();
    void OnAddTorrentClicked();
    void OnStartClicked();
    void OnPauseClicked();
    void OnResumeClicked();
    void OnStopClicked();
    void OnDeleteClicked();
    void OnDeleteWithFilesClicked();
    void OnRemoveCompletedClicked();
    void OnRemoveFailedClicked();
    void OnRefreshUrlClicked();
    void OnVerifyHashClicked();
    void OnSettingsClicked();
    void OnAboutClicked();
    void OnCheckForUpdatesClicked();

    void OnSearchTextChanged(const QString& text);
    void OnSidebarItemSelected(QListWidgetItem* current);
    void OnTableSelectionChanged();
    void OnTableCustomContextMenu(const QPoint& pos);
    void OnContentTreeContextMenu(const QPoint& pos);

private:
    void SetupUi();
    void SetupMenuBar();
    void SetupToolBar();
    void SetupSidebar();
    void SetupDownloadTable();
    void SetupInspectorPanel();
    void SetupStatusBar();
    void SetupSystemTray();
    void SetupBrowserBridge();
    void WireEngineEvents();

    void ShowMainWindowFromTray();
    void ShowProgressDialog(const TaskId& taskId);
    void ShowCompleteDialog(const TaskId& taskId);
    void OpenDownloadedFile(const DownloadTaskPtr& task);
    void UpdateStatusBarSummary();
    void UpdateActiveDownloadsTray(const std::vector<DownloadTaskPtr>& activeTasks);
    void UpdateSidebarCounts();
    void UpdateStorageHealthCard();
    void UpdateEmptyStateVisibility();
    void RefreshThemeIcons();
    void UpdateContentTreeForTask(const DownloadTaskPtr& task);
    void PromptDeleteSelected(bool precheckDeleteDisk);
    void ApplyTorrentFilePriority(const TaskId& taskId, int fileIndex, int priority);
    void CheckForUpdatesAsync(bool manualTrigger);

    // Sidebar
    QWidget* sidebarContainer_{nullptr};
    QListWidget* sidebarList_{nullptr};
    QWidget* storageDrivesHost_{nullptr};
    QVBoxLayout* storageDrivesLayout_{nullptr};
    int storageTickCounter_{0};

    // Main Table / Empty State
    QStackedWidget* tableStack_{nullptr};
    QWidget* emptyStateWidget_{nullptr};
    QLabel* emptyIllustrationLabel_{nullptr};
    QTableView* tableView_{nullptr};
    TransferTableModel* tableModel_{nullptr};
    TransferFilterProxyModel* proxyModel_{nullptr};
    SegmentDelegate* segmentDelegate_{nullptr};

    // Inspector — Redesigned Studio General Info + Hierarchical Content Tree
    QTabWidget* inspectorTabs_{nullptr};
    QWidget* generalPanelWidget_{nullptr};
    QLabel* genFileIconLabel_{nullptr};
    QLabel* genTitleLabel_{nullptr};
    QLabel* genStatusBadge_{nullptr};
    QLabel* genStorageBadge_{nullptr};
    QLabel* genTransferVal_{nullptr};
    QLabel* genSpeedVal_{nullptr};
    QLabel* genEtaVal_{nullptr};
    QLabel* genSwarmVal_{nullptr};
    QLabel* genTargetVal_{nullptr};
    QLabel* genSourceVal_{nullptr};
    QLabel* genHashKeyLabel_{nullptr};
    QLabel* genHashVal_{nullptr};
    QPushButton* genOpenFolderBtn_{nullptr};
    QPushButton* genCopyUrlBtn_{nullptr};
    QPushButton* verifyHashBtn_{nullptr};

    QLabel* inspectorConnsLabel_{nullptr};
    SegmentMapWidget* inspectorSegmentMap_{nullptr};
    QTableWidget* inspectorSegTable_{nullptr};
    SpeedGraphWidget* inspectorSpeedGraph_{nullptr};
    QTableWidget* peersTable_{nullptr};
    QTableWidget* trackersTable_{nullptr};

    QTreeWidget* contentTree_{nullptr};
    QLineEdit* contentFilterEdit_{nullptr};
    TaskId lastContentTreeTaskId_;
    int lastContentTreeFileCount_{-1};

    QPlainTextEdit* logTextEdit_{nullptr};
    QLineEdit* searchEdit_{nullptr};
    QTimer* inspectorTimer_{nullptr};

    // Toolbar controls
    QToolButton* tbAddUrlBtn_{nullptr};
    QToolButton* tbTorrentBtn_{nullptr};
    QToolButton* tbStartBtn_{nullptr};
    QToolButton* tbPauseBtn_{nullptr};
    QToolButton* tbStopBtn_{nullptr};
    QToolButton* tbRemoveBtn_{nullptr};
    QToolButton* speedLimitBtn_{nullptr};
    QToolButton* tbSettingsBtn_{nullptr};
    QPushButton* emptyAddUrlBtn_{nullptr};
    QPushButton* emptyAddTorBtn_{nullptr};

    // Status bar widgets
    QLabel* versionStatusLabel_{nullptr};
    QLabel* connStatusLabel_{nullptr};
    QLabel* statusDownloadSpeedLabel_{nullptr};
    QLabel* statusUploadSpeedLabel_{nullptr};
    QLabel* statusActiveCountLabel_{nullptr};
    QLabel* statusLimitLabel_{nullptr};

    // System Tray & Dedicated Active-Downloads Tray Icon
    QSystemTrayIcon* trayIcon_{nullptr};
    QSystemTrayIcon* activeDownloadsTrayIcon_{nullptr};
    QMenu* activeDownloadsTrayMenu_{nullptr};
    int lastTrayProgressBucket_{-1};
    bool isQuitting_{false};
    bool trayNoticeShown_{false};
    bool ipcBridgeListening_{false};
    QHash<QString, QPointer<DownloadProgressDialog>> activeProgressDialogs_;
    QSet<QString> completedDialogShown_;

    QString currentFilterCategory_{"All Downloads"};
};

} // namespace dope::ui
