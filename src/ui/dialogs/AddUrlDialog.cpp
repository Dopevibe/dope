#include "AddUrlDialog.hpp"
#include "ui/TransferTableModel.hpp"
#include "ui/Win32Chrome.hpp"
#include "common/Config.hpp"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFileDialog>
#include <QClipboard>
#include <QApplication>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QDir>

namespace dope::ui {

AddUrlDialog::AddUrlDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("Add Download URL"));
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::WindowMinimizeButtonHint);
    setMinimumSize(620, 410);
    resize(660, 430);
    setModal(true);
    ApplyNativeTitleBarTheme(this, Config::Instance().GetString("ui.theme", "obsidian") != "paper");

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(12);
    mainLayout->setContentsMargins(18, 18, 18, 18);

    // URL input row
    auto* urlLayout = new QVBoxLayout();
    auto* urlLabel = new QLabel(QStringLiteral("Address / URL:"), this);
    urlLabel->setStyleSheet("font-weight: 600; color: #9ca3af; font-size: 11.5px;");
    urlEdit_ = new QLineEdit(this);
    urlEdit_->setPlaceholderText(QStringLiteral("https://... or http://..."));

    QClipboard* clipboard = QApplication::clipboard();
    QString clipText = clipboard->text().trimmed();
    if (clipText.startsWith("http://") || clipText.startsWith("https://") || clipText.startsWith("ftp://")) {
        urlEdit_->setText(clipText);
    }

    urlLayout->addWidget(urlLabel);
    urlLayout->addWidget(urlEdit_);
    mainLayout->addLayout(urlLayout);

    // File name row
    auto* fnLayout = new QVBoxLayout();
    auto* fnLabel = new QLabel(QStringLiteral("File Name:"), this);
    fnLabel->setStyleSheet("font-weight: 600; color: #9ca3af; font-size: 11.5px;");
    fileNameEdit_ = new QLineEdit(this);
    fileNameEdit_->setPlaceholderText(QStringLiteral("filename.mp4"));
    fnLayout->addWidget(fnLabel);
    fnLayout->addWidget(fileNameEdit_);
    mainLayout->addLayout(fnLayout);

    // Destination path row
    auto* destLayout = new QVBoxLayout();
    auto* destLabel = new QLabel(QStringLiteral("Save to Directory:"), this);
    destLabel->setStyleSheet("font-weight: 600; color: #9ca3af; font-size: 11.5px;");

    auto* destInputLayout = new QHBoxLayout();
    destInputLayout->setSpacing(8);
    destEdit_ = new QLineEdit(this);
    QString defaultDownloads = QString::fromStdString(Config::Instance().GetString("downloads.default_path"));
    if (defaultDownloads.isEmpty()) {
        defaultDownloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + "/DOPE";
    }
    destEdit_->setText(QDir::toNativeSeparators(defaultDownloads));

    auto* browseBtn = new QPushButton(QStringLiteral("Browse..."), this);
    browseBtn->setMinimumWidth(90);
    connect(browseBtn, &QPushButton::clicked, this, &AddUrlDialog::OnBrowseDestination);

    destInputLayout->addWidget(destEdit_, 1);
    destInputLayout->addWidget(browseBtn);

    destLayout->addWidget(destLabel);
    destLayout->addLayout(destInputLayout);

    auto* driveRow = new QHBoxLayout();
    driveRow->setSpacing(6);
    for (const QStorageInfo& vol : QStorageInfo::mountedVolumes()) {
        if (!vol.isValid() || !vol.isReady() || vol.isReadOnly()) continue;
        QString rp = QDir::toNativeSeparators(vol.rootPath());
        double freeGb = static_cast<double>(vol.bytesAvailable()) / (1024.0 * 1024.0 * 1024.0);
        auto* pill = new QPushButton(QString("%1 (%2 GB)").arg(rp, QString::number(freeGb, 'f', 0)), this);
        pill->setObjectName(QStringLiteral("pillButton"));
        connect(pill, &QPushButton::clicked, this, [this, rp, defaultDownloads]() {
            if (rp.startsWith("C:", Qt::CaseInsensitive)) {
                destEdit_->setText(QDir::toNativeSeparators(defaultDownloads));
            } else {
                destEdit_->setText(rp);
            }
        });
        driveRow->addWidget(pill);
    }
    driveRow->addStretch();
    destLayout->addLayout(driveRow);

    mainLayout->addLayout(destLayout);

    // Category and File Size row
    auto* catLayout = new QHBoxLayout();
    auto* catLabel = new QLabel(QStringLiteral("Category:"), this);
    catLabel->setStyleSheet("color: #9ca3af; font-size: 11.5px; font-weight: 600;");

    categoryCombo_ = new QComboBox(this);
    categoryCombo_->addItems({
        QStringLiteral("Auto Detect"),
        QStringLiteral("Videos (.mp4, .mkv, .webm)"),
        QStringLiteral("Compressed (.zip, .rar, .7z, .iso)"),
        QStringLiteral("Programs (.exe, .msi)"),
        QStringLiteral("Music (.mp3, .flac)"),
        QStringLiteral("Documents (.pdf, .docx)")
    });

    catLayout->addWidget(catLabel);
    catLayout->addWidget(categoryCombo_, 1);

    fileSizeLabel_ = new QLabel(this);
    fileSizeLabel_->setStyleSheet("color: #60a5fa; font-size: 11.5px; font-weight: 600; margin-left: 12px;");
    fileSizeLabel_->setText(QStringLiteral("Estimated Size: Pending"));
    catLayout->addWidget(fileSizeLabel_);

    mainLayout->addLayout(catLayout);
    mainLayout->addStretch();

    // Action buttons
    auto* btnLayout = new QHBoxLayout();
    btnLayout->setSpacing(8);
    btnLayout->addStretch();

    auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    downloadLaterBtn_ = new QPushButton(QStringLiteral("Download Later"), this);
    connect(downloadLaterBtn_, &QPushButton::clicked, this, [this]() {
        startImmediately_ = false;
        accept();
    });

    startButton_ = new QPushButton(QStringLiteral("Start Download"), this);
    startButton_->setObjectName("primaryButton");
    startButton_->setDefault(true);
    connect(startButton_, &QPushButton::clicked, this, [this]() {
        startImmediately_ = true;
        accept();
    });

    btnLayout->addWidget(cancelBtn);
    btnLayout->addWidget(downloadLaterBtn_);
    btnLayout->addWidget(startButton_);
    mainLayout->addLayout(btnLayout);

    connect(urlEdit_, &QLineEdit::textChanged, this, &AddUrlDialog::OnUrlChanged);
}

