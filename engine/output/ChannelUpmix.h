#pragma once

#include <cstddef>
#include <cstring>
#include <span>

namespace rodrplay::engine {

// Mono -> estereo copiando cada muestra a los dos canales, sin tocar su valor
// (ni ganancia ni mezcla): cada canal del dispositivo recibe exactamente las
// muestras de la fuente. Sirve a los backends exclusivos cuyo dispositivo no
// acepta mono (p. ej. DAC o tarjeta solo estereo) sin pasar al modo
// compartido. Agnostico del formato de muestra (S16, S24, F32...): copia
// bytesPerSample bytes por muestra. Tiempo real: no reserva memoria.
// `out` debe tener 2 * in.size() bytes; `in.size()` multiplo de bytesPerSample.
inline void duplicateMonoToStereo(std::span<const std::byte> in, std::span<std::byte> out,
                                  std::size_t bytesPerSample) {
    for (std::size_t offset = 0; offset < in.size(); offset += bytesPerSample) {
        std::byte* dst = out.data() + offset * 2;
        std::memcpy(dst, in.data() + offset, bytesPerSample);
        std::memcpy(dst + bytesPerSample, in.data() + offset, bytesPerSample);
    }
}

} // namespace rodrplay::engine
