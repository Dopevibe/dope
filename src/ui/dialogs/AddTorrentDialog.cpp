#include "AddTorrentDialog.hpp"
#include "ui/Win32Chrome.hpp"
#include "ui/IconProvider.hpp"
#include "ui/TransferTableModel.hpp"
#include "torrent/TorrentEngine.hpp"
#include "core/DownloadManager.hpp"
#include "common/Config.hpp"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QSplitter>
#include <QFrame>
#include <QHeaderView>
#include <QFileDialog>
#include <QFileInfo>
#include <QStorageInfo>
#include <QClipboard>
#include <QApplication>
#include <QStandardPaths>
#include <QDir>
#include <QPainter>
#include <QMap>

namespace dope::ui {

AddTorrentDialog::AddTorrentDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("Add Torrent \u2014 DOPE"));
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::WindowMinimizeButtonHint);
    setMinimumSize(820, 480);
    resize(880, 520);

    dark_ = Config::Instance().GetString("ui.theme", "obsidian") != "paper";
    ApplyNativeTitleBarTheme(this, dark_);
    if (dark_) {
        backdrop_.load(QStringLiteral(":/art/bg_confirm.jpg"));
    }

    auto* root = new QVBoxLayout(this);
    root->setSpacing(12);
    root->setContentsMargins(18, 16, 18, 16);

    // Top source bar (magnet URI or .torrent file path)
    auto* srcRow = new QHBoxLayout();
    srcRow->setSpacing(8);
    auto* srcIcon = new QLabel(this);
    srcIcon->setPixmap(IconProvider::AddTorrent().pixmap(24, 24));
    srcRow->addWidget(srcIcon);

    sourceEdit_ = new QLineEdit(this);
    sourceEdit_->setPlaceholderText(QStringLiteral("Paste magnet:?xt=urn:btih:... link or choose a .torrent file"));
    connect(sourceEdit_, &QLineEdit::textChanged, this, &AddTorrentDialog::OnSourceChanged);
    srcRow->addWidget(sourceEdit_, 1);

    auto* browseTorrentBtn = new QPushButton(IconProvider::Folder(), QStringLiteral("  Open .torrent..."), this);
    browseTorrentBtn->setIconSize(QSize(16, 16));
    connect(browseTorrentBtn, &QPushButton::clicked, this, &AddTorrentDialog::OnBrowseTorrentFile);
    srcRow->addWidget(browseTorrentBtn);
    root->addLayout(srcRow);

    // Two-pane qBittorrent-style splitter: Left = Save options & Metadata, Right = File Tree
    auto* splitter = new QSplitter(Qt::Horizontal, this);

    // --- LEFT PANE ---
    auto* leftPane = new QWidget(splitter);
    auto* leftLay = new QVBoxLayout(leftPane);
    leftLay->setContentsMargins(0, 0, 8, 0);
    leftLay->setSpacing(10);

    auto* saveCard = new QFrame(leftPane);
    saveCard->setStyleSheet(dark_
        ? QStringLiteral("QFrame { background-color: rgba(18, 23, 30, 205); border: 1px solid #283240; border-radius: 9px; }")
        : QStringLiteral("QFrame { background-color: #FFFDF8; border: 1px solid #D4CCB8; border-radius: 9px; }"));
    auto* saveLay = new QVBoxLayout(saveCard);
    saveLay->setContentsMargins(12, 12, 12, 12);
    saveLay->setSpacing(8);

    auto* saveHdr = new QLabel(QStringLiteral("Save Location & Options"), saveCard);
    saveHdr->setStyleSheet(QStringLiteral("font-size: 12.5px; font-weight: 700; color: #34D399; background: transparent; border: none;"));
    saveLay->addWidget(saveHdr);

    auto* destRow = new QHBoxLayout();
    destRow->setSpacing(6);
    destEdit_ = new QLineEdit(saveCard);
    QString defaultDownloads = QString::fromStdString(Config::Instance().GetString("downloads.default_path"));
    if (defaultDownloads.isEmpty()) {
        defaultDownloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + "/DOPE";
    }
    destEdit_->setText(QDir::toNativeSeparators(defaultDownloads));
    connect(destEdit_, &QLineEdit::textChanged, this, [this]() { UpdateDriveFreeSpace(); });
    destRow->addWidget(destEdit_, 1);

    auto* browseDestBtn = new QPushButton(QStringLiteral("Browse..."), saveCard);
    connect(browseDestBtn, &QPushButton::clicked, this, &AddTorrentDialog::OnBrowseDestination);
    destRow->addWidget(browseDestBtn);
    saveLay->addLayout(destRow);

    freeSpaceLabel_ = new QLabel(saveCard);
    freeSpaceLabel_->setStyleSheet(QStringLiteral("font-size: 11px; color: #94A3B8; background: transparent; border: none;"));
    saveLay->addWidget(freeSpaceLabel_);

    auto* catRow = new QHBoxLayout();
    auto* catLbl = new QLabel(QStringLiteral("Category:"), saveCard);
    catLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-weight: 600; background: transparent; border: none;"));
    categoryCombo_ = new QComboBox(saveCard);
    categoryCombo_->addItems({
        QStringLiteral("General"),
        QStringLiteral("Games & Archives"),
        QStringLiteral("Video"),
        QStringLiteral("Programs"),
        QStringLiteral("Music"),
        QStringLiteral("Documents")
    });
    catRow->addWidget(catLbl);
    catRow->addWidget(categoryCombo_, 1);
    saveLay->addLayout(catRow);

    startNowCheck_ = new QCheckBox(QStringLiteral("Start torrent immediately"), saveCard);
    startNowCheck_->setChecked(true);
    sequentialCheck_ = new QCheckBox(QStringLiteral("Download in sequential order"), saveCard);
    firstLastCheck_ = new QCheckBox(QStringLiteral("Download first and last pieces first"), saveCard);
    saveLay->addWidget(startNowCheck_);
    saveLay->addWidget(sequentialCheck_);
    saveLay->addWidget(firstLastCheck_);

    leftLay->addWidget(saveCard);

    // Torrent Information Summary Card
    auto* infoCard = new QFrame(leftPane);
    infoCard->setStyleSheet(dark_
        ? QStringLiteral("QFrame { background-color: rgba(18, 23, 30, 205); border: 1px solid #283240; border-radius: 9px; }")
        : QStringLiteral("QFrame { background-color: #FFFDF8; border: 1px solid #D4CCB8; border-radius: 9px; }"));
    auto* infoForm = new QFormLayout(infoCard);
    infoForm->setContentsMargins(12, 12, 12, 12);
    infoForm->setSpacing(6);

    auto makeMetaVal = [&](const QString& init) {
        auto* l = new QLabel(init, infoCard);
        l->setWordWrap(true);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setStyleSheet(QStringLiteral("font-size: 11.5px; color: #E2E8F0; background: transparent; border: none;"));
        return l;
    };
    auto makeMetaKey = [&](const QString& text) {
        auto* l = new QLabel(text, infoCard);
        l->setStyleSheet(QStringLiteral("font-size: 11.5px; font-weight: 600; color: #94A3B8; background: transparent; border: none;"));
        return l;
    };

    metaNameLabel_ = makeMetaVal(QStringLiteral("--"));
    metaSizeLabel_ = makeMetaVal(QStringLiteral("--"));
    metaHashLabel_ = makeMetaVal(QStringLiteral("--"));
    metaCommentLabel_ = makeMetaVal(QStringLiteral("--"));

    infoForm->addRow(makeMetaKey(QStringLiteral("Name:")), metaNameLabel_);
    infoForm->addRow(makeMetaKey(QStringLiteral("Total Size:")), metaSizeLabel_);
    infoForm->addRow(makeMetaKey(QStringLiteral("Info Hash v1:")), metaHashLabel_);
    infoForm->addRow(makeMetaKey(QStringLiteral("Details:")), metaCommentLabel_);

    leftLay->addWidget(infoCard, 1);
    splitter->addWidget(leftPane);

    // --- RIGHT PANE: Selectable Content File Tree ---
    auto* rightPane = new QFrame(splitter);
    rightPane->setStyleSheet(dark_
        ? QStringLiteral("QFrame { background-color: rgba(16, 20, 27, 210); border: 1px solid #283240; border-radius: 9px; }")
        : QStringLiteral("QFrame { background-color: #FFFDF8; border: 1px solid #D4CCB8; border-radius: 9px; }"));
    auto* rightLay = new QVBoxLayout(rightPane);
    rightLay->setContentsMargins(10, 10, 10, 10);
    rightLay->setSpacing(8);

    auto* treeTools = new QHBoxLayout();
    treeTools->setSpacing(6);
    auto* selAllBtn = new QPushButton(QStringLiteral("Select All"), rightPane);
    selAllBtn->setObjectName(QStringLiteral("pillButton"));
    connect(selAllBtn, &QPushButton::clicked, this, &AddTorrentDialog::OnSelectAllFiles);

    auto* selNoneBtn = new QPushButton(QStringLiteral("Select None"), rightPane);
    selNoneBtn->setObjectName(QStringLiteral("pillButton"));
    connect(selNoneBtn, &QPushButton::clicked, this, &AddTorrentDialog::OnSelectNoFiles);

    fileFilterEdit_ = new QLineEdit(rightPane);
    fileFilterEdit_->setPlaceholderText(QStringLiteral("Filter files..."));
    connect(fileFilterEdit_, &QLineEdit::textChanged, this, &AddTorrentDialog::OnFilterFilesChanged);

    treeTools->addWidget(selAllBtn);
    treeTools->addWidget(selNoneBtn);
    treeTools->addWidget(fileFilterEdit_, 1);
    rightLay->addLayout(treeTools);

    fileTree_ = new QTreeWidget(rightPane);
    fileTree_->setColumnCount(2);
    fileTree_->setHeaderLabels({QStringLiteral("File / Folder"), QStringLiteral("Size")});
    fileTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    fileTree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    fileTree_->setAlternatingRowColors(true);
    connect(fileTree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int col) {
        if (col != 0 || !item) return;
        fileTree_->blockSignals(true);
        SetTreeCheckStateRecursive(item, item->checkState(0));
        fileTree_->blockSignals(false);
    });
    rightLay->addWidget(fileTree_, 1);

    splitter->addWidget(rightPane);
    splitter->setStretchFactor(0, 4);
    splitter->setStretchFactor(1, 5);
    root->addWidget(splitter, 1);

    // Bottom buttons
    auto* btnLayout = new QHBoxLayout();
    btnLayout->setSpacing(8);
    btnLayout->addStretch();

    auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    startButton_ = new QPushButton(QStringLiteral("Add Torrent"), this);
    startButton_->setObjectName(QStringLiteral("primaryButton"));
    startButton_->setDefault(true);
    connect(startButton_, &QPushButton::clicked, this, &QDialog::accept);

    btnLayout->addWidget(cancelBtn);
    btnLayout->addWidget(startButton_);
    root->addLayout(btnLayout);

    UpdateDriveFreeSpace();

    metadataPollTimer_ = new QTimer(this);
    metadataPollTimer_->setInterval(350);
    connect(metadataPollTimer_, &QTimer::timeout, this, &AddTorrentDialog::OnPollMagnetMetadata);

    // Pre-fill from clipboard if it contains a magnet link
    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard) {
        QString clipText = clipboard->text().trimmed();
        if (clipText.startsWith(QStringLiteral("magnet:?"), Qt::CaseInsensitive)) {
            sourceEdit_->setText(clipText);
        }
    }
}

