#pragma once
// Waveform of a sound with draggable start/end trim handles and a playhead.
// Purely a view of the decoded original: trimming only changes two numbers.
#include "sfx/clip.h"

#include <QWidget>
#include <memory>

namespace vfx {

class WaveformView : public QWidget {
    Q_OBJECT
public:
    explicit WaveformView(QWidget* parent = nullptr);
    void setSource(std::shared_ptr<const AudioData> src);
    void setRange(double start, double end); // seconds; end <= start means "to the end"
    double start() const { return start_; }
    double end() const { return end_; }      // always a real position (never 0 = end)
    double duration() const { return duration_; }
    void setPlayhead(double seconds);        // < 0 hides it
    QSize sizeHint() const override { return {520, 120}; }
    QSize minimumSizeHint() const override { return {240, 80}; }

signals:
    void rangeChanged(double start, double end);
    void editFinished(); // handle released

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;

private:
    double xToTime(double x) const;
    double timeToX(double t) const;
    QRectF plotRect() const;
    std::vector<float> peaks_;  // max |sample| per bucket (mono)
    double duration_ = 0, start_ = 0, end_ = 0, playhead_ = -1;
    enum class Drag { None, Start, End } drag_ = Drag::None;
};

} // namespace vfx
