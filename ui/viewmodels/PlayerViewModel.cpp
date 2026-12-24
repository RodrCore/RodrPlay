#include "ui/viewmodels/PlayerViewModel.h"

#include <QDir>
#include <QStandardPaths>
#include <algorithm>
#include <utility>

namespace rodrplay::ui {

namespace {
constexpr int kPositionPollMs = 200;
constexpr int kEqSaveDelayMs = 500;
const QStringList kSupportedExtensions = {"*.wav", "*.mp3", "*.flac", "*.m4a", "*.aac"};
} // namespace

PlayerViewModel::PlayerViewModel(core::PlayerController::OutputFactory outputFactory,
                                 QObject* parent)
    : QObject(parent), controller_(std::move(outputFactory)) {
    connect(&positionTimer_, &QTimer::timeout, this, &PlayerViewModel::positionChanged);
    // El pipeline puede detenerse solo (fin de pista, dispositivo perdido): la UI lo sigue.
    connect(&positionTimer_, &QTimer::timeout, this, [this] {
        const bool playing = controller_.isPlaying();
        const bool lost = controller_.deviceLost();
        if (playing != lastPlaying_ || lost != lastLost_) {
            lastPlaying_ = playing;
            lastLost_ = lost;
            emit isPlayingChanged();
            emit statusChanged();
        }
    });
    positionTimer_.start(kPositionPollMs);
    eqSaveTimer_.setSingleShot(true);
    eqSaveTimer_.setInterval(kEqSaveDelayMs);
    connect(&eqSaveTimer_, &QTimer::timeout, this, [this] { controller_.saveEqSettings(); });
    controller_.setEqPath(QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation))
                              .filePath("eq.cfg")
                              .toStdString());
    controller_.setReplayGainPath(
        QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation))
            .filePath("rg.cfg")
            .toStdString());
    refreshFiles();
}

PlayerViewModel::~PlayerViewModel() {
    if (eqSaveTimer_.isActive()) {
        controller_.saveEqSettings();
    }
}

QString PlayerViewModel::mediaDir() const {
    // Carpeta propia de la app (sin permiso de almacenamiento: ver
    // docs/stages/stage-1.md, limite reconocido de esta etapa). El usuario
    // (o adb push) deja archivos ahi para probarlos.
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

void PlayerViewModel::refreshFiles() {
    QDir dir(mediaDir());
    dir.mkpath(".");
    files_ = dir.entryList(kSupportedExtensions, QDir::Files, QDir::Name);
    emit filesChanged();
}

void PlayerViewModel::playFile(const QString& fileName) {
    const QString path = QDir(mediaDir()).filePath(fileName);
    if (controller_.play(path.toStdString())) {
        currentFile_ = fileName;
        emit currentFileChanged();
        emit isPlayingChanged();
        emit statusChanged(); // el camino de audio se decide al abrir cada pista
    }
}

StatusText PlayerViewModel::statusText() const {
    return describeStatus(controller_.playbackStatus(), !currentFile_.isEmpty(),
                          controller_.deviceLost());
}

QString PlayerViewModel::qualityHeadline() const {
    return QString::fromStdString(statusText().headline);
}

QString PlayerViewModel::qualityDetail() const {
    return QString::fromStdString(statusText().detail);
}

QString PlayerViewModel::volumeHint() const {
    return QString::fromStdString(statusText().volumeHint);
}

bool PlayerViewModel::bitPerfect() const {
    return controller_.playbackStatus().bitPerfect;
}

bool PlayerViewModel::volumeEnabled() const {
    const auto status = controller_.playbackStatus();
    return !status.bitPerfect && !status.volumeIgnored;
}

void PlayerViewModel::applyEq(const engine::EqSettings& settings, bool persistNow) {
    controller_.setEqSettings(settings, persistNow);
    if (persistNow) {
        eqSaveTimer_.stop();
    } else {
        eqSaveTimer_.start(); // reinicia: guarda 500 ms despues del ultimo paso
    }
    emit eqChanged();
    emit statusChanged();
    // El fundido de 10 ms al apagar o encender termina un instante despues:
    // el estado (bit-perfect o no) se vuelve a leer entonces.
    QTimer::singleShot(100, this, &PlayerViewModel::statusChanged);
}

void PlayerViewModel::setReplayGainMode(int mode) {
    if (mode < 0 || mode > static_cast<int>(engine::ReplayGainMode::Album)) {
        return;
    }
    auto settings = controller_.replayGainSettings();
    settings.mode = static_cast<engine::ReplayGainMode>(mode);
    controller_.setReplayGainSettings(settings);
    emit replayGainModeChanged();
    emit statusChanged();
    QTimer::singleShot(100, this, &PlayerViewModel::statusChanged); // fin de la rampa
}

void PlayerViewModel::setEqEnabled(bool enabled) {
    auto settings = controller_.eqSettings();
    settings.enabled = enabled;
    applyEq(settings, true);
}

QVariantList PlayerViewModel::eqGains() const {
    const auto bands = controller_.eqSettings().bands;
    QVariantList gains;
    for (std::size_t i = 0; i < engine::kMaxEqBands; ++i) {
        gains.append(i < bands.size() ? bands[i].gainDb : 0.0);
    }
    return gains;
}

QStringList PlayerViewModel::eqLabels() const {
    return {"31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"};
}

void PlayerViewModel::setEqGain(int band, qreal db) {
    if (band < 0 || band >= static_cast<int>(engine::kMaxEqBands)) {
        return;
    }
    auto settings = controller_.eqSettings();
    // Un archivo con menos bandas que la UI: se completan con las de fabrica.
    const auto defaults = engine::defaultTenBandEq();
    while (settings.bands.size() <= static_cast<std::size_t>(band)) {
        settings.bands.push_back(defaults.bands[settings.bands.size()]);
    }
    settings.bands[static_cast<std::size_t>(band)].gainDb = std::clamp(db, -12.0, 12.0);
    applyEq(settings, false);
}

void PlayerViewModel::resetEq() {
    auto settings = engine::defaultTenBandEq();
    settings.enabled = controller_.eqSettings().enabled;
    applyEq(settings, true);
}

void PlayerViewModel::setVolume(qreal linear) {
    controller_.setVolume(static_cast<float>(linear));
    emit volumeChanged();
}

void PlayerViewModel::togglePlayPause() {
    if (controller_.isPlaying()) {
        controller_.pause();
    } else {
        controller_.resume();
    }
    emit isPlayingChanged();
}

void PlayerViewModel::next() {
    if (files_.isEmpty()) {
        return;
    }
    const int currentIndex = files_.indexOf(currentFile_);
    const int nextIndex = (currentIndex + 1) % files_.size();
    playFile(files_.at(nextIndex));
}

void PlayerViewModel::seekToFraction(qreal fraction) {
    const std::uint64_t total = controller_.totalFrames();
    controller_.seek(static_cast<std::uint64_t>(fraction * static_cast<qreal>(total)));
}

bool PlayerViewModel::isPlaying() const {
    return controller_.isPlaying();
}

qreal PlayerViewModel::positionSeconds() const {
    const engine::AudioFormat fmt = controller_.currentFormat();
    if (fmt.sampleRate == 0) {
        return 0.0;
    }
    return static_cast<qreal>(controller_.framesPlayed()) / fmt.sampleRate;
}

qreal PlayerViewModel::durationSeconds() const {
    const engine::AudioFormat fmt = controller_.currentFormat();
    if (fmt.sampleRate == 0) {
        return 0.0;
    }
    return static_cast<qreal>(controller_.totalFrames()) / fmt.sampleRate;
}

} // namespace rodrplay::ui
