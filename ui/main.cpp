#include <QGuiApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <memory>

// shortcut: AAudioOutput fijo aqui; cuando se agregue Linux/Windows
// (Etapa 2) esto se mueve a una fabrica por plataforma, no a un #include
// directo del backend de Android en el punto de entrada de la UI.
#include "backends/aaudio/AAudioOutput.h"
#include "backends/aaudio/AndroidAudioDevices.h"
#include "ui/viewmodels/PlayerViewModel.h"

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);

    // El backend de audio pregunta a AudioManager por los DAC; no conoce Qt, asi
    // que aqui se le da el JavaVM y el contexto de la aplicacion.
    rodrplay::backends::initAndroidAudioDevices(QJniEnvironment::javaVM(),
                                                QNativeInterface::QAndroidApplication::context().object());

    // Una salida nueva por pista: si hay un DAC USB conectado se elige (modo
    // bit-perfect del sistema); si no, salida compartida normal.
    rodrplay::ui::PlayerViewModel viewModel([]() {
        auto output = std::make_unique<rodrplay::backends::AAudioOutput>();
        if (const auto dac = rodrplay::backends::pickPreferredAndroidDevice()) {
            qInfo("RodrPlay: DAC USB detectado: %s (id %d, %zu formatos bit-perfect)", dac->name.c_str(), dac->id,
                  dac->bitPerfectFormats.size());
            output->selectDevice(*dac);
        }
        return output;
    });

    for (const auto& device : rodrplay::backends::listAndroidOutputDevices()) {
        qInfo("RodrPlay: salida de audio id=%d tipo=%d clase=%d '%s' bit-perfect=%zu", device.id, device.type,
              static_cast<int>(device.kind), device.name.c_str(), device.bitPerfectFormats.size());
    }

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("playerViewModel", &viewModel);
    engine.loadFromModule("RodrPlay", "Main");

    if (engine.rootObjects().isEmpty()) {
        return -1;
    }

    return app.exec();
}
