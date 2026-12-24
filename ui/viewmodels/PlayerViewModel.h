#pragma once

#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <memory>

#include "core/playback/PlayerController.h"
#include "ui/viewmodels/StatusText.h"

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
    // Indicador de estado (Etapa 3): ver StatusText.h.
    Q_PROPERTY(QString qualityHeadline READ qualityHeadline NOTIFY statusChanged)
    Q_PROPERTY(QString qualityDetail READ qualityDetail NOTIFY statusChanged)
    Q_PROPERTY(bool bitPerfect READ bitPerfect NOTIFY statusChanged)
    // Volumen de la app: sin efecto en bit-perfect (manda el sistema/DAC).
    Q_PROPERTY(qreal volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool volumeEnabled READ volumeEnabled NOTIFY statusChanged)
    Q_PROPERTY(QString volumeHint READ volumeHint NOTIFY statusChanged)
    // Ecualizador (Etapa 4): 10 bandas de una octava, ganancia en dB.
    Q_PROPERTY(bool eqEnabled READ eqEnabled WRITE setEqEnabled NOTIFY eqChanged)
    Q_PROPERTY(QVariantList eqGains READ eqGains NOTIFY eqChanged)
    Q_PROPERTY(QStringList eqLabels READ eqLabels CONSTANT)
    // ReplayGain: 0 apagado, 1 pista, 2 album. Preamp y proteccion en rg.cfg.
    Q_PROPERTY(
        int replayGainMode READ replayGainMode WRITE setReplayGainMode NOTIFY replayGainModeChanged)

public:
    explicit PlayerViewModel(core::PlayerController::OutputFactory outputFactory,
                             QObject* parent = nullptr);
    ~PlayerViewModel() override;

    bool isPlaying() const;
    QString currentFile() const { return currentFile_; }
    qreal positionSeconds() const;
    qreal durationSeconds() const;
    QStringList files() const { return files_; }
    QString qualityHeadline() const;
    QString qualityDetail() const;
    bool bitPerfect() const;
    qreal volume() const { return controller_.volume(); }
    void setVolume(qreal linear);
    bool volumeEnabled() const;
    QString volumeHint() const;

    bool eqEnabled() const { return controller_.eqSettings().enabled; }
    void setEqEnabled(bool enabled);
    QVariantList eqGains() const;
    QStringList eqLabels() const;

    int replayGainMode() const { return static_cast<int>(controller_.replayGainSettings().mode); }
    void setReplayGainMode(int mode);

    Q_INVOKABLE void setEqGain(int band, qreal db);
    Q_INVOKABLE void resetEq();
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
    void statusChanged();
    void volumeChanged();
    void eqChanged();
    void replayGainModeChanged();

private:
    StatusText statusText() const;
    void applyEq(const engine::EqSettings& settings, bool persistNow);

    QString mediaDir() const;

    core::PlayerController controller_;
    QString currentFile_;
    QStringList files_;
    QTimer positionTimer_;
    QTimer eqSaveTimer_; // guarda al soltar un control, no en cada paso del arrastre
    bool lastPlaying_ = false;
    bool lastLost_ = false;
};

} // namespace rodrplay::ui
