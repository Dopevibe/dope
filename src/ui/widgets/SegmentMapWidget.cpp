#include "SegmentMapWidget.hpp"
#include <QPainter>
#include <QLinearGradient>
#include <algorithm>

namespace dope::ui {

SegmentMapWidget::SegmentMapWidget(QWidget* parent)
    : QWidget(parent) {
    setMinimumHeight(26);
    setMaximumHeight(30);
}

void SegmentMapWidget::SetDarkMode(bool dark) {
    dark_ = dark;
    update();
}

void SegmentMapWidget::SetSegments(uint64_t totalBytes, const std::vector<Segment>& segments) {
    totalBytes_ = totalBytes;
    segments_ = segments;
    update();
}

void SegmentMapWidget::StepAnimation() {
    animPhase_ = (animPhase_ + 2) % 24;
    update();
}

void SegmentMapWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QRectF r = rect().adjusted(1, 2, -1, -2);
    QColor trackBg = dark_ ? QColor(22, 26, 33) : QColor(234, 228, 215);
    QColor border = dark_ ? QColor(42, 49, 60) : QColor(200, 191, 168);

    p.setPen(QPen(border, 1));
    p.setBrush(trackBg);
    p.drawRoundedRect(r, 4, 4);

    if (totalBytes_ == 0 || segments_.empty()) return;

    QRectF inner = r.adjusted(2, 2, -2, -2);
    if (inner.width() <= 2) return;

    for (const auto& s : segments_) {
        double x0 = inner.left() + (static_cast<double>(s.startByte) / static_cast<double>(totalBytes_)) * inner.width();
        double segLen = static_cast<double>(s.Length());
        double wTotal = (segLen / static_cast<double>(totalBytes_)) * inner.width();
        double wDone = (static_cast<double>(s.Downloaded()) / static_cast<double>(totalBytes_)) * inner.width();

        QColor segColor = s.isCompleted ? QColor(16, 185, 129)
                        : s.isActive   ? QColor(52, 211, 153)
                                       : QColor(217, 119, 6);

        if (wDone > 0.5) {
            QRectF fillR(x0, inner.top(), std::min(wDone, wTotal), inner.height());
            p.setPen(Qt::NoPen);
            p.setBrush(segColor);
            p.drawRect(fillR);

            if (s.isActive && fillR.width() > 6) {
                QLinearGradient shimmer(fillR.left() + animPhase_ - 12, 0, fillR.left() + animPhase_ + 12, 0);
                shimmer.setColorAt(0.0, QColor(255, 255, 255, 0));
                shimmer.setColorAt(0.5, QColor(255, 255, 255, 70));
                shimmer.setColorAt(1.0, QColor(255, 255, 255, 0));
                p.setBrush(shimmer);
                p.drawRect(fillR);
            }
        }

        // Crisp segment boundary notch
        p.setPen(QPen(trackBg, 1));
        p.drawLine(QPointF(x0, inner.top()), QPointF(x0, inner.bottom()));
    }
}

} // namespace dope::ui