AddTorrentDialog::~AddTorrentDialog() {
    StopMetadataPreview();
}

void AddTorrentDialog::StopMetadataPreview() {
    if (metadataPollTimer_ && metadataPollTimer_->isActive()) {
        metadataPollTimer_->stop();
    }
    if (!activePreviewHash_.empty()) {
        if (auto bt = DownloadManager::Instance().GetTorrentEngine()) {
            bt->CancelMetadataPreview(activePreviewHash_);
        }
        activePreviewHash_.clear();
    }
}

void AddTorrentDialog::paintEvent(QPaintEvent* event) {
    if (dark_ && !backdrop_.isNull()) {
        QPainter p(this);
        PaintObsidianBackdrop(p, rect(), backdrop_, 0.45);
    } else {
        QDialog::paintEvent(event);
    }
}

void AddTorrentDialog::UpdateDriveFreeSpace() {
    if (!freeSpaceLabel_ || !destEdit_) return;
    QString p = QDir::fromNativeSeparators(destEdit_->text().trimmed());
    while (!p.isEmpty() && !QDir(p).exists()) {
        QString next = QFileInfo(p).absolutePath();
        if (next == p) break;
        p = next;
    }
    QStorageInfo st(p.isEmpty() ? QDir::rootPath() : p);
    if (st.isValid()) {
        QString freeStr = TransferTableModel::FormatBytes(static_cast<uint64_t>(std::max<qint64>(0, st.bytesAvailable())));
        freeSpaceLabel_->setText(QString("Free space on %1: %2 (%3)")
            .arg(QDir::toNativeSeparators(st.rootPath()), freeStr, QString::fromLatin1(st.fileSystemType())));
    } else {
        freeSpaceLabel_->setText(QStringLiteral("Free space: unavailable"));
    }
}

