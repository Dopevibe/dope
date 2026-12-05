#pragma once

#include <QWidget>
#include <deque>
#include <cstdint>

namespace dope::ui {

class SpeedGraphWidget : public QWidget {
    Q_OBJECT
public:
    explicit SpeedGraphWidget(QWidget* parent = nullptr);

    void PushSample(uint64_t downBytesPerSec, uint64_t upBytesPerSec = 0);
    void SetStatusLabel(const QString& overrideText);
    void Clear();
    void SetDarkMode(bool dark);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::deque<uint64_t> downSamples_;
    std::deque<uint64_t> upSamples_;
    QString statusOverride_;
    static constexpr size_t kMaxSamples = 60;
    bool dark_{true};
};

} // namespace dope::ui
