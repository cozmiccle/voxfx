#include "ui/waveform_view.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
constexpr int kBuckets = 1600;
constexpr double kMinLen = 0.01; // seconds
constexpr int kGrab = 9;         // px around a handle that grabs it
} // namespace

WaveformView::WaveformView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(90);
}

void WaveformView::setSource(std::shared_ptr<const AudioData> src) {
    peaks_.clear();
    duration_ = 0;
    if (src && src->frames() > 0) {
        duration_ = src->seconds();
        const size_t n = src->frames();
        const size_t buckets = std::min<size_t>(kBuckets, n);
        peaks_.assign(buckets, 0.f);
        for (size_t b = 0; b < buckets; ++b) {
            size_t a = b * n / buckets, e = std::max(a + 1, (b + 1) * n / buckets);
            float pk = 0;
            for (size_t i = a; i < e; ++i)
                pk = std::max(pk, std::fabs(0.5f * (src->left[i] + src->right[i])));
            peaks_[b] = pk;
        }
        // Normalise the display so quiet files are still readable.
        float mx = *std::max_element(peaks_.begin(), peaks_.end());
        if (mx > 1e-4f) for (float& p : peaks_) p /= mx;
    }
    if (end_ <= start_ || end_ > duration_) end_ = duration_;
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

QRectF WaveformView::plotRect() const { return QRectF(rect()).adjusted(6, 6, -6, -18); }

double WaveformView::timeToX(double t) const {
    QRectF r = plotRect();
    return duration_ > 0 ? r.left() + r.width() * t / duration_ : r.left();
}

double WaveformView::xToTime(double x) const {
    QRectF r = plotRect();
    return duration_ > 0 ? std::clamp((x - r.left()) / r.width(), 0.0, 1.0) * duration_ : 0.0;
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

void WaveformView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette& pal = palette();
    const QColor accent = pal.color(QPalette::Highlight);
    QRectF r = plotRect();

    p.setPen(Qt::NoPen);
    p.setBrush(pal.color(QPalette::Base));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    if (peaks_.empty()) {
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, duration_ > 0 ? "" : "Loading…");
        return;
    }

    // Waveform: accent inside the kept region, dim outside.
    const double mid = r.center().y(), half = r.height() / 2;
    const int W = std::max(1, int(r.width()));
    QColor dim = pal.color(QPalette::PlaceholderText);
    dim.setAlpha(110);
    for (int x = 0; x < W; ++x) {
        size_t b = size_t(double(x) / W * peaks_.size());
        float pk = std::max(peaks_[std::min(b, peaks_.size() - 1)], 0.01f);
        double t = double(x) / W * duration_;
        p.setPen(t >= start_ && t <= end_ ? accent : dim);
        p.drawLine(QPointF(r.left() + x + 0.5, mid - pk * half), QPointF(r.left() + x + 0.5, mid + pk * half));
    }

    // Shade what's trimmed away.
    QColor shade = pal.color(QPalette::Window);
    shade.setAlpha(150);
    p.setPen(Qt::NoPen);
    p.setBrush(shade);
    p.drawRect(QRectF(r.left(), r.top(), timeToX(start_) - r.left(), r.height()));
    p.drawRect(QRectF(timeToX(end_), r.top(), r.right() - timeToX(end_), r.height()));

    // Handles: line + grab tab.
    for (double t : {start_, end_}) {
        double x = timeToX(t);
        p.setPen(QPen(pal.color(QPalette::Text), 2));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        p.setPen(Qt::NoPen);
        p.setBrush(pal.color(QPalette::Text));
        p.drawRoundedRect(QRectF(x - 5, r.top() - 3, 10, 14), 3, 3);
    }

    // Playhead.
    if (playhead_ >= 0 && playhead_ <= duration_) {
        double x = timeToX(playhead_);
        p.setPen(QPen(QColor(255, 255, 255, 220), 1.5));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    }

    // Time ruler: 0, start, end, full length.
    QFont f = font();
    f.setPointSizeF(std::max(7.0, f.pointSizeF() - 1.5));
    p.setFont(f);
    p.setPen(pal.color(QPalette::PlaceholderText));
    auto label = [](double s) { return QString::number(s, 'f', s < 10 ? 2 : 1) + " s"; };
    QRectF ruler(r.left(), r.bottom() + 2, r.width(), 14);
    p.drawText(ruler, Qt::AlignLeft | Qt::AlignVCenter, "0 s");
    p.drawText(ruler, Qt::AlignRight | Qt::AlignVCenter, label(duration_));
}

} // namespace vfx
