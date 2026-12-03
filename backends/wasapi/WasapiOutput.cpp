// INITGUID antes de la PRIMERA inclusion de los headers de COM: define aqui
// mismo los GUID (CLSID_MMDeviceEnumerator, IID_IAudioClient, etc.) que
// DEFINE_GUID normalmente espera encontrar en uuid.lib/libuuid.a. No todas
// las distribuciones de MinGW-w64 traen esos simbolos en libuuid.a (se
// verifico al cross-compilar: no estaban), asi que depender de la lib sola
// es un riesgo de link error silencioso en una maquina Windows distinta.
// Tiene que ir antes de WasapiOutput.h (que a su vez incluye
// audioclient.h/mmdeviceapi.h): el include guard de esos headers hace que
// una segunda inclusion con INITGUID no tenga efecto.
#define INITGUID
#include "backends/wasapi/WasapiOutput.h"
#undef INITGUID

#include <chrono>
#include <cstring>
#include <thread>

#include "engine/format/AudioFormat.h"

namespace rodrplay::backends {

using engine::AudioFormat;
using engine::AudioOutputCapabilities;
using engine::SampleFormat;

namespace {

// CoInitializeEx debe llamarse una vez por hilo del proceso que toque COM.
// open()/close() corren en el hilo de control; write() corre en el hilo de
// audio dedicado de RealtimePipeline, un hilo distinto. Un objeto
// thread_local resuelve ambos casos sin estado manual: se construye (y
// llama CoInitializeEx) la primera vez que ese hilo pasa por aqui, y su
// destructor (CoUninitialize) corre solo al salir el hilo, automatico.
//
// Si el hilo ya tenia COM inicializado en otro modelo de apartamento
// (RPC_E_CHANGED_MODE, por ejemplo si en el futuro la UI de Qt lo inicializa
// en el hilo principal), SUCCEEDED(hr) es false y no se llama CoUninitialize:
// no tomamos posesion de un COM que no inicializamos nosotros.
struct ComThreadGuard {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComThreadGuard() {
        if (SUCCEEDED(hr)) {
            CoUninitialize();
        }
    }
};

void ensureComOnThisThread() {
    thread_local ComThreadGuard guard;
    (void)guard;
}

// Valores fijos y documentados de KSDATAFORMAT_SUBTYPE_PCM/IEEE_FLOAT, en
// vez de los que trae <ksmedia.h>: ese header llega transitivamente via
// <audioclient.h> y ya lo procesa <mmreg.h> (tambien transitivo) con el
// mismo GUID -- activar INITGUID para que cualquiera de los dos quede
// definido de verdad (no solo declarado extern) choca con el otro y da
// "redefinition" al compilar (se encontro exactamente asi al
// cross-compilar). Copiar el valor evita pelear con ese orden de headers.
constexpr GUID kSubtypePcm = {
    0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
constexpr GUID kSubtypeIeeeFloat = {
    0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

bool toWaveFormat(const AudioFormat& fmt, WAVEFORMATEXTENSIBLE& wfx) {
    WORD bitsPerSample;
    GUID subFormat;
    switch (fmt.sampleFormat) {
    case SampleFormat::PCM_S16:
        bitsPerSample = 16;
        subFormat = kSubtypePcm;
        break;
    case SampleFormat::PCM_F32:
        bitsPerSample = 32;
        subFormat = kSubtypeIeeeFloat;
        break;
    default:
        // shortcut: PCM_S24/PCM_S32 y DSD/DoP no estan mapeados todavia.
        // Subir cuando haga falta (Etapa 1+/4).
        return false;
    }

    std::memset(&wfx, 0, sizeof(wfx));
    wfx.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wfx.Format.nChannels = fmt.channels;
    wfx.Format.nSamplesPerSec = fmt.sampleRate;
    wfx.Format.wBitsPerSample = bitsPerSample;
    wfx.Format.nBlockAlign = static_cast<WORD>(fmt.channels * bitsPerSample / 8);
    wfx.Format.nAvgBytesPerSec = wfx.Format.nSamplesPerSec * wfx.Format.nBlockAlign;
    wfx.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wfx.Samples.wValidBitsPerSample = bitsPerSample;
    // Mascara de canales: solo mono/estereo cubiertos por ahora (igual que
    // los fixtures de prueba usados en Etapa 1/2). Canales mayores quedan
    // para cuando haga falta reproducir multicanal.
    wfx.dwChannelMask = fmt.channels == 1   ? SPEAKER_FRONT_CENTER
                        : fmt.channels == 2 ? (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT)
                                            : 0;
    wfx.SubFormat = subFormat;
    return true;
}

SampleFormat fromWaveFormat(const WAVEFORMATEX& wfx) {
    if (wfx.wBitsPerSample == 32) {
        return SampleFormat::PCM_F32;
    }
    return SampleFormat::PCM_S16;
}

} // namespace

WasapiOutput::~WasapiOutput() {
    close();
}

AudioOutputCapabilities WasapiOutput::queryCapabilities() const {
    AudioOutputCapabilities caps;
    caps.supportedFormats = {
        AudioFormat{0, 0, SampleFormat::PCM_S16},
        AudioFormat{0, 0, SampleFormat::PCM_F32},
    };
    caps.supportsExclusiveMode = false; // Etapa 3
    caps.supportsDoP = false;           // Etapa 4
    caps.supportsNativeDSD = false;     // Etapa 4
    return caps;
}

bool WasapiOutput::open(const AudioFormat& fmt, bool /*exclusiveMode*/) {
    ensureComOnThisThread();

    WAVEFORMATEXTENSIBLE wfx;
    if (!toWaveFormat(fmt, wfx)) {
        return false;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                IID_IMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator)))) {
        return false;
    }

