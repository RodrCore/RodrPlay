#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <memory>

// shortcut: AAudioOutput fijo aqui; cuando se agregue Linux/Windows
// (Etapa 2) esto se mueve a una fabrica por plataforma, no a un #include
// directo del backend de Android en el punto de entrada de la UI.
#include "backends/aaudio/AAudioOutput.h"
#include "ui/viewmodels/PlayerViewModel.h"

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);

    rodrplay::ui::PlayerViewModel viewModel(
        []() { return std::make_unique<rodrplay::backends::AAudioOutput>(); });

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("playerViewModel", &viewModel);
    engine.loadFromModule("RodrPlay", "Main");

    if (engine.rootObjects().isEmpty()) {
        return -1;
    }

    return app.exec();
}