void AddTorrentDialog::OnSourceChanged(const QString& text) {
    PopulatePreviewFromSource(text.trimmed());
}

void AddTorrentDialog::PopulateFileTree(const dope::TorrentPreviewInfo& info) {
    fileTree_->blockSignals(true);
    fileTree_->clear();
    totalTorrentFiles_ = static_cast<int>(info.files.size());
    resolvedInfoHash_ = QString::fromStdString(info.infoHash);

    metaNameLabel_->setText(QString::fromStdString(info.name));
    metaSizeLabel_->setText(QString("%1 (%2 pieces)")
        .arg(TransferTableModel::FormatBytes(info.totalBytes))
        .arg(info.numPieces));
    metaHashLabel_->setText(QString::fromStdString(info.infoHash));
    metaCommentLabel_->setText(info.comment.empty()
        ? QString("%1 file(s) ready — check or uncheck files before starting").arg(totalTorrentFiles_)
        : QString::fromStdString(info.comment));

    // Build nested folder tree cleanly + roll up folder byte totals
    QMap<QString, QTreeWidgetItem*> folderNodes;
    QMap<QString, uint64_t> folderBytes;
    for (const auto& f : info.files) {
        QString rel = QString::fromStdString(f.path);
        rel.replace('\\', '/');
        QStringList parts = rel.split('/', Qt::SkipEmptyParts);
        QTreeWidgetItem* parentNode = nullptr;
        QString curPath;
        for (int i = 0; i < parts.size() - 1; ++i) {
            curPath = curPath.isEmpty() ? parts[i] : (curPath + "/" + parts[i]);
            if (!folderNodes.contains(curPath)) {
                auto* fNode = parentNode ? new QTreeWidgetItem(parentNode) : new QTreeWidgetItem(fileTree_);
                fNode->setText(0, parts[i]);
                fNode->setIcon(0, IconProvider::Folder());
                fNode->setFlags(fNode->flags() | Qt::ItemIsUserCheckable);
                fNode->setCheckState(0, Qt::Checked);
                fNode->setData(0, Qt::UserRole, -1);
                folderNodes.insert(curPath, fNode);
            }
            folderBytes[curPath] += f.size;
            parentNode = folderNodes.value(curPath);
        }
        QString leafName = parts.isEmpty() ? rel : parts.last();
        auto* leaf = parentNode ? new QTreeWidgetItem(parentNode) : new QTreeWidgetItem(fileTree_);
        leaf->setText(0, leafName);
        leaf->setText(1, TransferTableModel::FormatBytes(f.size));
        leaf->setIcon(0, IconProvider::FileIconForName(leafName, Protocol::DirectHttp));
        leaf->setFlags(leaf->flags() | Qt::ItemIsUserCheckable);
        leaf->setCheckState(0, Qt::Checked);
        leaf->setData(0, Qt::UserRole, f.index);
    }
    for (auto it = folderNodes.begin(); it != folderNodes.end(); ++it) {
        it.value()->setText(1, TransferTableModel::FormatBytes(folderBytes.value(it.key(), 0)));
    }
    fileTree_->expandAll();
    fileTree_->blockSignals(false);
}

