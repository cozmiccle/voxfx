#include "ui/waveform_view.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
constexpr double kMinLen = 0.01;   // shortest trim, seconds
constexpr double kMinView = 0.05;  // deepest zoom, seconds
constexpr int kGrab = 9;           // px around a handle that grabs it
constexpr float kFloorDb = -48.f;  // bottom of the display scale

// Linear level (relative to the file's loudest peak) -> 0..1 display height.
float heightOf(float lin, float ref) {
    if (lin <= 0 || ref <= 0) return 0;
    float db = 20.f * std::log10(lin / ref);
    return std::clamp((db - kFloorDb) / -kFloorDb, 0.f, 1.f);
}

QString timeLabel(double s) {
    if (s < 10) return QString::number(s, 'f', 2) + " s";
    if (s < 60) return QString::number(s, 'f', 1) + " s";
    return QString("%1:%2").arg(int(s) / 60).arg(s - 60 * int(s / 60), 4, 'f', 1, QChar('0'));
}
} // namespace

WaveformView::WaveformView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(110);
}

void WaveformView::setSource(std::shared_ptr<const AudioData> src) {
    data_.reset(src ? new WaveformData(src) : nullptr);
    duration_ = data_ ? data_->seconds() : 0;
    if (end_ <= start_ || end_ > duration_) end_ = duration_;
    view0_ = 0;
    view1_ = duration_;
    update();
}

void WaveformView::setRange(double start, double end) {
    start_ = std::clamp(start, 0.0, duration_);
    end_ = end > start ? std::min(end, duration_) : duration_;
    if (end_ - start_ < kMinLen) end_ = std::min(duration_, start_ + kMinLen);
    update();
}

void WaveformView::setPlayhead(double seconds) {
    if (std::fabs(seconds - playhead_) < 1e-4) return;
    playhead_ = seconds;
    update();
}

void WaveformView::zoomToFit() { setView(0, duration_); }

void WaveformView::setView(double t0, double t1) {
    if (duration_ <= 0) return;
    double len = std::clamp(t1 - t0, std::min(kMinView, duration_), duration_);
    t0 = std::clamp(t0, 0.0, duration_ - len);
    view0_ = t0;
    view1_ = t0 + len;
    update();
}

QRectF WaveformView::plotRect() const { return QRectF(rect()).adjusted(6, 8, -6, -20); }

double WaveformView::timeToX(double t) const {
    QRectF r = plotRect();
    double len = view1_ - view0_;
    return len > 0 ? r.left() + r.width() * (t - view0_) / len : r.left();
}

double WaveformView::xToTime(double x) const {
    QRectF r = plotRect();
    double f = std::clamp((x - r.left()) / r.width(), 0.0, 1.0);
    return view0_ + f * (view1_ - view0_);
}

void WaveformView::mousePressEvent(QMouseEvent* e) {
    if (duration_ <= 0 || e->button() != Qt::LeftButton) return;
    const double x = e->position().x();
    const double ds = std::fabs(x - timeToX(start_)), de = std::fabs(x - timeToX(end_));
    if (ds <= kGrab || de <= kGrab) drag_ = ds <= de ? Drag::Start : Drag::End;
    else drag_ = x < timeToX(start_) ? Drag::Start : x > timeToX(end_) ? Drag::End
               : (ds < de ? Drag::Start : Drag::End); // click inside: move the nearer handle
    mouseMoveEvent(e);
}

void WaveformView::mouseMoveEvent(QMouseEvent* e) {
    const double x = e->position().x();
    if (drag_ == Drag::None) {
        bool near = std::fabs(x - timeToX(start_)) <= kGrab || std::fabs(x - timeToX(end_)) <= kGrab;
        setCursor(near ? Qt::SizeHorCursor : Qt::ArrowCursor);
        return;
    }
    const double t = xToTime(x);
    if (drag_ == Drag::Start) start_ = std::clamp(t, 0.0, end_ - kMinLen);
    else end_ = std::clamp(t, start_ + kMinLen, duration_);
    update();
    emit rangeChanged(start_, end_);
}

void WaveformView::mouseReleaseEvent(QMouseEvent*) {
    if (drag_ != Drag::None) { drag_ = Drag::None; emit editFinished(); }
}

void WaveformView::mouseDoubleClickEvent(QMouseEvent*) { zoomToFit(); }

void WaveformView::wheelEvent(QWheelEvent* e) {
    if (duration_ <= 0) return;
    const QPoint d = e->angleDelta();
    const double len = view1_ - view0_;
    const bool pan = (e->modifiers() & Qt::ShiftModifier) || std::abs(d.x()) > std::abs(d.y());
    if (pan) {
        int steps = (std::abs(d.x()) > std::abs(d.y()) ? d.x() : d.y());
        setView(view0_ - len * steps / 1200.0, view1_ - len * steps / 1200.0);
    } else {
        // Zoom around the time under the pointer.
        double anchor = xToTime(e->position().x());
        double f = std::pow(0.8, d.y() / 120.0); // wheel up = zoom in
        double nlen = std::clamp(len * f, std::min(kMinView, duration_), duration_);
        double rel = len > 0 ? (anchor - view0_) / len : 0;
        setView(anchor - rel * nlen, anchor - rel * nlen + nlen);
    }
    e->accept();
}

