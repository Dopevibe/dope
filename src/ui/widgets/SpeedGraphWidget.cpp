#include "SpeedGraphWidget.hpp"
#include "ui/TransferTableModel.hpp"
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <algorithm>

namespace dope::ui {

SpeedGraphWidget::SpeedGraphWidget(QWidget* parent)
    : QWidget(parent) {
    setMinimumHeight(88);
    downSamples_.assign(kMaxSamples, 0);
    upSamples_.assign(kMaxSamples, 0);
}

void SpeedGraphWidget::SetDarkMode(bool dark) {
    dark_ = dark;
    update();
}

void SpeedGraphWidget::SetStatusLabel(const QString& overrideText) {
    if (statusOverride_ != overrideText) {
        statusOverride_ = overrideText;
        update();
    }
}

void SpeedGraphWidget::Clear() {
    downSamples_.assign(kMaxSamples, 0);
    upSamples_.assign(kMaxSamples, 0);
    statusOverride_.clear();
    update();
}

void SpeedGraphWidget::PushSample(uint64_t downBytesPerSec, uint64_t upBytesPerSec) {
    downSamples_.push_back(downBytesPerSec);
    upSamples_.push_back(upBytesPerSec);
    while (downSamples_.size() > kMaxSamples) downSamples_.pop_front();
    while (upSamples_.size() > kMaxSamples) upSamples_.pop_front();
    update();
}

void SpeedGraphWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QRectF r = rect().adjusted(1, 1, -1, -1);
    QColor bg = dark_ ? QColor(14, 17, 21) : QColor(249, 246, 238);
    QColor border = dark_ ? QColor(36, 42, 52) : QColor(212, 204, 184);
    QColor gridCol = dark_ ? QColor(30, 36, 44) : QColor(226, 219, 202);
    QColor labelCol = dark_ ? QColor(142, 150, 164) : QColor(92, 86, 77);

    p.setPen(QPen(border, 1));
    p.setBrush(bg);
    p.drawRoundedRect(r, 6, 6);

    QRectF plot = r.adjusted(8, 22, -8, -8);
    if (plot.width() <= 10 || plot.height() <= 10) return;

    // Horizontal dashed gridlines
    QPen gridPen(gridCol, 1, Qt::DashLine);
    p.setPen(gridPen);
    for (int i = 0; i <= 2; ++i) {
        double y = plot.top() + (plot.height() * i / 2.0);
        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
    }

    uint64_t maxVal = 64 * 1024; // 64 KB/s floor
    for (uint64_t v : downSamples_) maxVal = std::max(maxVal, v);
    for (uint64_t v : upSamples_) maxVal = std::max(maxVal, v);

    auto drawSeries = [&](const std::deque<uint64_t>& samples, const QColor& stroke, bool fill) {
        if (samples.size() < 2) return;
        QPainterPath linePath;
        QPainterPath areaPath;
        for (size_t i = 0; i < samples.size(); ++i) {
            double x = plot.left() + (static_cast<double>(i) / static_cast<double>(samples.size() - 1)) * plot.width();
            double norm = static_cast<double>(samples[i]) / static_cast<double>(maxVal);
            double y = plot.bottom() - std::clamp(norm, 0.0, 1.0) * plot.height();
            if (i == 0) {
                linePath.moveTo(x, y);
                areaPath.moveTo(x, plot.bottom());
                areaPath.lineTo(x, y);
            } else {
                linePath.lineTo(x, y);
                areaPath.lineTo(x, y);
            }
        }
        areaPath.lineTo(plot.right(), plot.bottom());
        areaPath.closeSubpath();

        if (fill) {
            QLinearGradient grad(plot.topLeft(), plot.bottomLeft());
            QColor topC = stroke;
            topC.setAlpha(75);
            QColor botC = stroke;
            botC.setAlpha(5);
            grad.setColorAt(0.0, topC);
            grad.setColorAt(1.0, botC);
            p.setPen(Qt::NoPen);
            p.setBrush(grad);
            p.drawPath(areaPath);
        }
        p.setPen(QPen(stroke, 1.8));
        p.setBrush(Qt::NoBrush);
        p.drawPath(linePath);
    };

    drawSeries(upSamples_, QColor(59, 130, 246), false);
    drawSeries(downSamples_, QColor(16, 185, 129), true);

    // Header labels
    uint64_t curDown = downSamples_.empty() ? 0 : downSamples_.back();
    QFont f = font();
    f.setPointSize(9);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);

    p.setPen(labelCol);
    p.drawText(r.adjusted(10, 4, -10, -4), Qt::AlignLeft | Qt::AlignTop,
               QString("Peak %1/s").arg(TransferTableModel::FormatBytes(maxVal)));

    p.setPen(statusOverride_.isEmpty() ? QColor(52, 211, 153) : QColor(148, 163, 184));
    QString rightLabel = statusOverride_.isEmpty()
        ? QString("Live ↓ %1/s").arg(TransferTableModel::FormatBytes(curDown))
        : statusOverride_;
    p.drawText(r.adjusted(10, 4, -10, -4), Qt::AlignRight | Qt::AlignTop, rightLabel);
}

} // namespace dope::ui
