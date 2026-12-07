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
    viewmodels/StatusText.h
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
    QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
)

# Firma de release: ver tools/generate-release-keystore.sh y
# tools/build-apk.sh --release. androiddeployqt lee el keystore/alias/
# contraseñas de las variables de entorno QT_ANDROID_KEYSTORE_PATH,
# QT_ANDROID_KEYSTORE_ALIAS, QT_ANDROID_KEYSTORE_STORE_PASS y
# QT_ANDROID_KEYSTORE_KEY_PASS en el momento de compilar el target "apk"
# (no son propiedades de CMake); QT_ANDROID_SIGN_APK solo activa el flag
# --sign. El keystore y las contraseñas nunca se commitean (ver .gitignore).
option(QT_ANDROID_SIGN_APK "Firmar el APK con el keystore de release" OFF)
