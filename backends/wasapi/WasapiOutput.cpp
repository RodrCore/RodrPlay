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
// Tambien dentro de INITGUID: PKEY_Device_FriendlyName debe quedar definida
// aqui, no solo declarada extern (mismo motivo que arriba).
#include <functiondiscoverykeys_devpkey.h>
#undef INITGUID

#include <avrt.h>

#include <algorithm>
#include <cstring>

#include "engine/format/AudioFormat.h"
#include "engine/output/RateCandidates.h"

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

// MMCSS "Pro Audio": el planificador de Windows trata al hilo de audio como
// de baja latencia (sin esto, un hilo normal llegaba tarde a buffers de
// ~10 ms en la VM de pruebas). Se pide en la primera write() del hilo y se
// revierte al salir ese hilo (RealtimePipeline crea uno nuevo en cada
// start(): reanudar o hacer seek lo repite). shortcut: AvSetMmThreadCharacteristics corre en el
// primer write() del hilo de audio (puede asignar una vez); lo correcto es
// pedirlo al arrancar el hilo, pero RealtimePipeline no da hook para eso.
// Si falla (handle 0), el audio sigue con prioridad normal.
struct MmcssGuard {
    HANDLE handle = nullptr;
    MmcssGuard() {
        DWORD taskIndex = 0;
        handle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
    }
    ~MmcssGuard() {
        if (handle != nullptr) {
            AvRevertMmThreadCharacteristics(handle);
        }
    }
};

void ensureMmcssOnThisThread() {
    thread_local MmcssGuard guard;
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

} // namespace


namespace {

constexpr REFERENCE_TIME kSharedBufferDuration = 200 * 10'000; // 200 ms, unidades de 100ns
constexpr DWORD kEventTimeoutMs = 1000;
constexpr REFERENCE_TIME kPreferredExclusivePeriod = 50 * 10'000; // 50 ms

std::string wideToUtf8(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) {
        return {};
    }
    std::string out(static_cast<std::size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    return out;
}

IMMDeviceEnumerator* createEnumerator() {
    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                IID_IMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator)))) {
        return nullptr;
    }
    return enumerator;
}

} // namespace

std::vector<WasapiDeviceInfo> listWasapiPlaybackDevices() {
    ensureComOnThisThread();
    std::vector<WasapiDeviceInfo> result;

    IMMDeviceEnumerator* enumerator = createEnumerator();
    if (enumerator == nullptr) {
        return result;
    }
    IMMDeviceCollection* collection = nullptr;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection))) {
        UINT count = 0;
        collection->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* device = nullptr;
            if (FAILED(collection->Item(i, &device))) {
                continue;
            }
            WasapiDeviceInfo info;
            LPWSTR id = nullptr;
            if (SUCCEEDED(device->GetId(&id))) {
                info.id = id;
                CoTaskMemFree(id);
            }
            IPropertyStore* props = nullptr;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &props))) {
                PROPVARIANT name;
                PropVariantInit(&name);
                if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &name)) &&
                    name.vt == VT_LPWSTR) {
                    info.name = wideToUtf8(name.pwszVal);
                }
                PropVariantClear(&name);
                props->Release();
            }
            device->Release();
            if (!info.id.empty()) {
                result.push_back(std::move(info));
            }
        }
        collection->Release();
    }
    enumerator->Release();
    return result;
}

WasapiOutput::~WasapiOutput() {
    close();
}

AudioOutputCapabilities WasapiOutput::queryCapabilities() const {
    AudioOutputCapabilities caps;
    caps.supportedFormats = {
        AudioFormat{0, 0, SampleFormat::PCM_S16},
        AudioFormat{0, 0, SampleFormat::PCM_F32},
    };
    caps.supportsExclusiveMode = true;
    caps.supportsDoP = false;       // Etapa 4
    caps.supportsNativeDSD = false; // Etapa 4
    return caps;
}

void WasapiOutput::selectDevice(std::wstring endpointId) {
    selectedDevice_ = std::move(endpointId);
}

// Devuelve un IAudioClient nuevo (el caller lo libera): el dispositivo
// seleccionado, o la salida por defecto si no hay seleccion (solo modo
// compartido llega aqui sin seleccion).
IAudioClient* WasapiOutput::activateClient() const {
    IMMDeviceEnumerator* enumerator = createEnumerator();
    if (enumerator == nullptr) {
        return nullptr;
    }
    IMMDevice* device = nullptr;
    const HRESULT deviceResult =
        selectedDevice_ ? enumerator->GetDevice(selectedDevice_->c_str(), &device)
                        : enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    enumerator->Release();
    if (FAILED(deviceResult)) {
        return nullptr;
    }
    IAudioClient* client = nullptr;
    const HRESULT activateResult = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                    reinterpret_cast<void**>(&client));
    device->Release();
    return FAILED(activateResult) ? nullptr : client;
}

