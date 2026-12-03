# Etapa 2b — Windows (WASAPI compartido)

- Estado: en curso (código escrito, sin probar en máquina real)
- Fecha de inicio: 2026-12-03
- Fecha de cierre:

## Objetivo

Tener `WasapiOutput` (modo compartido, igual de MVP que `AlsaOutput`/`AAudioOutput`) escrito y verificado hasta donde se puede sin una máquina Windows, para que probarlo de verdad sea lo único que falte cuando haya dónde hacerlo.

## Alcance

- `AudioOutput` concreto con WASAPI (`backends/wasapi/`), modo compartido, escritura por sondeo (sin callback por evento — eso es Etapa 3).
- CMake: `backends/wasapi` wireado en el `CMakeLists.txt` raíz bajo `CMAKE_SYSTEM_NAME STREQUAL "Windows"`.
- Verificación de compilación por cross-compilación con MinGW-w64 (`g++-mingw-w64-x86-64`, instalado para esto), **sin probar audio real**.

## Fuera de alcance (backlog)

- **Confirmar audio real en Windows:** el dueño del proyecto no tiene máquina/VM Windows todavía. Es lo único que falta para cerrar esta etapa.
- **Arnés de integración (`play_file_wasapi`) y build completo para Windows:** bloqueado por un problema previo y separado, ver "Gap encontrado" abajo.
- Modo exclusivo/bit-perfect WASAPI, detección de DAC — Etapa 3.
- Adaptación visual nativa por sistema — Etapa 8 (sin cambios aquí).

## Riesgos previstos y cómo se resolvieron

Sin hardware para probar, se verificó todo lo que se pudo por cross-compilación real (no solo lectura de código) y se encontraron y arreglaron 3 errores reales en el camino:

1. **Hilos y COM.** `open()`/`close()` corren en el hilo de control; `write()` corre en el hilo de audio dedicado de `RealtimePipeline` (hilo distinto). COM necesita `CoInitializeEx` una vez por hilo. Resuelto con un `ComThreadGuard` `thread_local`: se inicializa solo una vez por hilo (el primer `open()` o `write()` que pase por ahí) y se desinicializa automáticamente al salir el hilo (RAII), sin estado manual que sincronizar entre hilos.
2. **Símbolos de GUID no resueltos al enlazar.** `CLSID_MMDeviceEnumerator`, `IID_IAudioClient`, etc. normalmente vienen de `uuid.lib`/`libuuid.a`, pero el `libuuid.a` de este MinGW-w64 no los trae (se confirmó al enlazar: `undefined reference`). Arreglado definiéndolos en el propio `.cpp` con `#define INITGUID` **antes** de la primera inclusión de `audioclient.h`/`mmdeviceapi.h` (una segunda inclusión con `INITGUID` no sirve: el include guard ya los dejó solo declarados).
3. **Redefinición de `KSDATAFORMAT_SUBTYPE_PCM`/`_IEEE_FLOAT`.** Intentar la misma solución de `INITGUID` para estos dos GUID chocaba: `audioclient.h` arrastra tanto `<mmreg.h>` como `<ks.h>`/`<ksmedia.h>`, y ambos definen el mismo GUID — con `INITGUID` activo, los dos quedan con definición real y el compilador marca "redefinition". Arreglado copiando el valor fijo y documentado de esos dos GUID como constantes locales (`kSubtypePcm`, `kSubtypeIeeeFloat`), sin depender de esos headers para esto.
4. **Negociación de formato en modo compartido.** Si el dispositivo no soporta el formato pedido (`IsFormatSupported` != `S_OK`), se cae a `GetMixFormat()` (siempre soportado) y se reporta el formato negociado real, igual que `AlsaOutput`/`AAudioOutput`.
5. **Sin callback por evento (Etapa 3), hay que sondear.** `write()` consulta `GetCurrentPadding` y espera (hasta 100 ms, igual que el timeout de `AAudioOutput`) a que haya espacio, en vez de bloquear nativamente como ALSA/AAudio.

Verificado con el cross-compilador real (`x86_64-w64-mingw32-g++ -std=c++20 -Wall -Wextra`): compila sin warnings y enlaza (`-lole32`) un programa mínimo que instancia `WasapiOutput`. clang-tidy no se pudo correr contra el target de MinGW (clang no resuelve los headers de C++ de este MinGW sin configuración adicional de sysroot) — queda pendiente, no es específico de este código.

## Riesgos que siguen sin probar (necesitan máquina real)

- `RPC_E_CHANGED_MODE` (COM ya inicializado en otro modelo de apartamento en ese hilo): el código lo tolera sin tomar posesión del COM existente, pero no hay forma de ejercitar esa rama sin un escenario real que lo dispare.
- Comportamiento real de cada driver/dispositivo ante el modo compartido (algunos tienen particularidades no documentadas).
- Máscara de canales (`dwChannelMask`) solo cubre mono y estéreo.
- El hilo de audio nunca llama `CoUninitialize` explícito (se apoya en la limpieza de COM al salir el hilo) — intencional, ver comentario en el código.

## Gap encontrado (no es de WASAPI, es de todo el proyecto para Windows)

Se intentó configurar y compilar el proyecto completo cruzado a Windows (no solo el backend) para verificar la integración real. `engine/CMakeLists.txt` busca FFmpeg con `pkg-config` para cualquier plataforma que no sea Android — al cross-compilar, `pkg-config` encontró silenciosamente el FFmpeg de Linux del host (ABI equivocada) en vez de fallar, y la build se rompió más adelante por headers de glibc filtrándose en la compilación con MinGW. Esto es anterior a esta etapa y no es un problema de `WasapiOutput`: antes de poder compilar el proyecto completo para Windows (con o sin máquina real) hace falta una provisión de FFmpeg para Windows, equivalente a `tools/build-ffmpeg-android.sh` pero para este sistema. Queda en el backlog, bloqueando el arnés de integración de esta etapa.

## Criterio de salida

- [x] `WasapiOutput` (`backends/wasapi/`) compila y enlaza por cross-compilación con MinGW-w64, sin warnings (`-Wall -Wextra`).
- [ ] Audio real confirmado en una máquina/VM Windows — pendiente de hardware.
- [ ] FFmpeg para Windows resuelto, para poder compilar y correr un arnés de integración real — pendiente, ver "Gap encontrado".

## Notas

Las herramientas de cross-compilación (`g++-mingw-w64-x86-64`) se instalaron solo para verificar este código; no son parte del flujo de build real del proyecto (que en Windows real sería MSVC + Qt, no MinGW desde Linux).
