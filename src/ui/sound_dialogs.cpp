#include "ui/sound_dialogs.h"

#include "app.h"
#include "ui/theme.h"
#include "ui/waveform_view.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <cmath>

namespace vfx {

namespace {
const char* kImageFilter = "Images (*.png *.jpg *.jpeg *.webp *.gif *.bmp)";

QString fmtTime(double s) {
    int m = int(s) / 60;
    return QString("%1:%2").arg(m).arg(s - m * 60, 4, 'f', 1, QChar('0'));
}
} // namespace

// ============================================================================ ImagePicker

ImagePicker::ImagePicker(const QString& current, QWidget* parent) : QWidget(parent) {
    setAcceptDrops(true);
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    thumb_ = new QLabel;
    thumb_->setFixedSize(72, 72);
    thumb_->setAlignment(Qt::AlignCenter);
    thumb_->setObjectName("thumb");
    auto* choose = new QPushButton("Choose…");
    remove_ = new QPushButton("Remove");
    auto* col = new QVBoxLayout;
    col->addWidget(choose);
    col->addWidget(remove_);
    col->addStretch();
    lay->addWidget(thumb_);
    lay->addLayout(col);
    lay->addStretch();
    connect(choose, &QPushButton::clicked, this, [this] {
        QString f = QFileDialog::getOpenFileName(this, "Choose an image", QString(), kImageFilter);
        if (!f.isEmpty()) { set(f); changed_ = true; }
    });
    connect(remove_, &QPushButton::clicked, this, [this] { set(QString()); changed_ = true; });
    set(current);
    setToolTip("Optional picture for the pad. You can also drop an image here.");
}

void ImagePicker::set(const QString& p) {
    path_ = p;
    remove_->setEnabled(!p.isEmpty());
    if (p.isEmpty()) {
        thumb_->setPixmap({});
        thumb_->setText("No image");
        return;
    }
    QImageReader r(p);
    r.setAutoTransform(true);
    QSize s = r.size();
    if (s.isValid()) r.setScaledSize(s.scaled(144, 144, Qt::KeepAspectRatioByExpanding));
    QImage img = r.read();
    if (img.isNull()) { thumb_->setText("Can't read"); return; }
    int side = std::min(img.width(), img.height());
    img = img.copy((img.width() - side) / 2, (img.height() - side) / 2, side, side);
    QPixmap pm = QPixmap::fromImage(img.scaled(72, 72, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    thumb_->setPixmap(pm);
}

void ImagePicker::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls() && e->mimeData()->urls().first().isLocalFile()) e->acceptProposedAction();
}

void ImagePicker::dropEvent(QDropEvent* e) {
    QString f = e->mimeData()->urls().first().toLocalFile();
    if (!QImageReader(f).canRead()) return;
    set(f);
    changed_ = true;
}

// ============================================================================ LevelBar

void LevelBar::setLevel(float lin) {
    float db = lin > 1e-6f ? 20.f * std::log10(lin) : -90.f;
    db_ = std::max(db, db_ - 2.f);
    update();
}

void LevelBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(Qt::NoPen);
    p.setBrush(palette().color(QPalette::Base));
    p.drawRoundedRect(r, 4, 4);
    float t = std::clamp((db_ + 60.f) / 60.f, 0.f, 1.f);
    if (t <= 0) return;
    QColor c = db_ > -3.f ? theme::error() : db_ > -12.f ? theme::warn() : theme::ok();
    p.setBrush(c);
    p.drawRoundedRect(QRectF(r.left(), r.top(), r.width() * t, r.height()), 4, 4);
}

// ============================================================================ RecordDialog

