#include "DownloadConfirmDialog.hpp"
#include "ui/TransferTableModel.hpp"
#include "ui/IconProvider.hpp"
#include "ui/Win32Chrome.hpp"
#include "common/Config.hpp"
#include "common/Version.hpp"
#include "db/Database.hpp"
#include "direct/DirectDownloader.hpp"

#include <curl/curl.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QStorageInfo>
#include <QFrame>
#include <QSignalBlocker>
#include <QTimer>
#include <QPointer>
#include <QPainter>
#include <QFontMetrics>
#include <QStandardPaths>
#include <QUuid>
#include <fstream>
#include <thread>
#include <filesystem>

namespace dope::ui {

namespace {
struct PrefetchWriteCtx {
    std::ofstream* out{nullptr};
    std::atomic<bool>* abort{nullptr};
    std::atomic<uint64_t>* fetched{nullptr};
    uint64_t maxBytes{0};
};

size_t PrefetchWriteCb(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<PrefetchWriteCtx*>(userdata);
    if (!ctx || !ctx->out || !ctx->abort || ctx->abort->load()) return 0;
    size_t total = size * nmemb;
    if (ctx->maxBytes > 0 && ctx->fetched->load() + total > ctx->maxBytes) {
        return 0;
    }
    ctx->out->write(static_cast<const char*>(ptr), static_cast<std::streamsize>(total));
    if (!ctx->out->good()) return 0;
    ctx->fetched->fetch_add(total);
    return total;
}

int PrefetchProgressCb(void* clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    auto* abortFlag = static_cast<std::atomic<bool>*>(clientp);
    return (abortFlag && abortFlag->load()) ? 1 : 0;
}
} // namespace

DownloadConfirmDialog::DownloadConfirmDialog(const QString& url,
                                             const QString& fileName,
                                             const QString& baseDir,
                                             bool isMediaStream,
                                             uint64_t estimatedBytes,
                                             const QString& quality,
                                             const QString& format,
                                             QWidget* parent,
                                             const std::string& referrer,
                                             const std::string& cookies,
                                             const std::string& userAgent)
    : QDialog(parent),
      sourceUrl_(url),
      fullFileName_(fileName.isEmpty() ? QStringLiteral("Incoming Download") : fileName),
      baseDir_(QDir::fromNativeSeparators(baseDir)),
      referrer_(referrer),
      cookies_(cookies),
      userAgent_(userAgent),
      isMediaStream_(isMediaStream),
      estimatedBytes_(estimatedBytes) {
    setWindowTitle(QStringLiteral("Download File Info \u2014 DOPE"));
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::WindowMinimizeButtonHint);
    setMinimumSize(640, 420);
    resize(680, 455);

    dark_ = Config::Instance().GetString("ui.theme", "obsidian") != "paper";
    ApplyNativeTitleBarTheme(this, dark_);
    if (dark_) {
        backdrop_.load(QStringLiteral(":/art/bg_confirm.jpg"));
    }

    auto* root = new QVBoxLayout(this);
    root->setSpacing(11);
    root->setContentsMargins(20, 18, 20, 18);

    // Top studio header card: associated Windows app/file icon + elided filename + emerald size pill
    auto* headerCard = new QFrame(this);
    headerCard->setStyleSheet(dark_
        ? QStringLiteral("QFrame { background-color: rgba(18, 23, 30, 210); border: 1px solid rgba(56, 70, 86, 175); border-radius: 10px; }")
        : QStringLiteral("QFrame { background-color: #FFFDF8; border: 1px solid #D4CCB8; border-radius: 10px; }"));
    auto* headerRow = new QHBoxLayout(headerCard);
    headerRow->setContentsMargins(12, 10, 14, 10);
    headerRow->setSpacing(12);