std::optional<unsigned> WasapiOutput::negotiateExclusiveRate(const AudioFormat& fmt) const {
    if (!selectedDevice_) {
        return std::nullopt;
    }
    ensureComOnThisThread();

    WAVEFORMATEXTENSIBLE wfx;
    if (!toWaveFormat(fmt, wfx)) {
        return std::nullopt;
    }
    IAudioClient* client = activateClient();
    if (client == nullptr) {
        return std::nullopt;
    }

    const auto isSupported = [&](unsigned rate) {
        WAVEFORMATEXTENSIBLE probe = wfx;
        probe.Format.nSamplesPerSec = rate;
        probe.Format.nAvgBytesPerSec = rate * probe.Format.nBlockAlign;
        // En modo exclusivo ppClosestMatch debe ser nullptr: solo S_OK/error.
        return client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE,
                                         reinterpret_cast<WAVEFORMATEX*>(&probe), nullptr) == S_OK;
    };

    std::optional<unsigned> picked;
    if (!isSupported(fmt.sampleRate)) {
        picked = engine::pickNativeRate(fmt.sampleRate, isSupported);
    }
    client->Release();
    return picked; // nullopt: ya nativo, o ninguna tasa candidata sirve
}

bool WasapiOutput::open(const AudioFormat& fmt, bool exclusiveMode) {
    ensureComOnThisThread();
    close();
    format_ = fmt;
    exclusive_ = exclusiveMode;
    lateBuffers_.store(0, std::memory_order_relaxed);
    const bool ok = exclusiveMode ? openExclusive(fmt) : openShared(fmt);
    if (!ok) {
        releaseAll();
        exclusive_ = false;
    }
    return ok;
}

bool WasapiOutput::openShared(const AudioFormat& fmt) {
    WAVEFORMATEXTENSIBLE wfx;
    if (!toWaveFormat(fmt, wfx)) {
        return false;
    }
    audioClient_ = activateClient();
    if (audioClient_ == nullptr) {
        return false;
    }

    // El motor de audio de Windows casi nunca mezcla nativamente en el
    // formato que pide un decoder (mono, 16 bits, 44.1 kHz): su "mix format"
    // suele ser estereo/float32 a otra frecuencia. AUDCLNT_STREAMFLAGS_
    // AUTOCONVERTPCM le pide al propio motor que inserte su conversor interno
    // en vez de que este codigo reinterprete los bytes del decoder en el
    // formato equivocado (sonaba a silencio/ruido: se detecto reproduciendo
    // de verdad en una maquina Windows, no solo compilando). Ningun backend
    // resamplea en modo compartido, el sistema lo hace.
    // EVENTCALLBACK: write() espera el evento del motor en vez de dormir 1 ms.
    constexpr DWORD kStreamFlags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                   AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY |
                                   AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    if (FAILED(audioClient_->Initialize(AUDCLNT_SHAREMODE_SHARED, kStreamFlags, kSharedBufferDuration, 0,
                                        reinterpret_cast<WAVEFORMATEX*>(&wfx), nullptr))) {
        return false;
    }
    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (event_ == nullptr || FAILED(audioClient_->SetEventHandle(event_)) ||
        FAILED(audioClient_->GetBufferSize(&bufferFrameCount_)) ||
        FAILED(audioClient_->GetService(__uuidof(IAudioRenderClient),
                                        reinterpret_cast<void**>(&renderClient_)))) {
        return false;
    }
    return SUCCEEDED(audioClient_->Start());
}

