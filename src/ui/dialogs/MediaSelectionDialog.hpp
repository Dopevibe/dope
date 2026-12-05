#pragma once

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QTableWidget>
#include <QPushButton>
#include "ipc/NamedPipeBridge.hpp"

namespace dope::ui {

class MediaSelectionDialog : public QDialog {
    Q_OBJECT

public:
    explicit MediaSelectionDialog(const std::string& title,
                                 const std::string& sourceUrl,
                                 const std::vector<MediaStreamCandidate>& streams,
                                 QWidget* parent = nullptr);
    ~MediaSelectionDialog() override = default;

    MediaStreamCandidate GetSelectedStream() const;
    QString GetDestinationPath() const;
    bool ShouldStartImmediately() const { return startImmediately_; }

private slots:
    void OnBrowseDestination();
    void OnDownloadNowClicked();
    void OnQueueClicked();

private:
    void SetupUi(const std::string& title, const std::string& sourceUrl, const std::vector<MediaStreamCandidate>& streams);

    QLabel* titleLabel_{nullptr};
    QLabel* sourceLabel_{nullptr};
    QTableWidget* streamsTable_{nullptr};
    QLineEdit* destPathEdit_{nullptr};
    QPushButton* downloadNowBtn_{nullptr};
    QPushButton* queueBtn_{nullptr};
    QPushButton* cancelBtn_{nullptr};

    std::vector<MediaStreamCandidate> streams_;
    bool startImmediately_{true};
};

} // namespace dope::ui