RecordDialog::RecordDialog(App& app, QWidget* parent) : QDialog(parent), app_(app) {
    setWindowTitle("Record a sound");
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(10);

    Params& p = app.engine().params();
    QString effect = p.fxOn ? presetName(VoicePreset(p.preset.load())) : "None";
    auto* note = new QLabel(QString("Records your voice the way others hear it: cleanup %1, voice effect "
                                    "<b>%2</b>. Soundboard sounds aren't included. Up to %3 seconds.")
                                .arg(p.cleanupOn ? "on" : "off", effect)
                                .arg(int(Recorder::kMaxSeconds)));
    note->setWordWrap(true);
    lay->addWidget(note);

    // Record button + time + level.
    auto* recRow = new QHBoxLayout;
    rec_ = new QPushButton("●  Record");
    rec_->setObjectName("recordButton");
    rec_->setMinimumSize(130, 44);
    rec_->setDefault(true);
    time_ = new QLabel(fmtTime(0) + " / " + fmtTime(Recorder::kMaxSeconds));
    time_->setObjectName("bigTime");
    level_ = new LevelBar;
    level_->setMinimumHeight(10);
    auto* tl = new QVBoxLayout;
    tl->addWidget(time_);
    tl->addWidget(level_);
    recRow->addWidget(rec_);
    recRow->addSpacing(8);
    recRow->addLayout(tl, 1);
    lay->addLayout(recRow);

    state_ = new QLabel;
    state_->setWordWrap(true);
    lay->addWidget(state_);

    auto* form = new QFormLayout;
    name_ = new QLineEdit(QString("Recording %1").arg(app.library().sounds().size() + 1));
    name_->selectAll();
    form->addRow("Name", name_);
    image_ = new ImagePicker(QString());
    form->addRow("Image", image_);
    trim_ = new QCheckBox("Trim silence at the start and end");
    trim_->setChecked(true);
    form->addRow("", trim_);
    lay->addLayout(form);

    auto* buttons = new QDialogButtonBox;
    preview_ = buttons->addButton("▶  Preview", QDialogButtonBox::ActionRole);
    preview_->setToolTip("Plays the take in your headphones only.");
    save_ = buttons->addButton("Save sound", QDialogButtonBox::AcceptRole);
    save_->setObjectName("accentButton");
    buttons->addButton(QDialogButtonBox::Cancel);
    preview_->setEnabled(false);
    save_->setEnabled(false);
    lay->addWidget(buttons);

    connect(rec_, &QPushButton::clicked, this, &RecordDialog::toggle);
    connect(preview_, &QPushButton::clicked, this, [this] { if (!take_.isEmpty()) app_.previewFile(take_); });
    connect(buttons, &QDialogButtonBox::accepted, this, &RecordDialog::save);
    connect(buttons, &QDialogButtonBox::rejected, this, &RecordDialog::reject);

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &RecordDialog::tick);
    timer_->start(33);

    if (app.engine().status().micName.empty())
        setState("No microphone is connected, so there's nothing to record yet.", true);
    else
        setState("Press Record (or Space) and talk. Press again to stop.");
    rec_->setFocus();
    resize(460, sizeHint().height());
}

RecordDialog::~RecordDialog() {
    if (app_.isRecording()) {
        QString err;
        QString f = app_.stopRecording(&err, false);
        if (!f.isEmpty()) app_.discardRecording(f);
    }
}

void RecordDialog::setState(const QString& text, bool error) {
    state_->setText(error ? QString("<span style='color:%1'>%2</span>").arg(theme::css(theme::error()), text.toHtmlEscaped())
                          : text.toHtmlEscaped());
}

void RecordDialog::toggle() {
    if (app_.isRecording()) stopTake();
    else startTake();
}

void RecordDialog::startTake() {
    if (!take_.isEmpty()) { app_.discardRecording(take_); take_.clear(); }
    QString err;
    if (!app_.startRecording(&err)) { setState("Couldn't start recording: " + err, true); return; }
    rec_->setText("■  Stop");
    rec_->setProperty("recording", true);
    rec_->style()->unpolish(rec_);
    rec_->style()->polish(rec_);
    preview_->setEnabled(false);
    save_->setEnabled(false);
    setState("Recording…");
}

