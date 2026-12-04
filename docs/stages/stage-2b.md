# Etapa 2b — Windows (WASAPI compartido)

- Estado: cerrada
- Fecha de inicio: 2026-12-03
- Fecha de cierre: 2026-12-04

## Objetivo

Tener `WasapiOutput` (modo compartido, igual de MVP que `AlsaOutput`/`AAudioOutput`) reproduciendo audio real en Windows.

## Alcance

- `AudioOutput` concreto con WASAPI (`backends/wasapi/`), modo compartido, escritura por sondeo (sin callback por evento — eso es Etapa 3).
- CMake: `backends/wasapi` y el arnés de integración (`play_file_wasapi`) wireados en el `CMakeLists.txt` raíz bajo `CMAKE_SYSTEM_NAME STREQUAL "Windows"`.
- FFmpeg para Windows: `tools/fetch-ffmpeg-windows.ps1`, resuelve el gap que había bloqueado compilar el proyecto completo (no solo el backend) para esta plataforma.
- Probado en una VM Windows 11 real (VirtualBox) que el dueño del proyecto instaló para esto: toolchain nativo (MinGW-w64/GCC, CMake, Ninja, Git, todo vía `winget`), build nativo (no cross-compilado), y audio real confirmado al oído por el dueño del proyecto para los 4 formatos (WAV, MP3, FLAC, AAC/M4A).

## Fuera de alcance (backlog)

- **Windows real sin máquina/VM:** ya resuelto, ver arriba.
- Modo exclusivo/bit-perfect WASAPI, detección de DAC — Etapa 3.
- Adaptación visual nativa por sistema — Etapa 8 (sin cambios aquí).

## Riesgos previstos y cómo se resolvieron (verificados por cross-compilación, antes de tener la VM)

1. **Hilos y COM.** `open()`/`close()` corren en el hilo de control; `write()` corre en el hilo de audio dedicado de `RealtimePipeline` (hilo distinto). COM necesita `CoInitializeEx` una vez por hilo. Resuelto con un `ComThreadGuard` `thread_local`: se inicializa solo una vez por hilo y se desinicializa automáticamente al salir el hilo (RAII), sin estado manual que sincronizar entre hilos.
2. **Símbolos de GUID no resueltos al enlazar.** `CLSID_MMDeviceEnumerator`, `IID_IAudioClient`, etc. normalmente vienen de `uuid.lib`/`libuuid.a`, pero el `libuuid.a` de este MinGW-w64 no los trae (se confirmó al enlazar: `undefined reference`). Arreglado definiéndolos en el propio `.cpp` con `#define INITGUID` **antes** de la primera inclusión de `audioclient.h`/`mmdeviceapi.h`.
3. **Redefinición de `KSDATAFORMAT_SUBTYPE_PCM`/`_IEEE_FLOAT`.** `audioclient.h` arrastra tanto `<mmreg.h>` como `<ks.h>`/`<ksmedia.h>`, y ambos definen el mismo GUID — con `INITGUID` activo, los dos quedan con definición real y el compilador marca "redefinition". Arreglado copiando el valor fijo y documentado de esos dos GUID como constantes locales (`kSubtypePcm`, `kSubtypeIeeeFloat`).
4. **Sin callback por evento (Etapa 3), hay que sondear.** `write()` consulta `GetCurrentPadding` y espera (hasta 100 ms, igual que el timeout de `AAudioOutput`) a que haya espacio, en vez de bloquear nativamente como ALSA/AAudio.

## Bug real encontrado solo al probar audio de verdad (no se veía compilando ni cross-compilando)

El primer intento de reproducción en la VM corría sin errores ("reproduccion terminada") pero **no se escuchaba nada**. La causa: el motor de audio compartido de Windows casi nunca acepta directamente el formato nativo del decoder (mono, 16 bits, 44.1 kHz) — `IsFormatSupported` devolvía `S_FALSE`, y el código original caía a `GetMixFormat()` (estéreo, float32), pero seguía escribiendo los bytes crudos del decoder sin convertir. El resultado era bytes mono/16-bit reinterpretados como estéreo/float32: ruido o silencio, no el tono real.

