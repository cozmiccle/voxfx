#pragma once
// Waveform of a sound with draggable start/end trim handles and a playhead.
// Purely a view of the decoded original: trimming only changes two numbers.
//
// Heights use a dB scale (−48 dB .. loudest point) so quiet starts and fade-out
// tails, where trims usually go, stay visible. Light outline = peaks, solid core
// = RMS (how loud it sounds). Mouse wheel zooms around the pointer, Shift+wheel or
// horizontal scrolling pans, double-click shows the whole sound.
#include "sfx/clip.h"
#include "sfx/waveform.h"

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
    void zoomToFit();
    void setView(double t0, double t1);      // visible time window
    QSize sizeHint() const override { return {560, 150}; }
    QSize minimumSizeHint() const override { return {240, 90}; }

signals:
    void rangeChanged(double start, double end);
    void editFinished(); // handle released

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;

private:
    double xToTime(double x) const;
    double timeToX(double t) const;
    QRectF plotRect() const;
    std::unique_ptr<WaveformData> data_;
    double duration_ = 0, start_ = 0, end_ = 0, playhead_ = -1;
    double view0_ = 0, view1_ = 0; // visible window
    enum class Drag { None, Start, End } drag_ = Drag::None;
};

} // namespace vfx