void WaveformView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette& pal = palette();
    const QColor accent = pal.color(QPalette::Highlight);
    QRectF r = plotRect();

    p.setPen(Qt::NoPen);
    p.setBrush(pal.color(QPalette::Base));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    if (!data_ || duration_ <= 0) {
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, "Loading waveform…");
        return;
    }

    // Faint −12 / −24 dB guide lines so the scale is readable.
    const double mid = r.center().y(), half = r.height() / 2;
    QColor guide = pal.color(QPalette::PlaceholderText);
    guide.setAlpha(40);
    p.setPen(QPen(guide, 1, Qt::DotLine));
    for (float db : {-12.f, -24.f}) {
        double h = double((db - kFloorDb) / -kFloorDb) * half;
        p.drawLine(QPointF(r.left(), mid - h), QPointF(r.right(), mid - h));
        p.drawLine(QPointF(r.left(), mid + h), QPointF(r.right(), mid + h));
    }
    p.setPen(QPen(guide, 1));
    p.drawLine(QPointF(r.left(), mid), QPointF(r.right(), mid));

    // Waveform: peak outline + RMS core, accent inside the kept part, grey outside.
    const int W = std::max(1, int(r.width()));
    WaveLevels lv;
    data_->levels(view0_, view1_, W, lv);
    const float ref = std::max(data_->maxPeak(), 1e-6f);
    QColor inPeak = accent, inRms = accent.lighter(125);
    inPeak.setAlpha(110);
    QColor outPeak = pal.color(QPalette::PlaceholderText), outRms = outPeak;
    outPeak.setAlpha(60);
    outRms.setAlpha(130);
    for (int x = 0; x < W; ++x) {
        const double t = view0_ + (x + 0.5) / W * (view1_ - view0_);
        const bool kept = t >= start_ && t <= end_;
        const double xp = r.left() + x + 0.5;
        double hp = std::max(0.5, double(heightOf(lv.peak[size_t(x)], ref)) * half);
        double hr = double(heightOf(lv.rms[size_t(x)], ref)) * half;
        p.setPen(kept ? inPeak : outPeak);
        p.drawLine(QPointF(xp, mid - hp), QPointF(xp, mid + hp));
        if (hr > 0.5) {
            p.setPen(kept ? inRms : outRms);
            p.drawLine(QPointF(xp, mid - hr), QPointF(xp, mid + hr));
        }
    }

    // Shade what's trimmed away.
    QColor shade = pal.color(QPalette::Window);
    shade.setAlpha(120);
    p.setPen(Qt::NoPen);
    p.setBrush(shade);
    const double xs = std::clamp(timeToX(start_), r.left(), r.right());
    const double xe = std::clamp(timeToX(end_), r.left(), r.right());
    p.drawRect(QRectF(r.left(), r.top(), xs - r.left(), r.height()));
    p.drawRect(QRectF(xe, r.top(), r.right() - xe, r.height()));

    // Handles (only when on screen): line + grab tab.
    for (double t : {start_, end_}) {
        if (t < view0_ || t > view1_) continue;
        double x = timeToX(t);
        p.setPen(QPen(pal.color(QPalette::Text), 2));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        p.setPen(Qt::NoPen);
        p.setBrush(pal.color(QPalette::Text));
        p.drawRoundedRect(QRectF(x - 5, r.top() - 5, 10, 14), 3, 3);
    }

    // Playhead.
    if (playhead_ >= view0_ && playhead_ <= view1_) {
        double x = timeToX(playhead_);
        p.setPen(QPen(pal.color(QPalette::Text), 1.5));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    }

    // Ruler: visible window, plus a zoom indicator when zoomed in.
    QFont f = font();
    f.setPointSizeF(std::max(7.0, f.pointSizeF() - 1.5));
    p.setFont(f);
    p.setPen(pal.color(QPalette::PlaceholderText));
    QRectF ruler(r.left(), r.bottom() + 4, r.width(), 14);
    p.drawText(ruler, Qt::AlignLeft | Qt::AlignVCenter, timeLabel(view0_));
    p.drawText(ruler, Qt::AlignRight | Qt::AlignVCenter, timeLabel(view1_));
    if (view1_ - view0_ < duration_ - 1e-6) {
        QRectF track(r.center().x() - 60, ruler.center().y() - 2, 120, 4);
        p.setPen(Qt::NoPen);
        p.setBrush(guide);
        p.drawRoundedRect(track, 2, 2);
        p.setBrush(pal.color(QPalette::PlaceholderText));
        p.drawRoundedRect(QRectF(track.left() + track.width() * view0_ / duration_, track.top(),
                                 std::max(3.0, track.width() * (view1_ - view0_) / duration_), 4), 2, 2);
    } else {
        p.drawText(ruler, Qt::AlignHCenter | Qt::AlignVCenter, "scroll to zoom · double-click to fit");
    }
}

} // namespace vfx