    // Associated Windows shell icon (e.g., VLC cone for .mp4, archive app for .7z) with studio fallback
    auto* iconBadge = new QLabel(headerCard);
    iconBadge->setFixedSize(46, 46);
    iconBadge->setAlignment(Qt::AlignCenter);
    iconBadge->setStyleSheet(dark_
        ? QStringLiteral("background-color: rgba(25, 33, 43, 220); border: 1px solid rgba(70, 86, 106, 150); border-radius: 9px;")
        : QStringLiteral("background-color: #F4F1E8; border: 1px solid #CFC6B4; border-radius: 9px;"));
    QPixmap shellIcon = GetWindowsFileTypeIcon(fullFileName_, 34);
    if (!shellIcon.isNull()) {
        iconBadge->setPixmap(shellIcon);
    } else {
        iconBadge->setPixmap(IconProvider::FileIconForName(fullFileName_, isMediaStream ? Protocol::MediaStream : Protocol::DirectHttp).pixmap(32, 32));
    }
    headerRow->addWidget(iconBadge);

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    titleLbl_ = new QLabel(headerCard);
    titleLbl_->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 700; background: transparent; border: none;"));
    titleLbl_->setToolTip(fullFileName_);
    titleLbl_->setMinimumWidth(220);
    titleCol->addWidget(titleLbl_);

    prefetchStatusLbl_ = new QLabel(headerCard);
    prefetchStatusLbl_->setStyleSheet(QStringLiteral("font-size: 11px; color: #94A3B8; background: transparent; border: none;"));
    QStringList metaParts;
    if (!format.isEmpty()) metaParts << format;
    if (!quality.isEmpty() && quality != "Auto") metaParts << quality;
    if (metaParts.isEmpty()) metaParts << (isMediaStream ? QStringLiteral("Media Stream") : QStringLiteral("Direct HTTP"));
    prefetchStatusLbl_->setText(metaParts.join(QStringLiteral(" · ")));
    titleCol->addWidget(prefetchStatusLbl_);
    headerRow->addLayout(titleCol, 1);

    sizeValueLabel_ = new QLabel(headerCard);
    sizeValueLabel_->setStyleSheet(dark_
        ? QStringLiteral("font-size: 13px; font-weight: 700; color: #34D399; background-color: rgba(13, 130, 98, 45); border: 1px solid rgba(16, 185, 129, 110); border-radius: 6px; padding: 5px 10px;")
        : QStringLiteral("font-size: 13px; font-weight: 700; color: #09664C; background-color: #DDF3EB; border: 1px solid #86EFAC; border-radius: 6px; padding: 5px 10px;"));
    sizeValueLabel_->setText(estimatedBytes > 0 ? TransferTableModel::FormatBytes(estimatedBytes) : QStringLiteral("Probing..."));
    headerRow->addWidget(sizeValueLabel_);
    root->addWidget(headerCard);

    auto* form = new QFormLayout();
    form->setSpacing(9);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    urlEdit_ = new QLineEdit(url, this);
    urlEdit_->setReadOnly(true);
    urlEdit_->setFocusPolicy(Qt::ClickFocus);
    urlEdit_->setCursorPosition(0);
    urlEdit_->setToolTip(url);
    form->addRow(QStringLiteral("Address:"), urlEdit_);

    // Category + Connections row
    auto* catConnRow = new QHBoxLayout();
    catConnRow->setSpacing(8);
    categoryCombo_ = new QComboBox(this);
    categoryCombo_->addItems({
        QStringLiteral("General"),
        QStringLiteral("Video"),
        QStringLiteral("Games & Archives"),
        QStringLiteral("Programs"),
        QStringLiteral("Music"),
        QStringLiteral("Documents")
    });
    QString inferredCat = InferCategoryForFile(fullFileName_, isMediaStream);
    int idx = categoryCombo_->findText(inferredCat);
    if (idx >= 0) categoryCombo_->setCurrentIndex(idx);
    connect(categoryCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DownloadConfirmDialog::OnCategoryChanged);
    catConnRow->addWidget(categoryCombo_, 1);

    auto* connLbl = new QLabel(QStringLiteral("Connections:"), this);
    connLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-weight: 600; background: transparent;"));
    catConnRow->addWidget(connLbl);