void RecordDialog::stopTake() {
    QString err;
    take_ = app_.stopRecording(&err, trim_->isChecked());
    rec_->setText("●  Record again");
    rec_->setProperty("recording", false);
    rec_->style()->unpolish(rec_);
    rec_->style()->polish(rec_);
    if (take_.isEmpty()) { setState(err, true); return; }
    preview_->setEnabled(true);
    save_->setEnabled(true);
    save_->setDefault(true);
    setState("Got it. Preview it, give it a name, then save.");
    name_->setFocus();
    name_->selectAll();
}

void RecordDialog::tick() {
    level_->setLevel(app_.engine().meters().micOut.load());
    if (app_.isRecording()) {
        time_->setText(fmtTime(app_.recordingSeconds()) + " / " + fmtTime(Recorder::kMaxSeconds));
        if (app_.recordingHitLimit()) stopTake();
    }
}

void RecordDialog::save() {
    if (take_.isEmpty()) return;
    app_.addRecording(take_, name_->text(), image_->path());
    take_.clear();
    QDialog::accept();
}

void RecordDialog::reject() {
    if (!take_.isEmpty()) { app_.discardRecording(take_); take_.clear(); }
    QDialog::reject();
}

// ============================================================================ SoundDialog

namespace {
// Speed slider is logarithmic: 0..1000 -> 0.1x..5x, 1x at ~589.
constexpr double kSpeedSpan = 50.0; // 5.0 / 0.1
int speedToSlider(double s) { return int(std::lround(1000.0 * std::log(s / kMinSpeed) / std::log(kSpeedSpan))); }
double sliderToSpeed(int v) { return kMinSpeed * std::pow(kSpeedSpan, v / 1000.0); }
QString secs(double s) { return QString::number(s, 'f', s < 10 ? 2 : 1) + " s"; }
} // namespace