void AddUrlDialog::SetInitialValues(const QString& url, const QString& suggestedFileName, const QString& category, uint64_t fileSize) {
    urlEdit_->setText(url);
    if (!suggestedFileName.isEmpty()) {
        fileNameEdit_->setText(suggestedFileName);
    }
    if (!category.isEmpty()) {
        if (category.contains("Video", Qt::CaseInsensitive) || category.contains("MP4", Qt::CaseInsensitive)) {
            categoryCombo_->setCurrentIndex(1);
        } else if (category.contains("Audio", Qt::CaseInsensitive) || category.contains("Music", Qt::CaseInsensitive)) {
            categoryCombo_->setCurrentIndex(4);
        }
    }
    if (fileSize > 0 && fileSizeLabel_) {
        fileSizeLabel_->setText(QString("Estimated Size: %1").arg(TransferTableModel::FormatBytes(fileSize)));
    }
}

void AddUrlDialog::OnBrowseDestination() {
    QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Select Download Folder"), destEdit_->text());
    if (!dir.isEmpty()) {
        destEdit_->setText(dir);
    }
}

void AddUrlDialog::OnUrlChanged(const QString& text) {
    startButton_->setEnabled(!text.trimmed().isEmpty());
}

QString AddUrlDialog::GetUrl() const {
    return urlEdit_->text().trimmed();
}

QString AddUrlDialog::GetFileName() const {
    return fileNameEdit_ ? fileNameEdit_->text().trimmed() : QString();
}

QString AddUrlDialog::GetDestinationPath() const {
    QString dir = destEdit_->text().trimmed();
    QString fn = GetFileName();
    if (!fn.isEmpty()) {
        return dir + "/" + fn;
    }
    return dir;
}

bool AddUrlDialog::ShouldStartImmediately() const {
    return startImmediately_;
}

QString AddUrlDialog::GetCategory() const {
    return categoryCombo_->currentText();
}

} // namespace dope::ui
