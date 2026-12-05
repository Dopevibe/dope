#pragma once

#include "direct/Segment.hpp"
#include <QWidget>
#include <vector>
#include <cstdint>

namespace dope::ui {

class SegmentMapWidget : public QWidget {
    Q_OBJECT
public:
    explicit SegmentMapWidget(QWidget* parent = nullptr);

    void SetSegments(uint64_t totalBytes, const std::vector<Segment>& segments);
    void SetDarkMode(bool dark);
    void StepAnimation();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    uint64_t totalBytes_{0};
    std::vector<Segment> segments_;
    bool dark_{true};
    int animPhase_{0};
};

} // namespace dope::ui
