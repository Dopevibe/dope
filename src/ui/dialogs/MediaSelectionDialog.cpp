#include "MediaSelectionDialog.hpp"
#include "ui/TransferTableModel.hpp"
#include "ui/Win32Chrome.hpp"
#include "common/Config.hpp"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QFileDialog>
#include <QStandardPaths>
#include <QDir>

namespace dope::ui {

MediaSelectionDialog::MediaSelectionDialog(const std::string& title,
                                           const std::string& sourceUrl,
                                           const std::vector<MediaStreamCandidate>& streams,
                                           QWidget* parent)
    : QDialog(parent), streams_(streams) {
    setWindowTitle(QStringLiteral("Select Media Stream"));
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::WindowMinimizeButtonHint);
    resize(660, 410);
    ApplyNativeTitleBarTheme(this, Config::Instance().GetString("ui.theme", "obsidian") != "paper");
    SetupUi(title, sourceUrl, streams);
}

void MediaSelectionDialog::SetupUi(const std::string& title, const std::string& sourceUrl, const std::vector<MediaStreamCandidate>& streams) {
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(12);
    mainLayout->setContentsMargins(16, 16, 16, 16);

    titleLabel_ = new QLabel(QString::fromStdString(title.empty() ? "Detected Video Streams" : title), this);
    titleLabel_->setStyleSheet("font-size: 14px; font-weight: 700; color: #f3f4f6;");
    titleLabel_->setWordWrap(true);
    mainLayout->addWidget(titleLabel_);

    QString srcText = QString::fromStdString(sourceUrl);
    sourceLabel_ = new QLabel(QString("Source: %1").arg(fontMetrics().elidedText(srcText, Qt::ElideMiddle, 560)), this);
    sourceLabel_->setToolTip(srcText);
    sourceLabel_->setStyleSheet("font-size: 11.5px; color: #9ca3af;");
    mainLayout->addWidget(sourceLabel_);

    streamsTable_ = new QTableWidget(this);
    streamsTable_->setColumnCount(5);
    streamsTable_->setHorizontalHeaderLabels({
        QStringLiteral("Quality"),
        QStringLiteral("Format"),
        QStringLiteral("Size"),
        QStringLiteral("Audio"),
        QStringLiteral("Stream Name")
    });
    streamsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    streamsTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    streamsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    streamsTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    streamsTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);

    streamsTable_->verticalHeader()->setVisible(false);
    streamsTable_->setShowGrid(false);
    streamsTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    streamsTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    streamsTable_->setAlternatingRowColors(true);

    streamsTable_->setRowCount(static_cast<int>(streams.size()));
    for (int r = 0; r < static_cast<int>(streams.size()); ++r) {
        const auto& s = streams[r];
        QString qualityStr = QString::fromStdString(s.quality.empty() ? "Auto" : s.quality);
        QString formatStr = QString::fromStdString(s.format.empty() ? "MP4" : s.format);
        QString sizeStr = (s.contentLength > 0) ? TransferTableModel::FormatBytes(s.contentLength) : QStringLiteral("--");
        QString audioStr = s.format.find("Audio") != std::string::npos ? QStringLiteral("Audio Only") : QStringLiteral("Muxed");
        QString nameStr = QString::fromStdString(s.fileName.empty() ? "video.mp4" : s.fileName);

        streamsTable_->setItem(r, 0, new QTableWidgetItem(qualityStr));
        streamsTable_->setItem(r, 1, new QTableWidgetItem(formatStr));
        streamsTable_->setItem(r, 2, new QTableWidgetItem(sizeStr));
        streamsTable_->setItem(r, 3, new QTableWidgetItem(audioStr));
        streamsTable_->setItem(r, 4, new QTableWidgetItem(nameStr));
    }

    if (!streams.empty()) {
        streamsTable_->selectRow(0);
    }

    mainLayout->addWidget(streamsTable_, 1);

    auto* destLayout = new QHBoxLayout();
    destLayout->setSpacing(8);
    auto* destLabel = new QLabel(QStringLiteral("Save As:"), this);
    destLabel->setStyleSheet("color: #cbd5e1; font-weight: 600; font-size: 12px;");
    destLayout->addWidget(destLabel);

    QString defaultFolder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + "/DOPE/Video";
    QDir().mkpath(defaultFolder);
    QString suggestedFile = streams.empty() ? QStringLiteral("video.mp4") : QString::fromStdString(streams[0].fileName.empty() ? "video.mp4" : streams[0].fileName);
    destPathEdit_ = new QLineEdit(QDir::toNativeSeparators(defaultFolder + "/" + suggestedFile), this);
    destLayout->addWidget(destPathEdit_, 1);

    auto* browseBtn = new QPushButton(QStringLiteral("Browse..."), this);
    connect(browseBtn, &QPushButton::clicked, this, &MediaSelectionDialog::OnBrowseDestination);
    destLayout->addWidget(browseBtn);
    mainLayout->addLayout(destLayout);

    auto* btnLayout = new QHBoxLayout();
    btnLayout->setSpacing(8);
    btnLayout->addStretch();

    cancelBtn_ = new QPushButton(QStringLiteral("Cancel"), this);
    connect(cancelBtn_, &QPushButton::clicked, this, &QDialog::reject);
    btnLayout->addWidget(cancelBtn_);

    queueBtn_ = new QPushButton(QStringLiteral("Download Later"), this);
    connect(queueBtn_, &QPushButton::clicked, this, &MediaSelectionDialog::OnQueueClicked);
    btnLayout->addWidget(queueBtn_);

    downloadNowBtn_ = new QPushButton(QStringLiteral("Start Download"), this);
    downloadNowBtn_->setObjectName("primaryButton");
    downloadNowBtn_->setDefault(true);
    connect(downloadNowBtn_, &QPushButton::clicked, this, &MediaSelectionDialog::OnDownloadNowClicked);
    btnLayout->addWidget(downloadNowBtn_);

    mainLayout->addLayout(btnLayout);
}

void MediaSelectionDialog::OnBrowseDestination() {
    QString filter = QStringLiteral("All Files (*.*)");
    QString selected = QFileDialog::getSaveFileName(this, QStringLiteral("Select Destination Path"), destPathEdit_->text(), filter);
    if (!selected.isEmpty()) {
        destPathEdit_->setText(QDir::toNativeSeparators(selected));
    }
}

void MediaSelectionDialog::OnDownloadNowClicked() {
    startImmediately_ = true;
    accept();
}

void MediaSelectionDialog::OnQueueClicked() {
    startImmediately_ = false;
    accept();
}

MediaStreamCandidate MediaSelectionDialog::GetSelectedStream() const {
    int row = streamsTable_->currentRow();
    if (row >= 0 && row < static_cast<int>(streams_.size())) {
        return streams_[row];
    }
    if (!streams_.empty()) {
        return streams_[0];
    }
    return MediaStreamCandidate{};
}

QString MediaSelectionDialog::GetDestinationPath() const {
    return QDir::fromNativeSeparators(destPathEdit_->text().trimmed());
}

} // namespace dope::ui