void AddTorrentDialog::OnPollMagnetMetadata() {
    if (activePreviewHash_.empty()) {
        if (metadataPollTimer_) metadataPollTimer_->stop();
        return;
    }
    auto bt = DownloadManager::Instance().GetTorrentEngine();
    if (!bt) {
        if (metadataPollTimer_) metadataPollTimer_->stop();
        return;
    }

    ++metadataPollTicks_;
    TorrentPreviewInfo info = bt->PollMetadataPreview(activePreviewHash_);
    if (info.hasMetadata && !info.files.empty()) {
        if (metadataPollTimer_) metadataPollTimer_->stop();
        PopulateFileTree(info);
        return;
    }

    // Update live swarm discovery status while peers deliver metadata
    QString dots = QString(QStringLiteral(".")).repeated((metadataPollTicks_ % 3) + 1);
    QString peerMsg = (info.peersConnected > 0)
        ? QString("Downloading file list from %1 peer(s)%2").arg(info.peersConnected).arg(dots)
        : QString("Connecting to trackers & DHT for file list%1").arg(dots);
    metaSizeLabel_->setText(peerMsg);
    if (fileTree_->topLevelItemCount() == 1) {
        auto* placeholder = fileTree_->topLevelItem(0);
        if (placeholder && placeholder->data(0, Qt::UserRole).toInt() == -2) {
            placeholder->setText(1, peerMsg);
        }
    }
}