**Diagnóstico:** se agregó un `fprintf(stderr, ...)` temporal en `WasapiOutput::open()` que confirmó exactamente esto (`IsFormatSupported hr=0x00000001`, formato final `2 ch, 32 bits (mix format)` para una fuente mono/16-bit). Se quitó una vez confirmada la causa.

**Arreglo:** usar `AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY` al llamar `Initialize`, pasando el formato nativo del decoder tal cual (no el mix format). Esa flag le pide al propio motor de Windows que inserte su conversor interno — exactamente el mismo modelo que ALSA (dmix) y AAudio (modo compartido): ningún backend resamplea por su cuenta, el sistema lo hace. `format_` queda igual al formato pedido, así que los bytes que `write()` entrega siempre coinciden con lo que WASAPI espera.

Confirmado al oído por el dueño del proyecto, los 4 formatos, dos veces (2026-12-04): "Sí, ahora sí se escucha bien" / "Sí, los cuatro se escucharon bien".

## Riesgos que siguen sin probar

- `RPC_E_CHANGED_MODE` (COM ya inicializado en otro modelo de apartamento en ese hilo): el código lo tolera sin tomar posesión del COM existente, pero no hay forma de ejercitar esa rama sin un escenario real que lo dispare.
- Comportamiento real de cada driver/dispositivo ante el modo compartido con `AUTOCONVERTPCM` (algunos tienen particularidades no documentadas).
- Máscara de canales (`dwChannelMask`) solo cubre mono y estéreo.
- El hilo de audio nunca llama `CoUninitialize` explícito (se apoya en la limpieza de COM al salir el hilo) — intencional, ver comentario en el código.

## Gap de FFmpeg para Windows (resuelto en esta etapa)

El proyecto no tenía forma de compilar el motor completo para Windows: `engine/CMakeLists.txt` buscaba FFmpeg con `pkg-config`, que no existe como tal en Windows (y al cross-compilar desde Linux, encontraba silenciosamente el FFmpeg del host con la ABI equivocada). Resuelto con:

- `tools/fetch-ffmpeg-windows.ps1`: descarga el build LGPL-shared de [BtbN/FFmpeg-Builds](https://github.com/BtbN/FFmpeg-Builds) (sin codecs GPL) a `build-ffmpeg-windows/win64`, análogo en espíritu a `tools/build-ffmpeg-android.sh` pero descargando un binario ya compilado en vez de compilar desde fuente. Registrado en `docs/licenses/ffmpeg.md`.
- `engine/CMakeLists.txt` gana una rama `elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")` que enlaza contra los `.dll.a` (import libraries de MinGW-w64, no las `.lib` de MSVC) de esa carpeta.
- Verificado de punta a punta en la VM: el script falla primero por la política de ejecución de PowerShell por defecto (`powershell -File ...` → "running scripts is disabled"), así que hay que invocarlo con `powershell -ExecutionPolicy Bypass -File tools\fetch-ffmpeg-windows.ps1` (no es un bug del script, es el default de Windows en una instalación nueva). Con eso, descarga, extrae y deja todo listo; se confirmó recompilando y pasando los 4 formatos de nuevo después de correrlo.

## Criterio de salida

- [x] `WasapiOutput` (`backends/wasapi/`) compila nativamente en Windows (MinGW-w64/GCC) y enlaza.
- [x] Audio real confirmado en una máquina/VM Windows — WAV, MP3, FLAC y AAC/M4A, confirmado al oído por el dueño del proyecto.
- [x] FFmpeg para Windows resuelto (`tools/fetch-ffmpeg-windows.ps1`), el proyecto completo compila y corre en Windows, no solo este backend.

## Notas

El toolchain usado en la VM (Git, CMake, Ninja, WinLibs MinGW-w64, todo instalado con `winget`) no es necesariamente el que se use en una build de producción real (que en Windows normalmente sería MSVC + Qt), pero es un toolchain nativo real, no una simulación: sirvió para encontrar y corregir el bug de `AUTOCONVERTPCM`, que ningún cross-compile desde Linux podía haber detectado.