    connectionsCombo_ = new QComboBox(this);
    connectionsCombo_->addItem(QString("Auto (%1)").arg(Config::Instance().GetInt("network.max_connections_per_task", 16)), 0);
    connectionsCombo_->addItem(QStringLiteral("4 connections"), 4);
    connectionsCombo_->addItem(QStringLiteral("8 connections"), 8);
    connectionsCombo_->addItem(QStringLiteral("16 connections"), 16);
    connectionsCombo_->addItem(QStringLiteral("24 connections"), 24);
    connectionsCombo_->addItem(QStringLiteral("32 connections"), 32);
    catConnRow->addWidget(connectionsCombo_);
    form->addRow(QStringLiteral("Category:"), catConnRow);

    // Save As row + Browse
    auto* saveRow = new QHBoxLayout();
    saveRow->setSpacing(8);
    QString initialPath = BuildPathForCategory(categoryCombo_->currentText(), fullFileName_);
    saveAsEdit_ = new QLineEdit(QDir::toNativeSeparators(initialPath), this);
    connect(saveAsEdit_, &QLineEdit::textChanged, this, &DownloadConfirmDialog::OnSavePathEdited);
    saveRow->addWidget(saveAsEdit_, 1);

    auto* browseBtn = new QPushButton(IconProvider::Folder(), QStringLiteral("  Browse..."), this);
    browseBtn->setIconSize(QSize(16, 16));
    connect(browseBtn, &QPushButton::clicked, this, &DownloadConfirmDialog::OnBrowseSaveAs);
    saveRow->addWidget(browseBtn);
    form->addRow(QStringLiteral("Save As:"), saveRow);

    // Quick Drive Pills row
    auto* driveRow = new QHBoxLayout();
    driveRow->setSpacing(6);
    for (const QStorageInfo& vol : QStorageInfo::mountedVolumes()) {
        if (!vol.isValid() || !vol.isReady() || vol.isReadOnly()) continue;
        QString rootPath = QDir::toNativeSeparators(vol.rootPath());
        double freeGb = static_cast<double>(vol.bytesAvailable()) / (1024.0 * 1024.0 * 1024.0);
        QString fs = QString::fromLatin1(vol.fileSystemType());
        QString label = QString("%1 (%2 GB · %3)").arg(rootPath, QString::number(freeGb, 'f', 0), fs);
        auto* pill = new QPushButton(label, this);
        pill->setObjectName(QStringLiteral("pillButton"));
        pill->setCursor(Qt::PointingHandCursor);
        connect(pill, &QPushButton::clicked, this, [this, rootPath]() {
            QFileInfo cur(QDir::fromNativeSeparators(saveAsEdit_->text().trimmed()));
            QString fn = cur.fileName().isEmpty() ? QStringLiteral("download.bin") : cur.fileName();
            QString targetDir = QDir::fromNativeSeparators(rootPath);
            if (targetDir.startsWith("C:", Qt::CaseInsensitive)) {
                targetDir = QDir::fromNativeSeparators(baseDir_);
            }
            userEditedPath_ = true;
            autoSwitchedDriveNote_.clear();
            saveAsEdit_->setText(QDir::toNativeSeparators(QDir::cleanPath(targetDir + "/" + fn)));
        });
        driveRow->addWidget(pill);
    }
    driveRow->addStretch();
    form->addRow(QStringLiteral("Quick Drive:"), driveRow);

    infoValueLabel_ = new QLabel(metaParts.join(QStringLiteral(" · ")), this);
    infoValueLabel_->setStyleSheet(QStringLiteral("color: #9CA3AF; font-size: 12px; background: transparent;"));
    form->addRow(QStringLiteral("File Info:"), infoValueLabel_);

    root->addLayout(form);

    // Target drive storage card
    auto* spaceBox = new QVBoxLayout();
    spaceBox->setSpacing(5);
    spaceStatusLabel_ = new QLabel(this);
    spaceStatusLabel_->setStyleSheet(QStringLiteral("font-size: 11.5px; color: #9CA3AF; background: transparent;"));
    spaceBar_ = new QProgressBar(this);
    spaceBar_->setTextVisible(false);
    spaceBar_->setFixedHeight(7);
    spaceBar_->setRange(0, 100);
    spaceBox->addWidget(spaceStatusLabel_);
    spaceBox->addWidget(spaceBar_);
    root->addLayout(spaceBox);