void AddTorrentDialog::PopulatePreviewFromSource(const QString& src) {
    StopMetadataPreview();
    fileTree_->blockSignals(true);
    fileTree_->clear();
    totalTorrentFiles_ = 0;
    resolvedInfoHash_.clear();

    if (src.isEmpty()) {
        metaNameLabel_->setText(QStringLiteral("--"));
        metaSizeLabel_->setText(QStringLiteral("--"));
        metaHashLabel_->setText(QStringLiteral("--"));
        metaCommentLabel_->setText(QStringLiteral("Paste a magnet link or browse for a .torrent file."));
        fileTree_->blockSignals(false);
        return;
    }

    if (src.startsWith(QStringLiteral("magnet:?"), Qt::CaseInsensitive)) {
        auto info = TorrentEngine::InspectMagnetUri(src.toStdString());
        if (info.valid) {
            resolvedInfoHash_ = QString::fromStdString(info.infoHash);
            metaNameLabel_->setText(QString::fromStdString(info.name));
            metaSizeLabel_->setText(QStringLiteral("Fetching file list from swarm..."));
            metaHashLabel_->setText(resolvedInfoHash_);
            metaCommentLabel_->setText(QStringLiteral("Connecting to peers to preview every file before downloading (zero disk write)."));

            auto* item = new QTreeWidgetItem(fileTree_);
            item->setText(0, QString::fromStdString(info.name));
            item->setText(1, QStringLiteral("Fetching metadata from swarm..."));
            item->setIcon(0, IconProvider::SidebarTorrentFile());
            item->setData(0, Qt::UserRole, -2);
            fileTree_->blockSignals(false);

            // Start live background peer metadata fetch (just like qBittorrent!)
            if (auto bt = DownloadManager::Instance().GetTorrentEngine()) {
                activePreviewHash_ = bt->StartMetadataPreview(src.toStdString());
                metadataPollTicks_ = 0;
                if (!activePreviewHash_.empty()) {
                    // Immediate check in case metadata is already cached or already in session
                    TorrentPreviewInfo immediate = bt->PollMetadataPreview(activePreviewHash_);
                    if (immediate.hasMetadata && !immediate.files.empty()) {
                        PopulateFileTree(immediate);
                    } else if (metadataPollTimer_) {
                        metadataPollTimer_->start();
                    }
                }
            }
            return;
        } else {
            metaNameLabel_->setText(QStringLiteral("Invalid magnet link"));
            metaCommentLabel_->setText(QString::fromStdString(info.errorMessage));
        }
        fileTree_->blockSignals(false);
        return;
    }

    QFileInfo fi(src);
    if (fi.exists() && fi.isFile()) {
        fileTree_->blockSignals(false);
        auto info = TorrentEngine::InspectTorrentFile(src.toStdString());
        if (info.valid) {
            PopulateFileTree(info);
        } else {
            metaNameLabel_->setText(QStringLiteral("Unable to parse torrent file"));
            metaCommentLabel_->setText(QString::fromStdString(info.errorMessage));
        }
        return;
    }
    fileTree_->blockSignals(false);
}

