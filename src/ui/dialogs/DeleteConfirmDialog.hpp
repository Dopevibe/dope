#pragma once

#include <QDialog>
#include <QCheckBox>
#include <QToolButton>
#include <QLabel>
#include <QStringList>

namespace dope::ui {

class DeleteConfirmDialog : public QDialog {
    Q_OBJECT
public:
    explicit DeleteConfirmDialog(const QStringList& fileNames,
                                 bool precheckDeleteDisk = false,
                                 const QString& customTitle = QString(),
                                 QWidget* parent = nullptr);

    bool ShouldDeleteFromDisk() const { return deleteFromDiskCheck_ && deleteFromDiskCheck_->isChecked(); }

private:
    QCheckBox* deleteFromDiskCheck_{nullptr};
    QToolButton* lockPrefBtn_{nullptr};
};

} // namespace dope::ui
