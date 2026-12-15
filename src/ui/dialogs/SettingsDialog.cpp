#include "SettingsDialog.hpp"
#include "common/Config.hpp"
#include "common/Version.hpp"
#include "core/DownloadManager.hpp"
#include "db/Database.hpp"
#include "ui/IconProvider.hpp"
#include "ui/Translations.hpp"
#include "ui/Win32Chrome.hpp"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QPushButton>
#include <QFileDialog>
#include <QLabel>
#include <QGroupBox>
#include <QProcess>
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QMessageBox>

namespace dope::ui {

SettingsDialog::SettingsDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("DOPE Preferences — %1").arg(QStringLiteral(DOPE_VERSION_TAG)));
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::WindowMinimizeButtonHint);
    setMinimumSize(640, 480);
    resize(680, 520);

    bool dark = Config::Instance().GetString("ui.theme", "obsidian") != "paper";
    ApplyNativeTitleBarTheme(this, dark);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(12);
    mainLayout->setContentsMargins(16, 16, 16, 16);

    tabs_ = new QTabWidget(this);

    auto* genPage = new QWidget(this);
    SetupGeneralTab(genPage);
    tabs_->addTab(genPage, tr("General"));

    auto* dlPage = new QWidget(this);
    SetupDownloadsTab(dlPage);
    tabs_->addTab(dlPage, tr("Storage"));

    auto* connPage = new QWidget(this);
    SetupConnectionsTab(connPage);
    tabs_->addTab(connPage, tr("Speed & Sockets"));

    auto* catPage = new QWidget(this);
    SetupCategoriesTab(catPage);
    tabs_->addTab(catPage, tr("Categories"));

    auto* btPage = new QWidget(this);
    SetupBitTorrentTab(btPage);
    tabs_->addTab(btPage, tr("BitTorrent"));

    auto* browserPage = new QWidget(this);
    SetupBrowserTab(browserPage);
    tabs_->addTab(browserPage, tr("Browsers"));

    auto* aboutPage = new QWidget(this);
    SetupAboutTab(aboutPage);
    tabs_->addTab(aboutPage, tr("About"));

    mainLayout->addWidget(tabs_, 1);

    auto* btnLayout = new QHBoxLayout();
    btnLayout->addStretch();

    auto* cancelBtn = new QPushButton(tr("Cancel"), this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    auto* saveBtn = new QPushButton(tr("Save & Apply"), this);
    saveBtn->setObjectName("primaryButton");
    saveBtn->setDefault(true);
    connect(saveBtn, &QPushButton::clicked, this, [this]() {
        SaveSettings();
        accept();
    });

    btnLayout->addWidget(cancelBtn);
    btnLayout->addWidget(saveBtn);
    mainLayout->addLayout(btnLayout);

    LoadSettings();
}

