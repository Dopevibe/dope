#pragma once

#include <QStyledItemDelegate>
#include <QPainter>

namespace dope::ui {

class SegmentDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    explicit SegmentDelegate(QObject* parent = nullptr);

    void SetDarkMode(bool dark) { dark_ = dark; }
    void StepAnimation() { animPhase_ = (animPhase_ + 3) % 32; }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    bool dark_{true};
    int animPhase_{0};
};

} // namespace dope::ui