    IMMDevice* device = nullptr;
    const HRESULT deviceResult = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    enumerator->Release();
    if (FAILED(deviceResult)) {
        return false;
    }

    const HRESULT activateResult = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                    reinterpret_cast<void**>(&audioClient_));
    device->Release();
    if (FAILED(activateResult)) {
        audioClient_ = nullptr;
        return false;
    }

    // El dispositivo puede no soportar el formato pedido en modo compartido:
    // se intenta tal cual, y si no, se usa el formato de mezcla del motor de
    // audio de Windows (siempre soportado). bit-perfect real es Etapa 3
    // (modo exclusivo); en modo compartido Windows puede resamplear de
    // todas formas, aun si IsFormatSupported devuelve que "soporta" el
    // formato pedido.
    WAVEFORMATEX* closestMatch = nullptr;
    const HRESULT supportResult = audioClient_->IsFormatSupported(
        AUDCLNT_SHAREMODE_SHARED, reinterpret_cast<WAVEFORMATEX*>(&wfx), &closestMatch);

    WAVEFORMATEX* formatToUse = reinterpret_cast<WAVEFORMATEX*>(&wfx);
    WAVEFORMATEX* mixFormat = nullptr;
    if (supportResult != S_OK) {
        if (closestMatch != nullptr) {
            CoTaskMemFree(closestMatch);
        }
        if (FAILED(audioClient_->GetMixFormat(&mixFormat))) {
            audioClient_->Release();
            audioClient_ = nullptr;
            return false;
        }
        formatToUse = mixFormat;
    }

    // Buffer de 200 ms: mismo margen que AlsaOutput, para tolerar un hilo de
    // escritura bloqueante normal sin modo de baja latencia (Etapa 3).
    constexpr REFERENCE_TIME kBufferDuration = 200 * 10'000; // unidades de 100ns
    const HRESULT initResult = audioClient_->Initialize(AUDCLNT_SHAREMODE_SHARED, 0,
                                                        kBufferDuration, 0, formatToUse, nullptr);

    format_.sampleRate = formatToUse->nSamplesPerSec;
    format_.channels = static_cast<std::uint16_t>(formatToUse->nChannels);
    format_.sampleFormat = fromWaveFormat(*formatToUse);
    if (mixFormat != nullptr) {
        CoTaskMemFree(mixFormat);
    }

    if (FAILED(initResult)) {
        audioClient_->Release();
        audioClient_ = nullptr;
        return false;
    }

    if (FAILED(audioClient_->GetBufferSize(&bufferFrameCount_))) {
        audioClient_->Release();
        audioClient_ = nullptr;
        return false;
    }

    if (FAILED(audioClient_->GetService(__uuidof(IAudioRenderClient),
                                        reinterpret_cast<void**>(&renderClient_)))) {
        audioClient_->Release();
        audioClient_ = nullptr;
        return false;
    }

    if (FAILED(audioClient_->Start())) {
        renderClient_->Release();
        renderClient_ = nullptr;
        audioClient_->Release();
        audioClient_ = nullptr;
        return false;
    }
    return true;
}

std::size_t WasapiOutput::write(std::span<const std::byte> frames) {
    if (audioClient_ == nullptr || renderClient_ == nullptr) {
        return 0;
    }
    const std::size_t bytesPerFrame =
        engine::sampleFormatBytes(format_.sampleFormat) * format_.channels;
    if (bytesPerFrame == 0) {
        return 0;
    }
    ensureComOnThisThread();

    // WASAPI en modo "push" (sin evento de callback, Etapa 3) no bloquea
    // como AAudio/ALSA: hay que consultar cuanto espacio libre tiene el
    // buffer del motor y esperar si esta lleno. 100 ms de margen, igual que
    // el timeout de AAudioOutput.
    UINT32 padding = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    while (true) {
        if (FAILED(audioClient_->GetCurrentPadding(&padding))) {
            return 0;
        }
        if (bufferFrameCount_ > padding) {
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return 0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const UINT32 framesAvailable = bufferFrameCount_ - padding;
    const UINT32 framesRequested = static_cast<UINT32>(frames.size() / bytesPerFrame);
    const UINT32 framesToWrite =
        framesRequested < framesAvailable ? framesRequested : framesAvailable;

    BYTE* data = nullptr;
    if (FAILED(renderClient_->GetBuffer(framesToWrite, &data))) {
        return 0;
    }
    std::memcpy(data, frames.data(), static_cast<std::size_t>(framesToWrite) * bytesPerFrame);
    if (FAILED(renderClient_->ReleaseBuffer(framesToWrite, 0))) {
        return 0;
    }
    return static_cast<std::size_t>(framesToWrite) * bytesPerFrame;
}

AudioFormat WasapiOutput::format() const {
    return format_;
}

void WasapiOutput::close() {
    if (audioClient_ != nullptr) {
        audioClient_->Stop();
    }
    if (renderClient_ != nullptr) {
        renderClient_->Release();
        renderClient_ = nullptr;
    }
    if (audioClient_ != nullptr) {
        audioClient_->Release();
        audioClient_ = nullptr;
    }
}

} // namespace rodrplay::backends