void SettingsDialog::SetupGeneralTab(QWidget* page) {
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(10);

    auto* themeRow = new QHBoxLayout();
    themeRow->addWidget(new QLabel(tr("Interface Theme:"), page));
    themeCombo_ = new QComboBox(page);
    themeCombo_->addItem(tr("Obsidian Studio (Dark)"), QStringLiteral("obsidian"));
    themeCombo_->addItem(tr("Warm Paper (Light)"), QStringLiteral("paper"));
    themeRow->addWidget(themeCombo_, 1);
    layout->addLayout(themeRow);

    auto* languageRow = new QHBoxLayout();
    languageRow->addWidget(new QLabel(tr("Language:"), page));
    languageCombo_ = new QComboBox(page);
    for (const LanguageOption& lang : AvailableLanguages()) {
        languageCombo_->addItem(lang.displayName, lang.code);
    }
    languageCombo_->setToolTip(tr("Changes take effect after restarting DOPE"));
    languageRow->addWidget(languageCombo_, 1);
    layout->addLayout(languageRow);

    startMinimizedCheck_ = new QCheckBox(tr("Start DOPE silently in the Windows system tray"), page);
    minimizeToTrayCheck_ = new QCheckBox(tr("Minimize main window to system tray"), page);
    closeToTrayCheck_ = new QCheckBox(tr("Keep running in system tray when closing window"), page);
    autoSniffClipboardCheck_ = new QCheckBox(tr("Monitor clipboard for HTTP/HTTPS and magnet links"), page);
    confirmBrowserDownloadCheck_ = new QCheckBox(tr("Show Download File Info dialog before starting captured downloads"), page);
    showCompleteDialogCheck_ = new QCheckBox(tr("Show completion dialog when downloads finish"), page);
    minimizeProgressToTrayCheck_ = new QCheckBox(tr("Minimize individual progress windows into tray"), page);
    floatingButtonCheck_ = new QCheckBox(tr("Show floating Download Video overlay on web players"), page);

    layout->addWidget(startMinimizedCheck_);
    layout->addWidget(minimizeToTrayCheck_);
    layout->addWidget(closeToTrayCheck_);
    layout->addWidget(autoSniffClipboardCheck_);
    layout->addWidget(confirmBrowserDownloadCheck_);
    layout->addWidget(showCompleteDialogCheck_);
    layout->addWidget(minimizeProgressToTrayCheck_);
    layout->addWidget(floatingButtonCheck_);
    layout->addStretch();
}

void SettingsDialog::SetupDownloadsTab(QWidget* page) {
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(14);

    auto* pathGroup = new QGroupBox(tr("Default Save Directory"), page);
    auto* pathRow = new QHBoxLayout(pathGroup);

    defaultDirEdit_ = new QLineEdit(pathGroup);
    auto* browseBtn = new QPushButton(IconProvider::Folder(), tr("  Browse..."), pathGroup);
    browseBtn->setIconSize(QSize(16, 16));
    connect(browseBtn, &QPushButton::clicked, this, [this]() {
        QString dir = QFileDialog::getExistingDirectory(this, tr("Select Default Download Directory"), defaultDirEdit_->text());
        if (!dir.isEmpty()) defaultDirEdit_->setText(QDir::toNativeSeparators(dir));
    });

    pathRow->addWidget(defaultDirEdit_, 1);
    pathRow->addWidget(browseBtn);
    layout->addWidget(pathGroup);

    auto* hashGroup = new QGroupBox(tr("Integrity Verification"), page);
    auto* hashLayout = new QVBoxLayout(hashGroup);
    autoVerifyHashCheck_ = new QCheckBox(tr("Compute SHA-256 checksum automatically in background after completion"), hashGroup);
    hashLayout->addWidget(autoVerifyHashCheck_);

    auto* threshRow = new QHBoxLayout();
    threshRow->addWidget(new QLabel(tr("Auto-verify files up to (MB):"), hashGroup));
    autoVerifyMaxMbSpin_ = new QSpinBox(hashGroup);
    autoVerifyMaxMbSpin_->setRange(16, 102400);
    autoVerifyMaxMbSpin_->setSuffix(tr(" MB"));
    threshRow->addWidget(autoVerifyMaxMbSpin_);
    threshRow->addStretch();
    hashLayout->addLayout(threshRow);
    layout->addWidget(hashGroup);

    auto* note = new QLabel(tr("NTFS drives use instant zero-fill sparse allocation. exFAT drives automatically use lock-free segmented streaming + append-and-delete merge so 200 GB+ files never freeze."), page);
    note->setWordWrap(true);
    note->setStyleSheet("color: #8E96A4; font-size: 11.5px;");
    layout->addWidget(note);
    layout->addStretch();
}