    TryAutoSelectDriveWithSpace();
    UpdateDriveSpaceReadout();

    rememberCategoryDirCheck_ = new QCheckBox(QStringLiteral("Remember folder for this category"), this);
    rememberCategoryDirCheck_->setChecked(false);
    root->addWidget(rememberCategoryDirCheck_);

    confirmFutureCheck_ = new QCheckBox(QStringLiteral("Show Download File Info before starting browser downloads"), this);
    confirmFutureCheck_->setChecked(true);
    root->addWidget(confirmFutureCheck_);

    root->addStretch();

    // Action row
    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);

    auto* dlLaterBtn = new QPushButton(QStringLiteral("Download Later"), this);
    connect(dlLaterBtn, &QPushButton::clicked, this, [this]() {
        startImmediately_ = false;
        AbortAndCleanPrefetch();
        accept();
    });

    auto* startBtn = new QPushButton(QStringLiteral("Start Download"), this);
    startBtn->setObjectName(QStringLiteral("primaryButton"));
    startBtn->setDefault(true);
    connect(startBtn, &QPushButton::clicked, this, [this]() {
        startImmediately_ = true;
        if (rememberCategoryDirCheck_ && rememberCategoryDirCheck_->isChecked()) {
            QFileInfo fi(QDir::fromNativeSeparators(saveAsEdit_->text().trimmed()));
            QString catKey = QString("downloads.cat_dir.%1").arg(GetCategory());
            std::string dirUtf8 = fi.absolutePath().toStdString();
            Config::Instance().SetString(catKey.toStdString(), dirUtf8);
            if (Database::Instance().IsOpen()) {
                Database::Instance().SetConfigValue(catKey.toStdString(), dirUtf8);
            }
        }
        accept();
    });

    auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    connect(cancelBtn, &QPushButton::clicked, this, [this]() {
        AbortAndCleanPrefetch();
        reject();
    });

    btnRow->addWidget(dlLaterBtn);
    btnRow->addStretch();
    btnRow->addWidget(startBtn);
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);

    startBtn->setFocus();
    UpdateElidedTitle();

    // Async pre-probe (caches finalUrl/range/ETag for 0ms instant start) & speculative background pre-download
    if (!isMediaStream && url.startsWith("http", Qt::CaseInsensitive) &&
        !url.contains(QStringLiteral("cdn.example.invalid"))) {
        if (estimatedBytes > 0) {
            StartSpeculativePrefetch();
        }
        probeCache_ = std::make_shared<ProbeCacheState>();
        auto cacheState = probeCache_;
        QPointer<DownloadConfirmDialog> guard(this);
        std::string urlStd = url.toStdString();
        std::string refStd = referrer_;
        std::string ckStd = cookies_;
        std::string uaStd = userAgent_;
        bool hadInitialSize = (estimatedBytes > 0);
        std::thread([guard, cacheState, urlStd, refStd, ckStd, uaStd, hadInitialSize]() {
            auto probe = DirectDownloader::ProbeUrl(urlStd, refStd, ckStd, uaStd);
            if (probe.errorMsg.empty() && (probe.httpCode == 200 || probe.httpCode == 206)) {
                DownloadTask::CachedHttpProbe cached;
                cached.valid = true;
                cached.httpCode = probe.httpCode;
                cached.totalBytes = probe.totalBytes;
                cached.supportsRange = probe.supportsRange;
                cached.isChunked = probe.isChunked;
                cached.etag = probe.etag;
                cached.lastModified = probe.lastModified;
                cached.contentType = probe.contentType;
                cached.finalUrl = probe.finalUrl;
                std::lock_guard<std::mutex> lk(cacheState->mtx);
                cacheState->probe = std::move(cached);
            }
            if (!guard) return;
            QMetaObject::invokeMethod(guard, [guard, probe, hadInitialSize]() {
                if (!guard) return;
                if (probe.totalBytes > 0) {
                    if (!hadInitialSize || guard->estimatedBytes_ == 0) {
                        guard->estimatedBytes_ = probe.totalBytes;
                        guard->sizeValueLabel_->setText(TransferTableModel::FormatBytes(probe.totalBytes));
                        guard->TryAutoSelectDriveWithSpace();
                        guard->UpdateDriveSpaceReadout();
                    }
                    if (probe.supportsRange && !guard->infoValueLabel_->text().contains(QStringLiteral("Resume supported"))) {
                        guard->infoValueLabel_->setText(guard->infoValueLabel_->text() + QStringLiteral(" · Resume supported"));
                    }
                    guard->StartSpeculativePrefetch();
                } else if (!hadInitialSize) {
                    guard->sizeValueLabel_->setText(QStringLiteral("Unknown size"));
                }
            }, Qt::QueuedConnection);
        }).detach();
    }
}

