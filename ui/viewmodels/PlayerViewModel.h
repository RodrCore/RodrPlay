#pragma once

#include <QObject>
#include <QStringList>
#include <QTimer>
#include <memory>

#include "core/playback/PlayerController.h"

namespace rodrplay::ui {

// Puente entre core::PlayerController y QML. Vive en el hilo principal de
// Qt (nunca el hilo de audio de RealtimePipeline): el QTimer sondea
// framesPlayed() para la barra de progreso, no hay nada de tiempo real aqui.
class PlayerViewModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool isPlaying READ isPlaying NOTIFY isPlayingChanged)
    Q_PROPERTY(QString currentFile READ currentFile NOTIFY currentFileChanged)
    Q_PROPERTY(qreal positionSeconds READ positionSeconds NOTIFY positionChanged)
    Q_PROPERTY(qreal durationSeconds READ durationSeconds NOTIFY positionChanged)
    Q_PROPERTY(QStringList files READ files NOTIFY filesChanged)

public:
    explicit PlayerViewModel(core::PlayerController::OutputFactory outputFactory, QObject* parent = nullptr);

    bool isPlaying() const;
    QString currentFile() const { return currentFile_; }
    qreal positionSeconds() const;
    qreal durationSeconds() const;
    QStringList files() const { return files_; }

    Q_INVOKABLE void refreshFiles();
    Q_INVOKABLE void playFile(const QString& fileName);
    Q_INVOKABLE void togglePlayPause();
    Q_INVOKABLE void next();
    Q_INVOKABLE void seekToFraction(qreal fraction);

signals:
    void isPlayingChanged();
    void currentFileChanged();
    void positionChanged();
    void filesChanged();

private:
    QString mediaDir() const;

    core::PlayerController controller_;
    QString currentFile_;
    QStringList files_;
    QTimer positionTimer_;
};

} // namespace rodrplay::ui