bool WasapiOutput::openExclusive(const AudioFormat& fmt) {
    // Sin dispositivo elegido no hay salida exclusiva "por defecto": ver
    // selectDevice().
    if (!selectedDevice_) {
        return false;
    }
    WAVEFORMATEXTENSIBLE wfx;
    if (!toWaveFormat(fmt, wfx)) {
        return false;
    }
    audioClient_ = activateClient();
    if (audioClient_ == nullptr) {
        return false;
    }
    // Formato exacto o nada: sin AUTOCONVERTPCM, ni conversion ni mezcla de
    // Windows (eso es lo que hace bit-perfect al modo exclusivo).
    if (audioClient_->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE,
                                        reinterpret_cast<WAVEFORMATEX*>(&wfx), nullptr) != S_OK) {
        return false;
    }

    REFERENCE_TIME defaultPeriod = 0;
    REFERENCE_TIME minPeriod = 0;
    if (FAILED(audioClient_->GetDevicePeriod(&defaultPeriod, &minPeriod))) {
        return false;
    }

    // Exclusivo con evento exige periodicidad == duracion. El periodo por
    // defecto del driver (~10 ms) es demasiado justo para un hilo de
    // prioridad normal: probado en la VM, 3-5 buffers tarde (cortes
    // audibles) por cada 3 s de audio. Se prefiere kPreferredExclusivePeriod
    // (reproduccion de musica, no necesita baja latencia) y se cae al
    // periodo por defecto si el driver no lo acepta.
    const REFERENCE_TIME candidates[] = {std::max(kPreferredExclusivePeriod, defaultPeriod), defaultPeriod};
    HRESULT hr = E_FAIL;
    for (const REFERENCE_TIME candidate : candidates) {
        REFERENCE_TIME period = candidate;
        hr = audioClient_->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                      period, period, reinterpret_cast<WAVEFORMATEX*>(&wfx), nullptr);
        if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
            // El driver exige un buffer alineado: el cliente ya no sirve tras
            // el fallo, hay que pedir el tamano alineado, recrearlo y
            // reintentar.
            UINT32 alignedFrames = 0;
            audioClient_->GetBufferSize(&alignedFrames);
            audioClient_->Release();
            audioClient_ = activateClient();
            if (audioClient_ == nullptr || alignedFrames == 0) {
                return false;
            }
            period = static_cast<REFERENCE_TIME>(10'000'000.0 * alignedFrames / fmt.sampleRate + 0.5);
            hr = audioClient_->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                          period, period, reinterpret_cast<WAVEFORMATEX*>(&wfx), nullptr);
        }
        if (SUCCEEDED(hr)) {
            break;
        }
        // Un Initialize fallido deja el cliente inservible: uno nuevo para el siguiente intento.
        audioClient_->Release();
        audioClient_ = activateClient();
        if (audioClient_ == nullptr) {
            return false;
        }
    }
    if (FAILED(hr)) {
        return false;
    }

    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (event_ == nullptr || FAILED(audioClient_->SetEventHandle(event_)) ||
        FAILED(audioClient_->GetBufferSize(&bufferFrameCount_)) ||
        FAILED(audioClient_->GetService(__uuidof(IAudioRenderClient),
                                        reinterpret_cast<void**>(&renderClient_)))) {
        return false;
    }

    const std::size_t bytesPerFrame = engine::sampleFormatBytes(fmt.sampleFormat) * fmt.channels;
    staging_.assign(static_cast<std::size_t>(bufferFrameCount_) * bytesPerFrame, std::byte{0});
    stagedBytes_ = 0;

    // Start() se difiere a la primera write() (startStream): el stream
    // exclusivo solo corre mientras hay audio que dar (ver flush()).
    return true;
}

// Exclusivo: el motor pide el buffer lleno antes de Start(); se llena con
// silencio. Corre en la primera write() tras open() o flush(), sin reservar
// memoria (solo dos llamadas COM).
bool WasapiOutput::startStream() {
    BYTE* data = nullptr;
    if (FAILED(renderClient_->GetBuffer(bufferFrameCount_, &data)) ||
        FAILED(renderClient_->ReleaseBuffer(bufferFrameCount_, AUDCLNT_BUFFERFLAGS_SILENT))) {
        return false;
    }
    started_ = SUCCEEDED(audioClient_->Start());
    return started_;
}

std::size_t WasapiOutput::write(std::span<const std::byte> frames) {
    if (audioClient_ == nullptr || renderClient_ == nullptr) {
        return 0;
    }
    ensureComOnThisThread();
    ensureMmcssOnThisThread();
    return exclusive_ ? writeExclusive(frames) : writeShared(frames);
}