DownloadConfirmDialog::~DownloadConfirmDialog() {
    if (!prefetchHandedOff_) {
        AbortAndCleanPrefetch();
    }
}

void DownloadConfirmDialog::paintEvent(QPaintEvent* event) {
    if (dark_ && !backdrop_.isNull()) {
        QPainter p(this);
        PaintObsidianBackdrop(p, rect(), backdrop_, 0.50);
    } else {
        QDialog::paintEvent(event);
    }
}

void DownloadConfirmDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    UpdateElidedTitle();
}

void DownloadConfirmDialog::UpdateElidedTitle() {
    if (!titleLbl_) return;
    int avail = std::max(220, width() - 250);
    QFontMetrics fm(titleLbl_->font());
    titleLbl_->setText(fm.elidedText(fullFileName_, Qt::ElideMiddle, avail));
}

void DownloadConfirmDialog::StartSpeculativePrefetch() {
    // IDM-style background pre-fetch for direct HTTP files up to 128 MB while dialog is open
    constexpr uint64_t kMaxSpeculativeBytes = 128ULL * 1024 * 1024;
    if (prefetch_ || isMediaStream_ || estimatedBytes_ == 0 || estimatedBytes_ > kMaxSpeculativeBytes) {
        return;
    }
    QString tmpDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/dope_prefetch");
    QDir().mkpath(tmpDir);
    QString tmpFile = tmpDir + QStringLiteral("/pf_%1.tmp").arg(QUuid::createUuid().toString(QUuid::Id128));

    auto st = std::make_shared<PrefetchState>();
    st->tempPath = tmpFile.toStdString();
    prefetch_ = st;

    QPointer<DownloadConfirmDialog> guard(this);
    std::string urlStd = sourceUrl_.toStdString();
    std::string refStd = referrer_;
    std::string ckStd = cookies_;
    std::string uaStd = userAgent_;
    uint64_t expectedBytes = estimatedBytes_;

    std::thread([guard, st, urlStd, refStd, ckStd, uaStd, expectedBytes]() {
        CURL* curl = curl_easy_init();
        if (!curl) return;

        std::ofstream out(std::filesystem::u8path(st->tempPath), std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            curl_easy_cleanup(curl);
            return;
        }

        PrefetchWriteCtx wctx{&out, &st->abort, &st->fetchedBytes, expectedBytes + 1024};
        curl_easy_setopt(curl, CURLOPT_URL, urlStd.c_str());
        std::string effUa = uaStd.empty() ? std::string(DOPE_USER_AGENT) : uaStd;
        curl_easy_setopt(curl, CURLOPT_USERAGENT, effUa.c_str());
        if (!refStd.empty()) curl_easy_setopt(curl, CURLOPT_REFERER, refStd.c_str());
        if (!ckStd.empty()) curl_easy_setopt(curl, CURLOPT_COOKIE, ckStd.c_str());
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 12L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, PrefetchWriteCb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &wctx);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, PrefetchProgressCb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &st->abort);

        CURLcode res = curl_easy_perform(curl);
        long httpCode = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
        curl_easy_cleanup(curl);
        out.flush();
        out.close();

        if (res == CURLE_OK && httpCode >= 200 && httpCode < 300 &&
            !st->abort.load() && st->fetchedBytes.load() == expectedBytes) {
            st->completed.store(true);
            if (guard) {
                QMetaObject::invokeMethod(guard, [guard, expectedBytes]() {
                    if (!guard || !guard->prefetchStatusLbl_) return;
                    guard->prefetchStatusLbl_->setStyleSheet(QStringLiteral("font-size: 11px; color: #34D399; font-weight: 600; background: transparent; border: none;"));
                    guard->prefetchStatusLbl_->setText(QString("Pre-fetched %1 in background — ready for instant save")
                                                           .arg(TransferTableModel::FormatBytes(expectedBytes)));
                }, Qt::QueuedConnection);
            }
        } else {
            std::error_code ec;
            std::filesystem::remove(std::filesystem::u8path(st->tempPath), ec);
        }
    }).detach();
}

