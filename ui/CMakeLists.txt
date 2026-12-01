# UI Qt/QML, solo Android por ahora (ver CMakeLists.txt raiz,
# RODRPLAY_BUILD_UI). Necesita Qt6 para Android (QT_HOST_PATH apuntando a la
# version desktop, ver CLAUDE.md "Entorno de desarrollo").
find_package(Qt6 REQUIRED COMPONENTS Core Gui Qml Quick)

set(CMAKE_AUTOMOC ON)

qt_policy(SET QTP0001 NEW) # resource prefix ':/qt/qml/<URI>/', consistente con loadFromModule()

qt_add_executable(RodrPlay
    main.cpp
    viewmodels/PlayerViewModel.cpp
    viewmodels/PlayerViewModel.h
)

qt_add_qml_module(RodrPlay
    URI RodrPlay
    VERSION 1.0
    QML_FILES qml/Main.qml
)

target_include_directories(RodrPlay PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(RodrPlay PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    rodrplay_core
    rodrplay_engine
    rodrplay_backend_aaudio
)

set_target_properties(RodrPlay PROPERTIES
    QT_ANDROID_PACKAGE_NAME "org.rodrcore.rodrplay"
)