void AddTorrentDialog::SetTreeCheckStateRecursive(QTreeWidgetItem* item, Qt::CheckState state) {
    if (!item) return;
    item->setCheckState(0, state);
    for (int i = 0; i < item->childCount(); ++i) {
        SetTreeCheckStateRecursive(item->child(i), state);
    }
}

void AddTorrentDialog::OnSelectAllFiles() {
    fileTree_->blockSignals(true);
    for (int i = 0; i < fileTree_->topLevelItemCount(); ++i) {
        SetTreeCheckStateRecursive(fileTree_->topLevelItem(i), Qt::Checked);
    }
    fileTree_->blockSignals(false);
}

void AddTorrentDialog::OnSelectNoFiles() {
    fileTree_->blockSignals(true);
    for (int i = 0; i < fileTree_->topLevelItemCount(); ++i) {
        SetTreeCheckStateRecursive(fileTree_->topLevelItem(i), Qt::Unchecked);
    }
    fileTree_->blockSignals(false);
}

void AddTorrentDialog::OnFilterFilesChanged(const QString& filter) {
    QString q = filter.trimmed().toLower();
    std::function<bool(QTreeWidgetItem*)> applyFilter = [&](QTreeWidgetItem* item) -> bool {
        if (!item) return false;
        bool matchSelf = q.isEmpty() || item->text(0).toLower().contains(q);
        bool anyChild = false;
        for (int i = 0; i < item->childCount(); ++i) {
            if (applyFilter(item->child(i))) anyChild = true;
        }
        bool vis = matchSelf || anyChild;
        item->setHidden(!vis);
        return vis;
    };
    for (int i = 0; i < fileTree_->topLevelItemCount(); ++i) {
        applyFilter(fileTree_->topLevelItem(i));
    }
}

std::vector<int> AddTorrentDialog::GetSelectedFilePriorities() const {
    if (totalTorrentFiles_ <= 0) return {};
    std::vector<int> prios(static_cast<size_t>(totalTorrentFiles_), 4);
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* item) {
        if (!item) return;
        int idx = item->data(0, Qt::UserRole).toInt();
        if (idx >= 0 && idx < totalTorrentFiles_) {
            prios[static_cast<size_t>(idx)] = (item->checkState(0) == Qt::Checked) ? 4 : 0;
        }
        for (int i = 0; i < item->childCount(); ++i) {
            walk(item->child(i));
        }
    };
    for (int i = 0; i < fileTree_->topLevelItemCount(); ++i) {
        walk(fileTree_->topLevelItem(i));
    }
    return prios;
}

void AddTorrentDialog::OnBrowseTorrentFile() {
    QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Select Torrent File"), QString(),
                                                QStringLiteral("Torrent Files (*.torrent);;All Files (*.*)"));
    if (!file.isEmpty()) {
        sourceEdit_->setText(QDir::toNativeSeparators(file));
    }
}

void AddTorrentDialog::OnBrowseDestination() {
    QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Select Download Folder"), destEdit_->text());
    if (!dir.isEmpty()) {
        destEdit_->setText(QDir::toNativeSeparators(dir));
    }
}

void AddTorrentDialog::SetTorrentSource(const QString& src) {
    if (sourceEdit_) {
        sourceEdit_->setText(src);
    }
}

QString AddTorrentDialog::GetTorrentSource() const {
    return sourceEdit_->text().trimmed();
}

QString AddTorrentDialog::GetResolvedInfoHash() const {
    return resolvedInfoHash_;
}

QString AddTorrentDialog::GetDestinationPath() const {
    return destEdit_->text().trimmed();
}

QString AddTorrentDialog::GetCategory() const {
    return categoryCombo_ ? categoryCombo_->currentText() : QStringLiteral("General");
}

bool AddTorrentDialog::IsSequentialStreamingEnabled() const {
    return sequentialCheck_ && sequentialCheck_->isChecked();
}

bool AddTorrentDialog::IsFirstLastPiecePriorityEnabled() const {
    return firstLastCheck_ && firstLastCheck_->isChecked();
}

bool AddTorrentDialog::ShouldStartImmediately() const {
    return !startNowCheck_ || startNowCheck_->isChecked();
}

} // namespace dope::ui
