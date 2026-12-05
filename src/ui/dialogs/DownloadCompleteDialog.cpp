#include "DownloadCompleteDialog.hpp"
#include "ui/TransferTableModel.hpp"
#include "ui/IconProvider.hpp"
#include "ui/Win32Chrome.hpp"
#include "common/Config.hpp"
#include "db/Database.hpp"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QFrame>
#include <QDesktopServices>
#include <QUrl>
#include <QFileInfo>
#include <QDir>
#include <QProcess>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QFontMetrics>

namespace dope::ui {

DownloadCompleteDialog::DownloadCompleteDialog(const QString& sourceUrl,
                                               const QString& filePath,
                                               uint64_t totalBytes,
                                               QWidget* parent)
    : QDialog(parent),
      sourceUrl_(sourceUrl),
      filePath_(filePath) {
    setWindowTitle(QStringLiteral("Download Complete \u2014 DOPE"));
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::WindowMinimizeButtonHint);
    setMinimumSize(560, 275);
    resize(590, 290);

    dark_ = Config::Instance().GetString("ui.theme", "obsidian") != "paper";
    ApplyNativeTitleBarTheme(this, dark_);
    if (dark_) {
        backdrop_.load(QStringLiteral(":/art/bg_complete.jpg"));
    }

    auto* root = new QVBoxLayout(this);
    root->setSpacing(12);
    root->setContentsMargins(20, 18, 20, 18);

    QFileInfo fi(filePath_);
    uint64_t actualBytes = totalBytes > 0 ? totalBytes : static_cast<uint64_t>(std::max<qint64>(0, fi.size()));
    QString formattedBytes = TransferTableModel::FormatBytes(actualBytes);
    QString exactBytes = QLocale().toString(static_cast<qulonglong>(actualBytes));

    // Studio completion header card
    auto* headerCard = new QFrame(this);
    headerCard->setStyleSheet(dark_
        ? QStringLiteral("QFrame { background-color: rgba(16, 26, 24, 210); border: 1px solid rgba(16, 185, 129, 95); border-radius: 10px; }")
        : QStringLiteral("QFrame { background-color: #EEF9F4; border: 1px solid #A7F3D0; border-radius: 10px; }"));
    auto* headerRow = new QHBoxLayout(headerCard);
    headerRow->setContentsMargins(14, 12, 14, 12);
    headerRow->setSpacing(12);

    auto* iconLbl = new QLabel(headerCard);
    iconLbl->setFixedSize(44, 44);
    iconLbl->setAlignment(Qt::AlignCenter);
    iconLbl->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    iconLbl->setPixmap(IconProvider::SidebarCompleted().pixmap(38, 38));
    headerRow->addWidget(iconLbl);

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    auto* titleLbl = new QLabel(QStringLiteral("Download Complete"), headerCard);
    titleLbl->setStyleSheet(dark_
        ? QStringLiteral("font-size: 15px; font-weight: 700; color: #F1F5F9; background: transparent; border: none;")
        : QStringLiteral("font-size: 15px; font-weight: 700; color: #064E3B; background: transparent; border: none;"));

    QFontMetrics fm(font());
    QString shortName = fm.elidedText(fi.fileName(), Qt::ElideMiddle, 380);
    auto* subtitleLbl = new QLabel(QString("%1  ·  %2 (%3 bytes)").arg(shortName, formattedBytes, exactBytes), headerCard);
    subtitleLbl->setToolTip(fi.fileName());
    subtitleLbl->setStyleSheet(QStringLiteral("font-size: 12px; color: #34D399; font-weight: 600; background: transparent; border: none;"));

    titleCol->addWidget(titleLbl);
    titleCol->addWidget(subtitleLbl);
    headerRow->addLayout(titleCol, 1);
    root->addWidget(headerCard);

    auto* form = new QFormLayout();
    form->setSpacing(8);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    auto* addrEdit = new QLineEdit(sourceUrl_, this);
    addrEdit->setReadOnly(true);
    addrEdit->setFocusPolicy(Qt::ClickFocus);
    addrEdit->setCursorPosition(0);
    addrEdit->setToolTip(sourceUrl_);
    form->addRow(QStringLiteral("Address:"), addrEdit);