void DownloadConfirmDialog::AbortAndCleanPrefetch() {
    if (!prefetch_) return;
    prefetch_->abort.store(true);
    if (!prefetchHandedOff_ && !prefetch_->tempPath.empty()) {
        std::error_code ec;
        std::filesystem::remove(std::filesystem::u8path(prefetch_->tempPath), ec);
    }
}

QString DownloadConfirmDialog::TakeSpeculativeTempPath() {
    if (prefetch_ && prefetch_->completed.load() && !prefetch_->tempPath.empty()) {
        prefetchHandedOff_ = true;
        return QString::fromStdString(prefetch_->tempPath);
    }
    AbortAndCleanPrefetch();
    return QString();
}

DownloadTask::CachedHttpProbe DownloadConfirmDialog::GetCachedProbe() const {
    if (!probeCache_) return {};
    std::lock_guard<std::mutex> lk(probeCache_->mtx);
    return probeCache_->probe;
}

QString DownloadConfirmDialog::InferCategoryForFile(const QString& fileName, bool isMediaStream) const {
    if (isMediaStream) return QStringLiteral("Video");
    QString low = fileName.toLower();
    if (low.endsWith(".mp4") || low.endsWith(".mkv") || low.endsWith(".webm") ||
        low.endsWith(".avi") || low.endsWith(".mov") || low.endsWith(".flv")) {
        return QStringLiteral("Video");
    }
    if (low.endsWith(".pkg") || low.endsWith(".zip") || low.endsWith(".rar") || low.endsWith(".7z") ||
        low.endsWith(".tar") || low.endsWith(".gz") || low.endsWith(".iso") || low.endsWith(".bin")) {
        return QStringLiteral("Games & Archives");
    }
    if (low.endsWith(".exe") || low.endsWith(".msi") || low.endsWith(".msix") ||
        low.endsWith(".apk") || low.endsWith(".apks")) {
        return QStringLiteral("Programs");
    }
    if (low.endsWith(".mp3") || low.endsWith(".m4a") || low.endsWith(".flac") ||
        low.endsWith(".ogg") || low.endsWith(".aac") || low.endsWith(".wav")) {
        return QStringLiteral("Music");
    }
    if (low.endsWith(".pdf") || low.endsWith(".doc") || low.endsWith(".docx") ||
        low.endsWith(".xls") || low.endsWith(".xlsx") || low.endsWith(".ppt")) {
        return QStringLiteral("Documents");
    }
    return QStringLiteral("General");
}

QString DownloadConfirmDialog::BuildPathForCategory(const QString& category, const QString& fileName) const {
    QString safeName = fileName.isEmpty() ? QStringLiteral("download.bin") : fileName;
    QString catKey = QString("downloads.cat_dir.%1").arg(category);
    QString customCatDir = QString::fromStdString(Config::Instance().GetString(catKey.toStdString(), ""));
    QString dir = !customCatDir.isEmpty()
        ? QDir::fromNativeSeparators(customCatDir)
        : ((category == "General") ? baseDir_ : (baseDir_ + "/" + category));
    return QDir::cleanPath(dir + "/" + safeName);
}

