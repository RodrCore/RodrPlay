#pragma once

#include <jni.h>

#include <optional>
#include <string>
#include <vector>

#include "engine/format/AudioFormat.h"
#include "engine/output/DeviceRanking.h"

namespace rodrplay::backends {

// Un formato en el que el sistema puede mezclar de forma bit-perfect para un
// dispositivo (AudioMixerAttributes con MIXER_BEHAVIOR_BIT_PERFECT, Android 14+).
struct AndroidMixerFormat {
    unsigned sampleRate = 0;
    unsigned channels = 0;
    engine::SampleFormat format = engine::SampleFormat::PCM_S16;

    friend bool operator==(const AndroidMixerFormat&, const AndroidMixerFormat&) = default;
};

// Una salida de audio del telefono, como la informa AudioManager.getDevices().
struct AndroidAudioDevice {
    int id = -1; // AudioDeviceInfo.getId(): lo que AAudio espera en setDeviceId
    int type = 0; // AudioDeviceInfo.TYPE_*
    std::string name;
    engine::DeviceKind kind = engine::DeviceKind::Unknown;
    // Vacio si el sistema no ofrece modo bit-perfect para el dispositivo (Android
    // anterior a 14, o dispositivo que no lo soporta, como el altavoz).
    std::vector<AndroidMixerFormat> bitPerfectFormats;
};

// Guarda el JavaVM y el contexto de la aplicacion para poder preguntarle a
// AudioManager. Llamar una vez al arrancar, desde el codigo que si conoce Qt
// (ui/main.cpp): este modulo no depende de Qt. `applicationContext` se copia
// como referencia global.
void initAndroidAudioDevices(JavaVM* vm, jobject applicationContext);

// Salidas de audio actuales. Vacio si no se inicializo o falla JNI. Hilo de
// control: hace llamadas JNI (no usar en el hilo de audio).
std::vector<AndroidAudioDevice> listAndroidOutputDevices();

// El DAC USB para el modo bit-perfect automatico (engine::pickExternalDac: solo
// USB; la salida integrada nunca se elige sola). std::nullopt si no hay.
std::optional<AndroidAudioDevice> pickPreferredAndroidDevice();

// Pide al sistema que mezcle de forma bit-perfect para `deviceId` en `format`
// (AudioManager.setPreferredMixerAttributes, MODIFY_AUDIO_SETTINGS). Los streams
// de musica con ese mismo formato hacia el dispositivo no se mezclan ni
// resamplean. false si el sistema no lo ofrece o lo rechaza.
bool enableBitPerfectMixer(int deviceId, const AndroidMixerFormat& format);

// Devuelve el mezclador del dispositivo a su comportamiento normal.
void clearBitPerfectMixer(int deviceId);

} // namespace rodrplay::backends