void SettingsDialog::SetupConnectionsTab(QWidget* page) {
    auto* layout = new QFormLayout(page);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);

    maxConnsPerTaskSpin_ = new QSpinBox(page);
    maxConnsPerTaskSpin_->setRange(1, 32);
    maxConnsPerTaskSpin_->setToolTip(tr("Number of parallel HTTP byte-range sockets per download (16 recommended)"));

    maxActiveTasksSpin_ = new QSpinBox(page);
    maxActiveTasksSpin_->setRange(1, 20);

    globalDownLimitSpin_ = new QSpinBox(page);
    globalDownLimitSpin_->setRange(0, 1000000);
    globalDownLimitSpin_->setSuffix(tr(" KB/s (0 = Unlimited)"));

    globalUpLimitSpin_ = new QSpinBox(page);
    globalUpLimitSpin_->setRange(0, 1000000);
    globalUpLimitSpin_->setSuffix(tr(" KB/s (0 = Unlimited)"));

    layout->addRow(tr("Max Sockets per Download:"), maxConnsPerTaskSpin_);
    layout->addRow(tr("Max Concurrent Transfers:"), maxActiveTasksSpin_);
    layout->addRow(tr("Global Download Speed Limit:"), globalDownLimitSpin_);
    layout->addRow(tr("Global Upload Speed Limit:"), globalUpLimitSpin_);
}

void SettingsDialog::SetupCategoriesTab(QWidget* page) {
    auto* layout = new QFormLayout(page);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(10);

    auto addCatRow = [&](const QString& label, QLineEdit*& edit) {
        auto* row = new QHBoxLayout();
        edit = new QLineEdit(page);
        edit->setPlaceholderText(tr("Leave empty to use Default Directory"));
        auto* btn = new QPushButton(tr("Browse"), page);
        connect(btn, &QPushButton::clicked, this, [this, edit]() {
            QString d = QFileDialog::getExistingDirectory(this, tr("Select Category Folder"), edit->text());
            if (!d.isEmpty()) edit->setText(QDir::toNativeSeparators(d));
        });
        row->addWidget(edit, 1);
        row->addWidget(btn);
        layout->addRow(label, row);
    };

    addCatRow(tr("Video:"), catVideoEdit_);
    addCatRow(tr("Games & Archives:"), catGamesEdit_);
    addCatRow(tr("Programs:"), catProgramsEdit_);
    addCatRow(tr("Music:"), catMusicEdit_);
    addCatRow(tr("Documents:"), catDocsEdit_);
    addCatRow(tr("General:"), catGeneralEdit_);
}

void SettingsDialog::SetupBitTorrentTab(QWidget* page) {
    auto* layout = new QFormLayout(page);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);

    torrentPortSpin_ = new QSpinBox(page);
    torrentPortSpin_->setRange(1024, 65535);

    enableDhtCheck_ = new QCheckBox(tr("Enable DHT (Distributed Hash Table)"), page);
    enablePexCheck_ = new QCheckBox(tr("Enable Peer Exchange (PEX) & Local Service Discovery"), page);

    layout->addRow(tr("Incoming Listening Port:"), torrentPortSpin_);
    layout->addRow(QString(), enableDhtCheck_);
    layout->addRow(QString(), enablePexCheck_);
}