void DownloadConfirmDialog::OnCategoryChanged(int /*index*/) {
    QFileInfo cur(QDir::fromNativeSeparators(saveAsEdit_->text().trimmed()));
    QString currentName = cur.fileName().isEmpty() ? QStringLiteral("download.bin") : cur.fileName();
    QString cat = categoryCombo_->currentText();
    autoSwitchedDriveNote_.clear();
    {
        QSignalBlocker block(saveAsEdit_);
        saveAsEdit_->setText(QDir::toNativeSeparators(BuildPathForCategory(cat, currentName)));
    }
    userEditedPath_ = false;
    TryAutoSelectDriveWithSpace();
    UpdateDriveSpaceReadout();
}

void DownloadConfirmDialog::OnBrowseSaveAs() {
    QString current = QDir::fromNativeSeparators(saveAsEdit_->text().trimmed());
    QFileInfo curFi(current);
    QDir().mkpath(curFi.absolutePath());
    QString selected = QFileDialog::getSaveFileName(this, QStringLiteral("Save Download As"), current, QStringLiteral("All Files (*.*)"));
    if (!selected.isEmpty()) {
        userEditedPath_ = true;
        autoSwitchedDriveNote_.clear();
        saveAsEdit_->setText(QDir::toNativeSeparators(selected));
    }
}

void DownloadConfirmDialog::OnSavePathEdited(const QString& /*path*/) {
    userEditedPath_ = true;
    autoSwitchedDriveNote_.clear();
    UpdateDriveSpaceReadout();
}

void DownloadConfirmDialog::TryAutoSelectDriveWithSpace() {
    if (userEditedPath_ || estimatedBytes_ == 0 || !saveAsEdit_) return;

    QString raw = QDir::fromNativeSeparators(saveAsEdit_->text().trimmed());
    QFileInfo fi(raw);
    QString checkPath = fi.absolutePath();
    while (!checkPath.isEmpty() && !QDir(checkPath).exists()) {
        QFileInfo p(checkPath);
        QString next = p.absolutePath();
        if (next == checkPath) break;
        checkPath = next;
    }
    QStorageInfo curStorage(checkPath.isEmpty() ? QDir::rootPath() : checkPath);
    if (curStorage.isValid() && curStorage.bytesAvailable() > 0 &&
        static_cast<uint64_t>(curStorage.bytesAvailable()) >= estimatedBytes_) {
        return;
    }

    QStorageInfo bestVol;
    qint64 bestFree = -1;
    for (const QStorageInfo& vol : QStorageInfo::mountedVolumes()) {
        if (!vol.isValid() || !vol.isReady() || vol.isReadOnly()) continue;
        qint64 avail = vol.bytesAvailable();
        if (avail > 0 && static_cast<uint64_t>(avail) >= estimatedBytes_ && avail > bestFree) {
            bestFree = avail;
            bestVol = vol;
        }
    }

    if (!bestVol.isValid()) return;

    QString fn = fi.fileName().isEmpty() ? QStringLiteral("download.bin") : fi.fileName();
    QString newRoot = QDir::fromNativeSeparators(bestVol.rootPath());
    QString newPath = QDir::toNativeSeparators(QDir::cleanPath(newRoot + "/" + fn));

    {
        QSignalBlocker block(saveAsEdit_);
        saveAsEdit_->setText(newPath);
    }

    QString oldRoot = curStorage.isValid() ? QDir::toNativeSeparators(curStorage.rootPath()) : QStringLiteral("default drive");
    QString oldFree = curStorage.isValid()
        ? TransferTableModel::FormatBytes(static_cast<uint64_t>(std::max<qint64>(0, curStorage.bytesAvailable())))
        : QStringLiteral("0 B");
    QString newFree = TransferTableModel::FormatBytes(static_cast<uint64_t>(std::max<qint64>(0, bestVol.bytesAvailable())));
    autoSwitchedDriveNote_ = QString("Auto-selected %1 (%2 free) — %3 only had %4 free")
                                 .arg(QDir::toNativeSeparators(bestVol.rootPath()), newFree, oldRoot, oldFree);
}

