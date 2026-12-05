#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QLabel>
#include <QCheckBox>
#include <QPushButton>
#include <QPixmap>
#include <cstdint>

namespace dope::ui {

class DownloadCompleteDialog : public QDialog {
    Q_OBJECT

public:
    explicit DownloadCompleteDialog(const QString& sourceUrl,
                                    const QString& filePath,
                                    uint64_t totalBytes,
                                    QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void OnOpenClicked();
    void OnOpenWithClicked();
    void OnOpenFolderClicked();
    void OnCloseClicked();

private:
    void PersistShowPreference();

    QString sourceUrl_;
    QString filePath_;
    bool dark_{true};
    QPixmap backdrop_;
    QCheckBox* dontShowCheck_{nullptr};
};

} // namespace dope::ui