void SettingsDialog::SetupBrowserTab(QWidget* page) {
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);

    auto* statusGroup = new QGroupBox(tr("Native Messaging Host Registry Status"), page);
    auto* statusLayout = new QVBoxLayout(statusGroup);

    auto checkKey = [](const QString& regPath) -> bool {
        QSettings s(regPath, QSettings::NativeFormat);
        return !s.value(QStringLiteral(".")).toString().isEmpty();
    };

    const QString registered = tr("Registered");
    const QString notRegistered = tr("Not registered");
    QStringList browsers = {
        QString("Chrome: %1").arg(checkKey("HKEY_CURRENT_USER\\Software\\Google\\Chrome\\NativeMessagingHosts\\com.dope.download_manager") ? registered : notRegistered),
        QString("Brave: %1").arg(checkKey("HKEY_CURRENT_USER\\Software\\BraveSoftware\\Brave-Browser\\NativeMessagingHosts\\com.dope.download_manager") ? registered : notRegistered),
        QString("Edge: %1").arg(checkKey("HKEY_CURRENT_USER\\Software\\Microsoft\\Edge\\NativeMessagingHosts\\com.dope.download_manager") ? registered : notRegistered),
        QString("Opera: %1").arg(checkKey("HKEY_CURRENT_USER\\Software\\Opera Software\\Opera Stable\\NativeMessagingHosts\\com.dope.download_manager") ? registered : notRegistered),
        QString("Vivaldi: %1").arg(checkKey("HKEY_CURRENT_USER\\Software\\Vivaldi\\NativeMessagingHosts\\com.dope.download_manager") ? registered : notRegistered),
        QString("Firefox: %1").arg(checkKey("HKEY_CURRENT_USER\\Software\\Mozilla\\NativeMessagingHosts\\com.dope.download_manager") ? registered : notRegistered)
    };
    auto* statusLbl = new QLabel(browsers.join(QStringLiteral("\n")), statusGroup);
    statusLbl->setStyleSheet("font-family: \"Cascadia Code\", \"Consolas\", monospace; font-size: 11.5px; color: #C7CBD3;");
    statusLayout->addWidget(statusLbl);

    auto* regBtn = new QPushButton(tr("Register All Browsers Now"), statusGroup);
    regBtn->setObjectName(QStringLiteral("primaryButton"));
    connect(regBtn, &QPushButton::clicked, this, [this]() {
        QString scriptPath = QCoreApplication::applicationDirPath() + "/../register_native_host.ps1";
        if (!QFileInfo::exists(scriptPath)) {
            scriptPath = QStringLiteral("C:/Users/Puzzz/.gemini/antigravity/scratch/dope/register_native_host.ps1");
        }
        if (QFileInfo::exists(scriptPath)) {
            QProcess::execute(QStringLiteral("powershell.exe"),
                              {QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"), QDir::toNativeSeparators(scriptPath)});
            QMessageBox::information(this, tr("Browsers Registered"),
                                     tr("DOPE Native Messaging Host registered for Chrome, Brave, Edge, Opera, Vivaldi, and Firefox."));
        }
    });
    statusLayout->addWidget(regBtn, 0, Qt::AlignLeft);
    layout->addWidget(statusGroup);

    auto* extHint = new QLabel(tr("Load the unpacked extension from DOPE/extension (Chromium MV3) or use manifest.firefox.json for Firefox. Hold Alt while clicking a browser link to bypass DOPE capture for that click."), page);
    extHint->setWordWrap(true);
    extHint->setStyleSheet("color: #8E96A4; font-size: 11.5px;");
    layout->addWidget(extHint);
    layout->addStretch();
}

void SettingsDialog::SetupAboutTab(QWidget* page) {
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(10);

    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(14);
    auto* logoLbl = new QLabel(page);
    logoLbl->setPixmap(QPixmap(QStringLiteral(":/logo.png")).scaled(56, 56, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    topRow->addWidget(logoLbl);

    auto* titleCol = new QVBoxLayout();
    auto* nameLbl = new QLabel(tr("DOPE — Dynamic Optimization & Peer Engine"), page);
    nameLbl->setStyleSheet("font-size: 16px; font-weight: 700;");
    auto* verLbl = new QLabel(tr("Version %1 (Windows x64)").arg(QStringLiteral(DOPE_VERSION_STR)), page);
    verLbl->setStyleSheet("color: #34D399; font-size: 12.5px; font-weight: 600;");
    titleCol->addWidget(nameLbl);
    titleCol->addWidget(verLbl);
    topRow->addLayout(titleCol, 1);
    layout->addLayout(topRow);

    auto* stackLbl = new QLabel(
        tr("Engine Stack: C++20 · Qt 6.7 · libcurl (Schannel TLS) · libtorrent 2.0 · SQLite3 WAL · yt-dlp\n"
           "Storage Architecture: NTFS Instant Sparse + exFAT Lock-Free Segmented Streaming Merge\n"
           "License: GNU GPL-3.0 Open Source"),
        page);
    stackLbl->setStyleSheet("color: #9CA3AF; font-size: 12px; line-height: 1.5;");
    stackLbl->setWordWrap(true);
    layout->addWidget(stackLbl);
    layout->addStretch();
}

void SettingsDialog::LoadSettings() {
    auto& cfg = Config::Instance();
    QString theme = QString::fromStdString(cfg.GetString("ui.theme", "obsidian"));
    int tIdx = themeCombo_->findData(theme);
    if (tIdx >= 0) themeCombo_->setCurrentIndex(tIdx);

    QString language = QString::fromStdString(cfg.GetString("ui.language", kLanguageSystem));
    int lIdx = languageCombo_->findData(language);
    // A saved language whose translation is no longer shipped falls back to "System default".
    languageCombo_->setCurrentIndex(lIdx >= 0 ? lIdx : 0);

    defaultDirEdit_->setText(QDir::toNativeSeparators(QString::fromStdString(cfg.GetString("downloads.default_path"))));
    maxActiveTasksSpin_->setValue(static_cast<int>(cfg.GetInt("network.max_active_tasks", 5)));
    maxConnsPerTaskSpin_->setValue(static_cast<int>(cfg.GetInt("network.max_connections_per_task", 16)));
    globalDownLimitSpin_->setValue(static_cast<int>(cfg.GetInt("network.global_download_limit", 0) / 1024));
    globalUpLimitSpin_->setValue(static_cast<int>(cfg.GetInt("network.global_upload_limit", 0) / 1024));
    torrentPortSpin_->setValue(static_cast<int>(cfg.GetInt("torrent.listen_port", 6881)));
    autoVerifyMaxMbSpin_->setValue(static_cast<int>(cfg.GetInt("downloads.auto_verify_max_mb", 512)));

    enableDhtCheck_->setChecked(cfg.GetBool("torrent.enable_dht", true));
    enablePexCheck_->setChecked(cfg.GetBool("torrent.enable_pex", true));
    startMinimizedCheck_->setChecked(cfg.GetBool("ui.start_minimized", false));
    minimizeToTrayCheck_->setChecked(cfg.GetBool("ui.minimize_to_tray", true));
    closeToTrayCheck_->setChecked(cfg.GetBool("ui.close_to_tray", true));
    autoSniffClipboardCheck_->setChecked(cfg.GetBool("ui.auto_sniff_clipboard", true));
    confirmBrowserDownloadCheck_->setChecked(cfg.GetBool("ui.confirm_browser_download", true));
    showCompleteDialogCheck_->setChecked(cfg.GetBool("ui.show_complete_dialog", true));
    minimizeProgressToTrayCheck_->setChecked(cfg.GetBool("ui.minimize_progress_to_tray", true));
    floatingButtonCheck_->setChecked(cfg.GetBool("ui.floating_button", true));
    autoVerifyHashCheck_->setChecked(cfg.GetBool("downloads.auto_verify_hash", true));

    catVideoEdit_->setText(QDir::toNativeSeparators(QString::fromStdString(cfg.GetString("downloads.cat_dir.Video"))));
    catGamesEdit_->setText(QDir::toNativeSeparators(QString::fromStdString(cfg.GetString("downloads.cat_dir.Games & Archives"))));
    catProgramsEdit_->setText(QDir::toNativeSeparators(QString::fromStdString(cfg.GetString("downloads.cat_dir.Programs"))));
    catMusicEdit_->setText(QDir::toNativeSeparators(QString::fromStdString(cfg.GetString("downloads.cat_dir.Music"))));
    catDocsEdit_->setText(QDir::toNativeSeparators(QString::fromStdString(cfg.GetString("downloads.cat_dir.Documents"))));
    catGeneralEdit_->setText(QDir::toNativeSeparators(QString::fromStdString(cfg.GetString("downloads.cat_dir.General"))));
}

void SettingsDialog::SaveSettings() {
    auto& cfg = Config::Instance();
    auto& db = Database::Instance();

    auto setStr = [&](const std::string& k, const std::string& v) {
        cfg.SetString(k, v);
        if (db.IsOpen()) db.SetConfigValue(k, v);
    };
    auto setInt = [&](const std::string& k, int64_t v) {
        cfg.SetInt(k, v);
        if (db.IsOpen()) db.SetConfigValue(k, std::to_string(v));
    };
    auto setBool = [&](const std::string& k, bool v) {
        cfg.SetBool(k, v);
        if (db.IsOpen()) db.SetConfigValue(k, v ? "1" : "0");
    };

    QString theme = themeCombo_->currentData().toString();
    setStr("ui.theme", theme.toStdString());
    setBool("ui.dark_mode", theme != "paper");

    const QString language = languageCombo_->currentData().toString();
    const bool languageChanged = language.toStdString() != cfg.GetString("ui.language", kLanguageSystem);
    setStr("ui.language", language.toStdString());

    setStr("downloads.default_path", QDir::fromNativeSeparators(defaultDirEdit_->text().trimmed()).toStdString());
    setInt("network.max_active_tasks", maxActiveTasksSpin_->value());
    setInt("network.max_connections_per_task", maxConnsPerTaskSpin_->value());
    setInt("downloads.auto_verify_max_mb", autoVerifyMaxMbSpin_->value());
    setInt("torrent.listen_port", torrentPortSpin_->value());
    setBool("torrent.enable_dht", enableDhtCheck_->isChecked());
    setBool("torrent.enable_pex", enablePexCheck_->isChecked());
    setBool("ui.start_minimized", startMinimizedCheck_->isChecked());
    setBool("ui.minimize_to_tray", minimizeToTrayCheck_->isChecked());
    setBool("ui.close_to_tray", closeToTrayCheck_->isChecked());
    setBool("ui.auto_sniff_clipboard", autoSniffClipboardCheck_->isChecked());
    setBool("ui.confirm_browser_download", confirmBrowserDownloadCheck_->isChecked());
    setBool("ui.show_complete_dialog", showCompleteDialogCheck_->isChecked());
    setBool("ui.minimize_progress_to_tray", minimizeProgressToTrayCheck_->isChecked());
    setBool("ui.floating_button", floatingButtonCheck_->isChecked());
    setBool("downloads.auto_verify_hash", autoVerifyHashCheck_->isChecked());

    setStr("downloads.cat_dir.Video", QDir::fromNativeSeparators(catVideoEdit_->text().trimmed()).toStdString());
    setStr("downloads.cat_dir.Games & Archives", QDir::fromNativeSeparators(catGamesEdit_->text().trimmed()).toStdString());
    setStr("downloads.cat_dir.Programs", QDir::fromNativeSeparators(catProgramsEdit_->text().trimmed()).toStdString());
    setStr("downloads.cat_dir.Music", QDir::fromNativeSeparators(catMusicEdit_->text().trimmed()).toStdString());
    setStr("downloads.cat_dir.Documents", QDir::fromNativeSeparators(catDocsEdit_->text().trimmed()).toStdString());
    setStr("downloads.cat_dir.General", QDir::fromNativeSeparators(catGeneralEdit_->text().trimmed()).toStdString());

    auto& dm = DownloadManager::Instance();
    if (dm.GetDirectDownloader()) {
        dm.GetDirectDownloader()->SetMaxConnections(static_cast<uint32_t>(maxConnsPerTaskSpin_->value()));
    }
    uint64_t dlBps = static_cast<uint64_t>(globalDownLimitSpin_->value()) * 1024ULL;
    uint64_t ulBps = static_cast<uint64_t>(globalUpLimitSpin_->value()) * 1024ULL;
    dm.SetGlobalSpeedLimit(dlBps, ulBps);

    emit ThemeChanged(theme);

    if (languageChanged) {
        QMessageBox::information(this, tr("Language Changed"),
                                 tr("The new language will be used the next time you start DOPE."));
    }
}

} // namespace dope::ui
