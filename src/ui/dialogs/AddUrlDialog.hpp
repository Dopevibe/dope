#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>

namespace dope::ui {

class AddUrlDialog : public QDialog {
    Q_OBJECT

public:
    explicit AddUrlDialog(QWidget* parent = nullptr);

    void SetInitialValues(const QString& url, const QString& suggestedFileName, const QString& category = QString(), uint64_t fileSize = 0);

    QString GetUrl() const;
    QString GetDestinationPath() const;
    QString GetFileName() const;
    QString GetCategory() const;
    bool ShouldStartImmediately() const;

private slots:
    void OnBrowseDestination();
    void OnUrlChanged(const QString& text);

private:
    QLineEdit* urlEdit_{nullptr};
    QLineEdit* fileNameEdit_{nullptr};
    QLineEdit* destEdit_{nullptr};
    QComboBox* categoryCombo_{nullptr};
    QLabel* fileSizeLabel_{nullptr};
    QPushButton* startButton_{nullptr};
    QPushButton* downloadLaterBtn_{nullptr};
    bool startImmediately_{true};
};

} // namespace dope::ui
