#pragma once

#include <QDialog>
#include <QPixmap>

namespace dope::ui {

class AboutDialog : public QDialog {
    Q_OBJECT

public:
    explicit AboutDialog(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    bool dark_{true};
    QPixmap backdrop_;
};

} // namespace dope::ui
