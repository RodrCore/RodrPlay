#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "engine/format/AudioFormat.h"

namespace rodrplay::engine {

// Conversion de contenedor PCM sin perdida, para backends cuyo dispositivo no
// acepta el formato exacto de la fuente pero si uno mas ancho (p. ej. un DAC
// que solo abre a 24 o 32 bits). Las muestras son enteros con signo little
// endian justificados a la izquierda en su contenedor, asi que ensanchar es
// anadir bytes bajos a cero: el valor de cada muestra no cambia.
//
// Tiempo real: sin memoria ni bloqueos.

// Verdadero si convertir de `from` (con `fromValidBits` bits utiles; 0 = todo
// el contenedor) a `to` no pierde informacion: igual formato, ensanchar
// S16 -> S24/S32 o S24 -> S32, o S32 con 24 bits validos -> S24. float no.
constexpr bool isLosslessConversion(SampleFormat from, unsigned fromValidBits, SampleFormat to) {
    if (from == to) {
        return true;
    }
    const auto isInt = [](SampleFormat f) {
        return f == SampleFormat::PCM_S16 || f == SampleFormat::PCM_S24 ||
               f == SampleFormat::PCM_S32;
    };
    if (!isInt(from) || !isInt(to)) {
        return false;
    }
    if (sampleFormatBytes(to) > sampleFormatBytes(from)) {
        return true;
    }
    // Reducir contenedor solo si los bits utiles caben (S32 con <= 24 validos -> S24).
    const unsigned valid =
        fromValidBits == 0 ? static_cast<unsigned>(sampleFormatBytes(from) * 8) : fromValidBits;
    return valid <= sampleFormatBytes(to) * 8;
}

// Contenedor PCM entero con sus bits utiles (justificados a la izquierda).
struct Container {
    SampleFormat format;
    std::uint8_t validBits; // 0 = todo el contenedor
};

// Contenedores en los que se puede entregar `fmt` sin perder bits, del exacto
// (siempre el primero) a los mas anchos; devuelve cuantos escribio en `out`.
// El orden es el de preferencia de los backends al abrir un dispositivo
// exclusivo que no acepta el formato exacto. Float y lo no entero: solo el exacto.
inline std::size_t losslessContainers(const AudioFormat& fmt, Container (&out)[4]) {
    std::size_t n = 0;
    out[n++] = {fmt.sampleFormat, fmt.validBits};
    switch (fmt.sampleFormat) {
    case SampleFormat::PCM_S16:
        out[n++] = {SampleFormat::PCM_S24, 24};
        out[n++] = {SampleFormat::PCM_S32, 24};
        out[n++] = {SampleFormat::PCM_S32, 32};
        break;
    case SampleFormat::PCM_S24:
        out[n++] = {SampleFormat::PCM_S32, 24};
        out[n++] = {SampleFormat::PCM_S32, 32};
        break;
    case SampleFormat::PCM_S32:
        if (fmt.validBits != 0 && fmt.validBits <= 24) {
            out[n++] = {SampleFormat::PCM_S24, 24};
            out[n++] = {SampleFormat::PCM_S32, 32};
        }
        break;
    default:
        break;
    }
    return n;
}

// Convierte `in` (muestras de `from`) a `out` (muestras de `to`). Con
// `duplicateToStereo` cada muestra se escribe dos veces (mono -> L y R): out
// debe tener n * bytes(to) * (duplicado ? 2 : 1) bytes. Devuelve false, sin
// escribir nada, si la conversion no es sin perdida para formatos con todo el
// contenedor util (ver isLosslessConversion; S32 -> S24 se acepta aqui y es
// responsabilidad del caller haber comprobado los bits validos).
inline bool convertPcm(std::span<const std::byte> in, SampleFormat from, std::span<std::byte> out,
                       SampleFormat to, bool duplicateToStereo) {
    const std::size_t fromBytes = sampleFormatBytes(from);
    const std::size_t toBytes = sampleFormatBytes(to);
    const bool narrowing32to24 = from == SampleFormat::PCM_S32 && to == SampleFormat::PCM_S24;
    if (fromBytes == 0 || toBytes == 0 || !(isLosslessConversion(from, 0, to) || narrowing32to24)) {
        return false;
    }
    const std::size_t samples = in.size() / fromBytes;
    for (std::size_t i = 0; i < samples; ++i) {
        std::byte* dst = out.data() + i * toBytes * (duplicateToStereo ? 2 : 1);
        const std::byte* src = in.data() + i * fromBytes;
        if (toBytes >= fromBytes) {
            std::memset(dst, 0, toBytes - fromBytes);
            std::memcpy(dst + (toBytes - fromBytes), src, fromBytes);
        } else {
            std::memcpy(dst, src + (fromBytes - toBytes),
                        toBytes); // S32 -> S24: se descarta el byte bajo
        }
        if (duplicateToStereo) {
            std::memcpy(dst + toBytes, dst, toBytes);
        }
    }
    return true;
}

} // namespace rodrplay::engine