SoundDialog::SoundDialog(App& app, const QString& id, QWidget* parent) : QDialog(parent), app_(app), id_(id) {
    const SoundEntry* e = app.library().find(id);
    const RenderSettings rs = e ? e->render : RenderSettings{};
    setWindowTitle("Edit sound");
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(10);

    // ---- name + image
    auto* top = new QFormLayout;
    name_ = new QLineEdit(e ? e->title : QString());
    top->addRow("Name", name_);
    image_ = new ImagePicker(e ? e->image : QString());
    top->addRow("Image", image_);
    lay->addLayout(top);

    // ---- trim
    auto* trimBox = new QGroupBox("Trim");
    auto* tl = new QVBoxLayout(trimBox);
    wave_ = new WaveformView;
    wave_->setSource(app.source(id));
    wave_->setRange(rs.start, rs.end);
    wave_->setToolTip("Drag the handles to choose the part that plays.\n"
                      "The file itself is never changed; Reset brings the rest back.");
    tl->addWidget(wave_);
    auto* trimRow = new QHBoxLayout;
    trimInfo_ = new QLabel;
    trimInfo_->setObjectName("dimText");
    auto* resetTrim = new QPushButton("Reset trim");
    auto* zoomTrim = new QPushButton("Zoom to trim");
    zoomTrim->setToolTip("Zoom in around the kept part for fine-tuning (mouse wheel zooms too)");
    auto* showAll = new QPushButton("Show all");
    trimRow->addWidget(trimInfo_, 1);
    trimRow->addWidget(zoomTrim);
    trimRow->addWidget(showAll);
    trimRow->addWidget(resetTrim);
    connect(zoomTrim, &QPushButton::clicked, this, [this] {
        const double pad = std::max(0.05, (wave_->end() - wave_->start()) * 0.08);
        wave_->setView(wave_->start() - pad, wave_->end() + pad);
    });
    connect(showAll, &QPushButton::clicked, this, [this] { wave_->zoomToFit(); });
    tl->addLayout(trimRow);
    lay->addWidget(trimBox);

    // ---- speed + volume + mode
    auto* playBox = new QGroupBox("Playback");
    auto* pf = new QFormLayout(playBox);
    auto* speedRow = new QHBoxLayout;
    speed_ = new QSlider(Qt::Horizontal);
    speed_->setRange(0, 1000);
    speedVal_ = new QLabel;
    speedVal_->setMinimumWidth(52);
    speedRow->addWidget(speed_, 1);
    speedRow->addWidget(speedVal_);
    for (double q : {0.5, 1.0, 2.0}) {
        auto* b = new QPushButton(QString::number(q) + "×");
        b->setMinimumWidth(b->fontMetrics().horizontalAdvance(b->text()) + 26);
        connect(b, &QPushButton::clicked, this, [this, q] { setSpeed(q); });
        speedRow->addWidget(b);
    }
    pf->addRow("Speed", speedRow);
    pitch_ = new QCheckBox("Pitch follows speed (tape style: faster = higher)");
    pitch_->setToolTip("Off: the speed changes but the pitch stays the same (time-stretch).\n"
                       "On: like speeding up a tape, pitch goes up with speed.");
    pitch_->setChecked(!rs.keepPitch);
    pf->addRow("", pitch_);

    auto* volRow = new QHBoxLayout;
    volume_ = new QSlider(Qt::Horizontal);
    volume_->setRange(-30, 12);
    volume_->setValue(e ? int(std::lround(e->volumeDb)) : 0);
    volumeVal_ = new QLabel;
    volumeVal_->setMinimumWidth(52);
    auto* volReset = new QPushButton("0 dB");
    volReset->setFixedWidth(52);
    volRow->addWidget(volume_, 1);
    volRow->addWidget(volumeVal_);
    volRow->addWidget(volReset);
    pf->addRow("Volume", volRow);

    mode_ = new QComboBox;
    mode_->addItem("Play once (press again restarts)", int(PlayMode::Restart));
    mode_->addItem("Play once (presses layer)", int(PlayMode::Overlap));
    mode_->addItem("Play while held", int(PlayMode::Hold));
    mode_->addItem("Loop until pressed again", int(PlayMode::ToggleLoop));
    mode_->setCurrentIndex(std::max(0, mode_->findData(int(e ? e->mode : PlayMode::Restart))));
    pf->addRow("Play mode", mode_);

    QString info = app.clipInfo(id);
    if (e && !e->sourceUrl.isEmpty())
        info += QString("<br><a href='%1'>Source page</a>").arg(e->sourceUrl.toHtmlEscaped());
    auto* infoL = new QLabel(info);
    infoL->setOpenExternalLinks(true);
    infoL->setObjectName("dimText");
    pf->addRow("", infoL);
    lay->addWidget(playBox);

    // ---- buttons
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto* preview = buttons->addButton("▶  Preview", QDialogButtonBox::ActionRole);
    preview->setToolTip("Plays your current edits in your headphones only (Space).");
    preview->setShortcut(Qt::Key_Space);
    auto* stop = buttons->addButton("■", QDialogButtonBox::ActionRole);
    stop->setToolTip("Stop preview");
    stop->setFixedWidth(40);
    auto* resetAll = buttons->addButton("Reset all", QDialogButtonBox::ResetRole);
    resetAll->setToolTip("Full length, normal speed, 0 dB");
    lay->addWidget(buttons);

    setSpeed(rs.speed);
    connect(speed_, &QSlider::valueChanged, this, [this] { updateLabels(); });
    connect(volume_, &QSlider::valueChanged, this, [this] { updateLabels(); });
    connect(pitch_, &QCheckBox::toggled, this, [this] { updateLabels(); });
    connect(wave_, &WaveformView::rangeChanged, this, [this] { updateLabels(); });
    connect(resetTrim, &QPushButton::clicked, this, [this] { wave_->setRange(0, 0); updateLabels(); });
    connect(volReset, &QPushButton::clicked, this, [this] { volume_->setValue(0); });
    connect(resetAll, &QPushButton::clicked, this, [this] {
        wave_->setRange(0, 0);
        setSpeed(1.0);
        pitch_->setChecked(false);
        volume_->setValue(0);
    });
    connect(preview, &QPushButton::clicked, this, [this] {
        previewStart_ = wave_->start();
        previewEnd_ = wave_->end();
        app_.previewRender(id_, settings(), float(volume_->value()));
    });
    connect(stop, &QPushButton::clicked, this, [this] { app_.stopAll(); });
    connect(buttons, &QDialogButtonBox::accepted, this, &SoundDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // Waveform arrives late if the sound is still loading; playhead follows the preview.
    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &SoundDialog::tick);
    timer_->start(33);
    updateLabels();
    resize(600, sizeHint().height());
}