std::size_t WasapiOutput::writeShared(std::span<const std::byte> frames) {
    const std::size_t bytesPerFrame =
        engine::sampleFormatBytes(format_.sampleFormat) * format_.channels;
    if (bytesPerFrame == 0) {
        return 0;
    }

    // Modo "push": se consulta cuanto espacio libre tiene el buffer del
    // motor y, si esta lleno, se espera el evento del motor (no un sleep).
    UINT32 padding = 0;
    while (true) {
        if (FAILED(audioClient_->GetCurrentPadding(&padding))) {
            return 0;
        }
        if (bufferFrameCount_ > padding) {
            break;
        }
        if (WaitForSingleObject(static_cast<HANDLE>(event_), 100) != WAIT_OBJECT_0) {
            return 0;
        }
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

std::size_t WasapiOutput::writeExclusive(std::span<const std::byte> frames) {
    if (!started_ && !startStream()) {
        return 0;
    }
    std::size_t consumed = 0;
    while (consumed < frames.size()) {
        const std::size_t n = std::min(frames.size() - consumed, staging_.size() - stagedBytes_);
        std::memcpy(staging_.data() + stagedBytes_, frames.data() + consumed, n);
        stagedBytes_ += n;
        consumed += n;
        if (stagedBytes_ < staging_.size()) {
            break;
        }

        // Buffer completo: esperar el evento del motor y entregarlo entero.
        // Si el evento ya esta senalado, llegamos tarde (posible corte).
        // Si falla, este tramo sigue en staging_ pero no se cuenta como
        // consumido, asi que el caller lo reintenta.
        if (WaitForSingleObject(static_cast<HANDLE>(event_), 0) == WAIT_OBJECT_0) {
            lateBuffers_.fetch_add(1, std::memory_order_relaxed);
        } else if (WaitForSingleObject(static_cast<HANDLE>(event_), kEventTimeoutMs) != WAIT_OBJECT_0) {
            stagedBytes_ -= n;
            return consumed - n;
        }
        BYTE* data = nullptr;
        if (FAILED(renderClient_->GetBuffer(bufferFrameCount_, &data))) {
            stagedBytes_ -= n;
            return consumed - n;
        }
        std::memcpy(data, staging_.data(), staging_.size());
        renderClient_->ReleaseBuffer(bufferFrameCount_, 0);
        stagedBytes_ = 0;
    }
    return consumed;
}

AudioFormat WasapiOutput::format() const {
    return format_;
}

void WasapiOutput::releaseAll() {
    if (renderClient_ != nullptr) {
        renderClient_->Release();
        renderClient_ = nullptr;
    }
    if (audioClient_ != nullptr) {
        audioClient_->Release();
        audioClient_ = nullptr;
    }
    if (event_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(event_));
        event_ = nullptr;
    }
    staging_.clear();
    started_ = false;
    stagedBytes_ = 0;
}

// Corre en el hilo de control (open/close/flush), nunca en el de audio:
// bloquea hasta ~3 periodos.
void WasapiOutput::drain() {
    if (renderClient_ == nullptr) {
        return;
    }
    if (exclusive_) {
        // El driver exclusivo cicla sus buffers mientras el stream corre: si
        // nadie los alimenta (pausa, seek, fin de pista) repite el ultimo
        // audio (zumbido; verificado en la VM). Se entrega la cola parcial
        // rellena con silencio, se espera a que suene y se detiene y vacia el
        // stream; la siguiente write() lo vuelve a arrancar. staging_ queda
        // vacio (sin datos viejos que se mezclen tras un seek).
        if (!started_) {
            return;
        }
        if (WaitForSingleObject(static_cast<HANDLE>(event_), kEventTimeoutMs) == WAIT_OBJECT_0) {
            std::memset(staging_.data() + stagedBytes_, 0, staging_.size() - stagedBytes_);
            BYTE* data = nullptr;
            if (SUCCEEDED(renderClient_->GetBuffer(bufferFrameCount_, &data))) {
                std::memcpy(data, staging_.data(), staging_.size());
                renderClient_->ReleaseBuffer(bufferFrameCount_, 0);
                // Dos eventos: el buffer de cola empieza y termina de sonar.
                for (int i = 0; i < 2; ++i) {
                    WaitForSingleObject(static_cast<HANDLE>(event_), kEventTimeoutMs);
                }
            }
        }
        audioClient_->Stop();
        audioClient_->Reset();
        started_ = false;
        stagedBytes_ = 0;
    } else {
        // Compartido: esperar a que el motor vacie el buffer (maximo su
        // duracion total); Stop() inmediato cortaba hasta 200 ms del final.
        // El motor de Windows rellena con silencio, no repite.
        UINT32 padding = 0;
        for (int waited = 0; waited < 200 && SUCCEEDED(audioClient_->GetCurrentPadding(&padding)) && padding > 0;
             waited += 5) {
            Sleep(5);
        }
    }
}

void WasapiOutput::flush() {
    if (audioClient_ != nullptr) {
        ensureComOnThisThread();
        drain();
    }
}

void WasapiOutput::close() {
    if (audioClient_ != nullptr) {
        ensureComOnThisThread();
        drain();
        audioClient_->Stop();
    }
    releaseAll();
}

} // namespace rodrplay::backends