    QString nativePath = QDir::toNativeSeparators(fi.absoluteFilePath());
    auto* savedAsEdit = new QLineEdit(nativePath, this);
    savedAsEdit->setReadOnly(true);
    savedAsEdit->setFocusPolicy(Qt::ClickFocus);
    savedAsEdit->setCursorPosition(0);
    savedAsEdit->setToolTip(nativePath);
    form->addRow(QStringLiteral("Saved to:"), savedAsEdit);

    root->addLayout(form);

    dontShowCheck_ = new QCheckBox(QStringLiteral("Do not show this dialog again"), this);
    root->addWidget(dontShowCheck_);

    root->addStretch();

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);

    auto* openBtn = new QPushButton(QStringLiteral("Open File"), this);
    connect(openBtn, &QPushButton::clicked, this, &DownloadCompleteDialog::OnOpenClicked);

    auto* openWithBtn = new QPushButton(QStringLiteral("Open With..."), this);
    connect(openWithBtn, &QPushButton::clicked, this, &DownloadCompleteDialog::OnOpenWithClicked);

    auto* openFolderBtn = new QPushButton(IconProvider::Folder(), QStringLiteral("  Open Folder"), this);
    openFolderBtn->setIconSize(QSize(16, 16));
    connect(openFolderBtn, &QPushButton::clicked, this, &DownloadCompleteDialog::OnOpenFolderClicked);

    auto* closeBtn = new QPushButton(QStringLiteral("Close"), this);
    closeBtn->setObjectName(QStringLiteral("primaryButton"));
    closeBtn->setDefault(true);
    connect(closeBtn, &QPushButton::clicked, this, &DownloadCompleteDialog::OnCloseClicked);

    btnRow->addWidget(openBtn);
    btnRow->addWidget(openWithBtn);
    btnRow->addWidget(openFolderBtn);
    btnRow->addStretch();
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    closeBtn->setFocus();
}

void DownloadCompleteDialog::paintEvent(QPaintEvent* event) {
    if (dark_ && !backdrop_.isNull()) {
        QPainter p(this);
        PaintObsidianBackdrop(p, rect(), backdrop_, 0.52);
    } else {
        QDialog::paintEvent(event);
    }
}

void DownloadCompleteDialog::PersistShowPreference() {
    if (dontShowCheck_ && dontShowCheck_->isChecked()) {
        Config::Instance().SetBool("ui.show_complete_dialog", false);
        if (Database::Instance().IsOpen()) {
            Database::Instance().SetConfigValue("ui.show_complete_dialog", "0");
        }
    }
}

void DownloadCompleteDialog::OnOpenClicked() {
    PersistShowPreference();
    QFileInfo fi(filePath_);
    if (!fi.exists()) {
        QMessageBox::warning(this, QStringLiteral("File Not Found"),
                             QStringLiteral("The downloaded file could not be found:\n%1").arg(filePath_));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()));
    accept();
}

void DownloadCompleteDialog::OnOpenWithClicked() {
    PersistShowPreference();
    QFileInfo fi(filePath_);
    if (!fi.exists()) {
        QMessageBox::warning(this, QStringLiteral("File Not Found"),
                             QStringLiteral("The downloaded file could not be found:\n%1").arg(filePath_));
        return;
    }
#ifdef _WIN32
    QProcess::startDetached(QStringLiteral("rundll32.exe"),
                            {QStringLiteral("shell32.dll,OpenAs_RunDLL"), QDir::toNativeSeparators(fi.absoluteFilePath())});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()));
#endif
    accept();
}

void DownloadCompleteDialog::OnOpenFolderClicked() {
    PersistShowPreference();
    QFileInfo fi(filePath_);
#ifdef _WIN32
    if (fi.exists()) {
        QProcess::startDetached(QStringLiteral("explorer.exe"),
                                {QStringLiteral("/select,"), QDir::toNativeSeparators(fi.absoluteFilePath())});
    } else if (fi.dir().exists()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(fi.dir().absolutePath()));
    }
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.dir().absolutePath()));
#endif
    accept();
}

void DownloadCompleteDialog::OnCloseClicked() {
    PersistShowPreference();
    accept();
}

} // namespace dope::ui