void DownloadConfirmDialog::UpdateDriveSpaceReadout() {
    if (!spaceStatusLabel_ || !spaceBar_) return;
    QString raw = QDir::fromNativeSeparators(saveAsEdit_->text().trimmed());
    QFileInfo fi(raw);
    QString checkPath = fi.absolutePath();
    while (!checkPath.isEmpty() && !QDir(checkPath).exists()) {
        QFileInfo p(checkPath);
        QString next = p.absolutePath();
        if (next == checkPath) break;
        checkPath = next;
    }
    QStorageInfo storage(checkPath.isEmpty() ? QDir::rootPath() : checkPath);
    if (!storage.isValid()) {
        spaceStatusLabel_->setText(QStringLiteral("Target drive storage unavailable"));
        spaceBar_->setValue(0);
        return;
    }

    qint64 total = storage.bytesTotal();
    qint64 avail = storage.bytesAvailable();
    int usedPct = (total > 0) ? static_cast<int>(((total - avail) * 100) / total) : 0;
    spaceBar_->setValue(std::clamp(usedPct, 0, 100));

    QString fsType = QString::fromLatin1(storage.fileSystemType());
    QString storageHint = (fsType.compare("exFAT", Qt::CaseInsensitive) == 0)
        ? QStringLiteral("exFAT Segmented Mode")
        : (fsType.compare("NTFS", Qt::CaseInsensitive) == 0 ? QStringLiteral("NTFS Sparse Mode") : fsType);

    bool insufficient = (estimatedBytes_ > 0 && static_cast<uint64_t>(avail) < estimatedBytes_);
    QString freeStr = TransferTableModel::FormatBytes(static_cast<uint64_t>(std::max<qint64>(0, avail)));
    if (insufficient) {
        spaceStatusLabel_->setStyleSheet(QStringLiteral("font-size: 11.5px; color: #FB7185; font-weight: 600; background: transparent;"));
        spaceStatusLabel_->setText(QString("Low space on %1: %2 free — need %3 (%4)")
                                       .arg(QDir::toNativeSeparators(storage.rootPath()), freeStr,
                                            TransferTableModel::FormatBytes(estimatedBytes_), storageHint));
    } else if (!autoSwitchedDriveNote_.isEmpty()) {
        spaceStatusLabel_->setStyleSheet(QStringLiteral("font-size: 11.5px; color: #34D399; font-weight: 600; background: transparent;"));
        spaceStatusLabel_->setText(QString("%1 · %2").arg(autoSwitchedDriveNote_, storageHint));
    } else {
        spaceStatusLabel_->setStyleSheet(QStringLiteral("font-size: 11.5px; color: #94A3B8; background: transparent;"));
        spaceStatusLabel_->setText(QString("Drive %1 · %2 free · %3")
                                       .arg(QDir::toNativeSeparators(storage.rootPath()), freeStr, storageHint));
    }
}

QString DownloadConfirmDialog::GetDestinationPath() const {
    return QDir::fromNativeSeparators(saveAsEdit_->text().trimmed());
}

QString DownloadConfirmDialog::GetFileName() const {
    return QFileInfo(GetDestinationPath()).fileName();
}

QString DownloadConfirmDialog::GetCategory() const {
    return categoryCombo_->currentText();
}

uint32_t DownloadConfirmDialog::GetSelectedConnections() const {
    return static_cast<uint32_t>(connectionsCombo_->currentData().toUInt());
}

bool DownloadConfirmDialog::ShouldConfirmFutureDownloads() const {
    return !confirmFutureCheck_ || confirmFutureCheck_->isChecked();
}

bool DownloadConfirmDialog::ShouldRememberCategoryDir() const {
    return rememberCategoryDirCheck_ && rememberCategoryDirCheck_->isChecked();
}

} // namespace dope::ui
