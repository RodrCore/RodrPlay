#include "ui/viewmodels/PlayerViewModel.h"

#include <QDir>
#include <QStandardPaths>
#include <utility>

namespace rodrplay::ui {

namespace {
constexpr int kPositionPollMs = 200;
const QStringList kSupportedExtensions = {"*.wav", "*.mp3", "*.flac", "*.m4a", "*.aac"};
} // namespace

PlayerViewModel::PlayerViewModel(core::PlayerController::OutputFactory outputFactory, QObject* parent)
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
    refreshFiles();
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
    return describeStatus(controller_.playbackStatus(), !currentFile_.isEmpty(), controller_.deviceLost());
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
