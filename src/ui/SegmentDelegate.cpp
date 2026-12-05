#include "SegmentDelegate.hpp"
#include "TransferTableModel.hpp"
#include <QApplication>
#include <QLinearGradient>
#include <QPainterPath>

namespace dope::ui {

SegmentDelegate::SegmentDelegate(QObject* parent)
    : QStyledItemDelegate(parent) {}

void SegmentDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    if (option.state & QStyle::State_Selected) {
        painter->fillRect(option.rect, dark_ ? QColor(26, 42, 38) : QColor(221, 243, 235));
    }

    if (index.column() == TransferTableModel::ColStatus) {
        QString statusText = index.data(Qt::DisplayRole).toString();
        QString low = statusText.toLower();
        QColor pillBg = dark_ ? QColor(30, 36, 45) : QColor(232, 226, 212);
        QColor pillBorder = dark_ ? QColor(48, 57, 70) : QColor(208, 200, 184);
        QColor pillFg = dark_ ? QColor(180, 188, 200) : QColor(72, 68, 60);
        enum class BadgeGlyph { None, Check, DownloadChevrons, UploadChevrons, Spinner, PausedBars };
        BadgeGlyph glyph = BadgeGlyph::None;

        if (low.contains("downloading")) {
            pillBg = dark_ ? QColor(14, 58, 46) : QColor(212, 243, 231);
            pillBorder = dark_ ? QColor(20, 118, 90) : QColor(110, 231, 183);
            pillFg = dark_ ? QColor(52, 211, 153) : QColor(9, 102, 76);
            glyph = BadgeGlyph::DownloadChevrons;
        } else if (low.contains("completed")) {
            pillBg = dark_ ? QColor(14, 52, 39) : QColor(209, 250, 229);
            pillBorder = dark_ ? QColor(16, 132, 92) : QColor(110, 231, 183);
            pillFg = dark_ ? QColor(74, 222, 128) : QColor(6, 95, 70);
            glyph = BadgeGlyph::Check;
        } else if (low.contains("seeding")) {
            pillBg = dark_ ? QColor(16, 46, 72) : QColor(219, 238, 254);
            pillBorder = dark_ ? QColor(38, 112, 172) : QColor(125, 196, 252);
            pillFg = dark_ ? QColor(56, 189, 248) : QColor(3, 105, 161);
            glyph = BadgeGlyph::UploadChevrons;
        } else if (low.contains("rebuilding") || low.contains("checking") || low.contains("connecting") || low.contains("fetching")) {
            pillBg = dark_ ? QColor(24, 42, 72) : QColor(224, 231, 255);
            pillBorder = dark_ ? QColor(58, 96, 162) : QColor(165, 180, 252);
            pillFg = dark_ ? QColor(129, 140, 248) : QColor(55, 48, 163);
            glyph = BadgeGlyph::Spinner;
        } else if (low.contains("paused") || low.contains("queued")) {
            pillBg = dark_ ? QColor(55, 40, 16) : QColor(254, 243, 199);
            pillBorder = dark_ ? QColor(112, 80, 28) : QColor(252, 211, 77);
            pillFg = dark_ ? QColor(251, 191, 36) : QColor(146, 64, 14);
            glyph = low.contains("paused") ? BadgeGlyph::PausedBars : BadgeGlyph::None;
        } else if (low.contains("error") || low.contains("fail")) {
            pillBg = dark_ ? QColor(66, 20, 32) : QColor(254, 226, 226);
            pillBorder = dark_ ? QColor(136, 36, 58) : QColor(252, 165, 165);
            pillFg = dark_ ? QColor(253, 164, 175) : QColor(159, 18, 57);
        }

        QRect pillRect = option.rect.adjusted(6, 5, -6, -5);
        if (pillRect.width() > 26 && pillRect.height() > 14) {
            painter->setPen(QPen(pillBorder, 1.0));
            painter->setBrush(pillBg);
            painter->drawRoundedRect(pillRect, 6, 6);

            QFont f = option.font;
            f.setPointSize(9);
            f.setWeight(QFont::DemiBold);
            painter->setFont(f);

            int iconPad = (glyph != BadgeGlyph::None) ? 16 : 0;
            QString elided = painter->fontMetrics().elidedText(statusText, Qt::ElideRight, pillRect.width() - 14 - iconPad);
            int textW = painter->fontMetrics().horizontalAdvance(elided);
            int totalContentW = textW + iconPad;
            int startX = pillRect.left() + std::max(6, (pillRect.width() - totalContentW) / 2);
            double cy = pillRect.center().y() + 0.5;

            if (glyph == BadgeGlyph::Check) {
                QPainterPath chk;
                chk.moveTo(startX + 1.0, cy + 0.5);
                chk.lineTo(startX + 4.2, cy + 3.5);
                chk.lineTo(startX + 10.0, cy - 3.2);
                painter->setPen(QPen(pillFg, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter->setBrush(Qt::NoBrush);
                painter->drawPath(chk);
            } else if (glyph == BadgeGlyph::UploadChevrons) {
                // Sleek animated rising twin chevrons (cool upload flow, zero blinking dot)
                int step = animPhase_ % 12;
                double shift = (step / 12.0) * 3.0;
                for (int i = 0; i < 2; ++i) {
                    double baseY = cy + 2.6 - (i * 4.0) - shift;
                    if (baseY < cy - 5.2) baseY += 8.0;
                    double dist = std::abs(baseY - cy);
                    int alpha = std::clamp(static_cast<int>(255.0 - dist * 28.0), 105, 255);
                    QColor c = pillFg;
                    c.setAlpha(alpha);
                    QPainterPath ch;
                    ch.moveTo(startX + 1.2, baseY + 1.8);
                    ch.lineTo(startX + 5.2, baseY - 1.8);
                    ch.lineTo(startX + 9.2, baseY + 1.8);
                    painter->setPen(QPen(c, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    painter->setBrush(Qt::NoBrush);
                    painter->drawPath(ch);
                }
            } else if (glyph == BadgeGlyph::DownloadChevrons) {
                // Animated cascading twin download chevrons
                int step = animPhase_ % 12;
                double shift = (step / 12.0) * 3.0;
                for (int i = 0; i < 2; ++i) {
                    double baseY = cy - 2.6 + (i * 4.0) + shift;
                    if (baseY > cy + 5.2) baseY -= 8.0;
                    double dist = std::abs(baseY - cy);
                    int alpha = std::clamp(static_cast<int>(255.0 - dist * 28.0), 105, 255);
                    QColor c = pillFg;
                    c.setAlpha(alpha);
                    QPainterPath ch;
                    ch.moveTo(startX + 1.2, baseY - 1.8);
                    ch.lineTo(startX + 5.2, baseY + 1.8);
                    ch.lineTo(startX + 9.2, baseY - 1.8);
                    painter->setPen(QPen(c, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    painter->setBrush(Qt::NoBrush);
                    painter->drawPath(ch);
                }
            } else if (glyph == BadgeGlyph::Spinner) {
                // Smooth rotating 260-degree orbital arc spinner
                QRectF arcRect(startX + 0.8, cy - 4.5, 9.0, 9.0);
                QColor trackC = pillFg;
                trackC.setAlpha(55);
                painter->setPen(QPen(trackC, 1.6, Qt::SolidLine, Qt::RoundCap));
                painter->setBrush(Qt::NoBrush);
                painter->drawEllipse(arcRect);
                int startDeg = -(animPhase_ * 24) % 360;
                painter->setPen(QPen(pillFg, 1.7, Qt::SolidLine, Qt::RoundCap));
                painter->drawArc(arcRect, startDeg * 16, 250 * 16);
            } else if (glyph == BadgeGlyph::PausedBars) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(pillFg);
                painter->drawRoundedRect(QRectF(startX + 2.0, cy - 3.8, 2.3, 7.6), 1.0, 1.0);
                painter->drawRoundedRect(QRectF(startX + 6.2, cy - 3.8, 2.3, 7.6), 1.0, 1.0);
            }

            painter->setPen(pillFg);
            QRect txtR(startX + iconPad, pillRect.top(), pillRect.right() - (startX + iconPad) - 4, pillRect.height());
            painter->drawText(txtR, Qt::AlignVCenter | Qt::AlignLeft, elided);
        }
        painter->restore();
        return;
    }

    double percent = index.data(Qt::UserRole).toDouble();
    if (percent < 0.0) percent = 0.0;
    if (percent > 100.0) percent = 100.0;
    QString percentText = QString::number(percent, 'f', 1) + "%";
    bool isActive = index.data(Qt::UserRole + 1).toBool();

    QRect rect = option.rect.adjusted(6, 5, -6, -5);
    int textWidth = 46;
    QRect barRect = QRect(rect.left(), rect.top() + (rect.height() - 12) / 2, rect.width() - textWidth - 8, 12);
    QRect textRect = QRect(barRect.right() + 8, rect.top(), textWidth, rect.height());

    // Sleek recessed bar trough
    painter->setBrush(dark_ ? QColor(20, 25, 32) : QColor(232, 226, 212));
    painter->setPen(dark_ ? QColor(42, 50, 62) : QColor(200, 191, 168));
    painter->drawRoundedRect(barRect, 5, 5);

    // Rich emerald gradient fill + subtle top highlight sheen + smooth animated sweep
    if (percent > 0.0) {
        int fillWidth = static_cast<int>((barRect.width() - 2) * (percent / 100.0));
        if (fillWidth > 0) {
            QRect fillRect(barRect.left() + 1, barRect.top() + 1, fillWidth, barRect.height() - 2);
            QLinearGradient fillGrad(fillRect.topLeft(), fillRect.topRight());
            if (percent >= 100.0) {
                fillGrad.setColorAt(0.0, QColor(13, 148, 108));
                fillGrad.setColorAt(1.0, QColor(34, 211, 154));
            } else if (isActive) {
                fillGrad.setColorAt(0.0, QColor(11, 122, 92));
                fillGrad.setColorAt(1.0, QColor(16, 185, 129));
            } else {
                fillGrad.setColorAt(0.0, QColor(180, 96, 8));
                fillGrad.setColorAt(1.0, QColor(245, 158, 11));
            }

            painter->save();
            QPainterPath clipPath;
            clipPath.addRoundedRect(fillRect, 4, 4);
            painter->setClipPath(clipPath);

            painter->setBrush(fillGrad);
            painter->setPen(Qt::NoPen);
            painter->drawRect(fillRect);

            // Subtle upper glass highlight strip
            QRect glossRect(fillRect.left(), fillRect.top(), fillRect.width(), fillRect.height() / 2);
            painter->fillRect(glossRect, QColor(255, 255, 255, 34));

            // Smooth diagonal shimmer sweep during active transfer / rebuild
            if (isActive && fillWidth > 12) {
                int span = fillRect.width() + 48;
                int offset = (animPhase_ * 4) % std::max(1, span);
                int cx = fillRect.left() - 24 + offset;
                QLinearGradient shimmer(cx - 22, fillRect.top(), cx + 22, fillRect.bottom());
                shimmer.setColorAt(0.0, QColor(255, 255, 255, 0));
                shimmer.setColorAt(0.5, QColor(255, 255, 255, 92));
                shimmer.setColorAt(1.0, QColor(255, 255, 255, 0));
                painter->fillRect(fillRect, shimmer);
            }
            painter->restore();
        }
    }

    QFont pf = option.font;
    pf.setWeight(QFont::DemiBold);
    painter->setFont(pf);
    painter->setPen((percent >= 100.0)
        ? (dark_ ? QColor(52, 211, 153) : QColor(9, 102, 76))
        : (dark_ ? QColor(220, 224, 230) : QColor(30, 30, 30)));
    painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignRight, percentText);

    painter->restore();
}

QSize SegmentDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    Q_UNUSED(index);
    return QSize(option.rect.width(), 32);
}

} // namespace dope::ui