void SoundDialog::setSpeed(double s) {
    speed_->setValue(speedToSlider(std::clamp(s, kMinSpeed, kMaxSpeed)));
    updateLabels();
}

RenderSettings SoundDialog::settings() const {
    RenderSettings r;
    const double dur = wave_->duration();
    r.start = wave_->start() > 0.0005 ? wave_->start() : 0.0;
    r.end = (dur > 0 && wave_->end() < dur - 0.0005) ? wave_->end() : 0.0; // 0 = to the end
    double sp = sliderToSpeed(speed_->value());
    if (std::fabs(sp - 1.0) < 0.02) sp = 1.0; // snap to exactly 1x
    r.speed = std::round(sp * 100.0) / 100.0;
    r.keepPitch = !pitch_->isChecked();
    return r;
}

void SoundDialog::updateLabels() {
    const RenderSettings r = settings();
    speedVal_->setText(QString::number(r.speed, 'f', 2) + "×");
    volumeVal_->setText(QString("%1 dB").arg(volume_->value()));
    pitch_->setEnabled(r.speed != 1.0);
    const double len = wave_->end() - wave_->start();
    QString t = QString("%1 → %2   ·   %3").arg(secs(wave_->start()), secs(wave_->end()), secs(len));
    if (r.speed != 1.0) t += QString(" (plays %1 at %2×)").arg(secs(len / r.speed)).arg(r.speed);
    if (wave_->duration() > 0 && len < wave_->duration() - 0.001) t += "   ·   trimmed, original kept";
    trimInfo_->setText(wave_->duration() > 0 ? t : QString("Loading waveform…"));
}

void SoundDialog::tick() {
    if (wave_->duration() <= 0) {
        if (auto src = app_.source(id_)) {
            const SoundEntry* e = app_.library().find(id_);
            wave_->setSource(src);
            if (e) wave_->setRange(e->render.start, e->render.end);
            updateLabels();
        }
    }
    float p = app_.engine().slotProgress(app_.previewSlot());
    wave_->setPlayhead(p >= 0 ? previewStart_ + p * (previewEnd_ - previewStart_) : -1.0);
}

void SoundDialog::accept() {
    const SoundEntry* e = app_.library().find(id_);
    if (!e) { QDialog::accept(); return; }
    const RenderSettings now = settings(), was = e->render;
    if (name_->text().trimmed() != e->title) app_.rename(id_, name_->text());
    if (float(volume_->value()) != e->volumeDb) app_.setVolume(id_, float(volume_->value()));
    PlayMode m = PlayMode(mode_->currentData().toInt());
    if (m != e->mode) app_.setMode(id_, m);
    if (image_->changed()) app_.setImage(id_, image_->path());
    if (now.start != was.start || now.end != was.end || now.speed != was.speed || now.keepPitch != was.keepPitch)
        app_.setRender(id_, now);
    QDialog::accept();
}

} // namespace vfx
