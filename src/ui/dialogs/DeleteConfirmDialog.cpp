#include "DeleteConfirmDialog.hpp"
#include "ui/IconProvider.hpp"
#include "ui/Win32Chrome.hpp"
#include "common/Config.hpp"
#include "db/Database.hpp"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QFrame>
#include <QStyle>

namespace dope::ui {

DeleteConfirmDialog::DeleteConfirmDialog(const QStringList& fileNames,
                                         bool precheckDeleteDisk,
                                         const QString& customTitle,
                                         QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(customTitle.isEmpty() ? QStringLiteral("Remove Transfer") : customTitle);
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint));
    setMinimumWidth(480);
    setModal(true);

    bool dark = Config::Instance().GetString("ui.theme", "obsidian") != "paper";
    ApplyNativeTitleBarTheme(this, dark);

    bool prefLocked = Config::Instance().GetBool("ui.delete_disk_locked", false);
    bool rememberedDefault = Config::Instance().GetBool("ui.delete_disk_default", false);
    bool initialDeleteDisk = precheckDeleteDisk ? true : (prefLocked ? rememberedDefault : false);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(12);
    root->setContentsMargins(20, 18, 20, 18);

    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(12);

    auto* iconLbl = new QLabel(this);
    iconLbl->setPixmap(IconProvider::Remove().pixmap(32, 32));
    headerRow->addWidget(iconLbl, 0, Qt::AlignTop);

    auto* textCol = new QVBoxLayout();
    textCol->setSpacing(4);

    QString heading = (fileNames.size() == 1)
        ? QString("Remove \"%1\" from DOPE?").arg(fileNames.first())
        : QString("Remove %1 selected transfers from DOPE?").arg(fileNames.size());
    auto* titleLbl = new QLabel(heading, this);
    titleLbl->setStyleSheet(QStringLiteral("font-size: 13.5px; font-weight: 700;"));
    titleLbl->setWordWrap(true);
    textCol->addWidget(titleLbl);

    auto* subLbl = new QLabel(QStringLiteral("The transfer entry will be removed from the list and database."), this);
    subLbl->setStyleSheet(QStringLiteral("font-size: 11.5px; color: #94A3B8;"));
    subLbl->setWordWrap(true);
    textCol->addWidget(subLbl);

    headerRow->addLayout(textCol, 1);
    root->addLayout(headerRow);

    // qBittorrent-style single checkbox + lock toggle to remember disk-delete preference
    auto* optCard = new QFrame(this);
    optCard->setStyleSheet(dark
        ? QStringLiteral("QFrame { background-color: #161B22; border: 1px solid #28313E; border-radius: 7px; }")
        : QStringLiteral("QFrame { background-color: #EFEAE0; border: 1px solid #D4CCB8; border-radius: 7px; }"));
    auto* optRow = new QHBoxLayout(optCard);
    optRow->setContentsMargins(12, 9, 10, 9);
    optRow->setSpacing(8);

    deleteFromDiskCheck_ = new QCheckBox(QStringLiteral("Also permanently delete content files on disk"), optCard);
    deleteFromDiskCheck_->setChecked(initialDeleteDisk);
    optRow->addWidget(deleteFromDiskCheck_, 1);

    lockPrefBtn_ = new QToolButton(optCard);
    lockPrefBtn_->setCheckable(true);
    lockPrefBtn_->setChecked(prefLocked);
    lockPrefBtn_->setText(prefLocked ? QStringLiteral("Remembered") : QStringLiteral("Remember"));
    lockPrefBtn_->setToolTip(QStringLiteral("Lock and remember this disk-deletion preference for future removals"));
    lockPrefBtn_->setStyleSheet(QStringLiteral("padding: 3px 8px; font-size: 11px;"));
    optRow->addWidget(lockPrefBtn_);
    root->addWidget(optCard);

    auto* warnLbl = new QLabel(QStringLiteral("Files deleted from disk are removed permanently and cannot be restored from the Recycle Bin."), this);
    warnLbl->setStyleSheet(QStringLiteral("font-size: 11px; color: #FB7185;"));
    warnLbl->setWordWrap(true);
    warnLbl->setVisible(initialDeleteDisk);
    root->addWidget(warnLbl);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();

    auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    auto* confirmBtn = new QPushButton(initialDeleteDisk ? QStringLiteral("Delete Files") : QStringLiteral("Remove"), this);
    confirmBtn->setObjectName(initialDeleteDisk ? QStringLiteral("dangerButton") : QStringLiteral("primaryButton"));
    confirmBtn->setDefault(true);
    connect(confirmBtn, &QPushButton::clicked, this, [this]() {
        if (lockPrefBtn_) {
            bool locked = lockPrefBtn_->isChecked();
            bool delDef = deleteFromDiskCheck_ && deleteFromDiskCheck_->isChecked();
            Config::Instance().SetBool("ui.delete_disk_locked", locked);
            Config::Instance().SetBool("ui.delete_disk_default", locked ? delDef : false);
            if (Database::Instance().IsOpen()) {
                Database::Instance().SetConfigValue("ui.delete_disk_locked", locked ? "1" : "0");
                Database::Instance().SetConfigValue("ui.delete_disk_default", (locked && delDef) ? "1" : "0");
            }
        }
        accept();
    });

    connect(deleteFromDiskCheck_, &QCheckBox::toggled, this, [warnLbl, confirmBtn](bool checked) {
        warnLbl->setVisible(checked);
        confirmBtn->setText(checked ? QStringLiteral("Delete Files") : QStringLiteral("Remove"));
        confirmBtn->setObjectName(checked ? QStringLiteral("dangerButton") : QStringLiteral("primaryButton"));
        confirmBtn->style()->unpolish(confirmBtn);
        confirmBtn->style()->polish(confirmBtn);
    });

    connect(lockPrefBtn_, &QToolButton::toggled, this, [this](bool checked) {
        lockPrefBtn_->setText(checked ? QStringLiteral("Remembered") : QStringLiteral("Remember"));
    });

    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(confirmBtn);
    root->addLayout(btnRow);
}

} // namespace dope::ui
