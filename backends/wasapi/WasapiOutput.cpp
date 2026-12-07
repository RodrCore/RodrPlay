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
#include <devicetopology.h>
#include <functiondiscoverykeys_devpkey.h>
#undef INITGUID

#include <avrt.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "engine/format/AudioFormat.h"
#include "engine/output/ChannelUpmix.h"
#include "engine/output/RateCandidates.h"
#include "engine/output/SampleConvert.h"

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
// ~10 ms en la VM de pruebas). Se pide en onAudioThreadStart(), al arrancar
// el hilo de audio y antes de su bucle de tiempo real, y se revierte al salir
// ese hilo (RealtimePipeline crea uno nuevo en cada start()). Si falla
// (handle 0), el audio sigue con prioridad normal.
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
    WORD validBits;
    GUID subFormat;
    switch (fmt.sampleFormat) {
    case SampleFormat::PCM_S16:
        bitsPerSample = validBits = 16;
        subFormat = kSubtypePcm;
        break;
    case SampleFormat::PCM_S24: // empaquetado en 3 bytes
        bitsPerSample = validBits = 24;
        subFormat = kSubtypePcm;
        break;
    case SampleFormat::PCM_S32: // bits utiles justificados a la izquierda (0 = los 32)
        bitsPerSample = 32;
        validBits = fmt.validBits != 0 ? fmt.validBits : 32;
        subFormat = kSubtypePcm;
        break;
    case SampleFormat::PCM_F32:
        bitsPerSample = validBits = 32;
        subFormat = kSubtypeIeeeFloat;
        break;
    default:
        // shortcut: DSD/DoP no esta mapeado todavia (Etapa 4).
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
    wfx.Samples.wValidBitsPerSample = validBits;
    // Mascara de canales: solo mono/estereo cubiertos por ahora (igual que
    // los fixtures de prueba usados en Etapa 1/2). Canales mayores quedan
    // para cuando haga falta reproducir multicanal.
    wfx.dwChannelMask = fmt.channels == 1   ? SPEAKER_FRONT_CENTER
                        : fmt.channels == 2 ? (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT)
                                            : 0;
    wfx.SubFormat = subFormat;
    return true;
}

// Formato con el que se abre el dispositivo en exclusivo para la fuente
// `fmt`: el propio formato si el dispositivo lo acepta exacto; si es mono y
// el dispositivo solo acepta estereo (lo comun en DAC y tarjetas), el mismo
// formato en estereo con cada muestra duplicada a los dos canales
// (ChannelUpmix.h): mismas muestras en cada canal, sin ganancia ni mezcla.
//
// El contenedor tambien puede ensancharse sin perder bits (DAC que no abre a
// 16: 16 -> 24/32; 24 en 32 o al reves): las muestras estan justificadas a la
// izquierda, asi que ensanchar es anadir bytes bajos a cero (SampleConvert.h).
// Se prefiere ensanchar a duplicar mono: lo primero sigue siendo bit-perfect.
struct ExclusiveLayout {
    WAVEFORMATEXTENSIBLE wfx;
    bool upmixMono = false;
    SampleFormat deviceFormat = SampleFormat::PCM_S16; // contenedor con el que se abre el dispositivo
};

struct Container {
    SampleFormat format;
    std::uint8_t validBits;
};

// Contenedores sin perdida para `fmt`, del exacto a los mas anchos. Devuelve cuantos.
std::size_t losslessContainers(const AudioFormat& fmt, Container (&out)[4]) {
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
        break; // F32 (y lo no mapeado): solo el formato exacto
    }
    return n;
}

// `onlyContainer` (diagnostico, ver WasapiOutput::forceContainer) descarta los
// contenedores distintos: permite probar el ensanche en un dispositivo que
// acepta el formato exacto.
std::optional<ExclusiveLayout> pickExclusiveLayout(IAudioClient* client, const AudioFormat& fmt,
                                                   std::optional<SampleFormat> onlyContainer = std::nullopt) {
    Container containers[4];
    const std::size_t count = losslessContainers(fmt, containers);
    ExclusiveLayout layout{};
    // Canales nativos primero (cualquier contenedor), duplicar mono despues.
    for (const bool upmix : {false, true}) {
        if (upmix && fmt.channels != 1) {
            break;
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (onlyContainer && containers[i].format != *onlyContainer) {
                continue;
            }
            AudioFormat candidate = fmt;
            candidate.sampleFormat = containers[i].format;
            candidate.validBits = containers[i].validBits;
            candidate.channels = upmix ? 2 : fmt.channels;
            // En modo exclusivo ppClosestMatch debe ser nullptr: solo S_OK/error.
            if (toWaveFormat(candidate, layout.wfx) &&
                client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, reinterpret_cast<WAVEFORMATEX*>(&layout.wfx),
                                          nullptr) == S_OK) {
                layout.upmixMono = upmix;
                layout.deviceFormat = candidate.sampleFormat;
                return layout;
            }
        }
    }
    return std::nullopt;
}

} // namespace


namespace {

constexpr REFERENCE_TIME kSharedBufferDuration = 200 * 10'000; // 200 ms, unidades de 100ns
constexpr DWORD kEventTimeoutMs = 1000;
constexpr REFERENCE_TIME kPreferredExclusivePeriod = 50 * 10'000; // 50 ms
constexpr unsigned kFadeMs = 5; // rampa al pausar/reanudar en exclusivo

// Rampa lineal sobre `frames` frames intercalados (S16, S24, S32 o F32): fadeIn sube
// de 0 a 1, si no baja de 1 a 0. Solo toca el borde de una pausa/reanudacion,
// nunca el audio en reproduccion continua (eso romperia el bit-perfect).
void applyRamp(std::byte* data, std::size_t frames, unsigned channels, SampleFormat format, bool fadeIn) {
    for (std::size_t i = 0; i < frames; ++i) {
        const float gain = fadeIn ? static_cast<float>(i) / static_cast<float>(frames)
                                  : 1.0f - static_cast<float>(i + 1) / static_cast<float>(frames);
        for (unsigned c = 0; c < channels; ++c) {
            const std::size_t index = i * channels + c;
            if (format == SampleFormat::PCM_S16) {
                std::int16_t sample;
                std::memcpy(&sample, data + index * sizeof(sample), sizeof(sample));
                sample = static_cast<std::int16_t>(static_cast<float>(sample) * gain);
                std::memcpy(data + index * sizeof(sample), &sample, sizeof(sample));
            } else if (format == SampleFormat::PCM_S24) {
                std::byte* b = data + index * 3;
                const std::int32_t sample = (static_cast<std::int32_t>(static_cast<std::int8_t>(b[2])) << 16) |
                                            (static_cast<std::int32_t>(b[1]) << 8) | static_cast<std::int32_t>(b[0]);
                const auto scaled = static_cast<std::int32_t>(static_cast<double>(sample) * gain);
                b[0] = static_cast<std::byte>(scaled & 0xFF);
                b[1] = static_cast<std::byte>((scaled >> 8) & 0xFF);
                b[2] = static_cast<std::byte>((scaled >> 16) & 0xFF);
            } else if (format == SampleFormat::PCM_S32) {
                std::int32_t sample;
                std::memcpy(&sample, data + index * sizeof(sample), sizeof(sample));
                sample = static_cast<std::int32_t>(static_cast<double>(sample) * gain);
                std::memcpy(data + index * sizeof(sample), &sample, sizeof(sample));
            } else if (format == SampleFormat::PCM_F32) {
                float sample;
                std::memcpy(&sample, data + index * sizeof(sample), sizeof(sample));
                sample *= gain;
                std::memcpy(data + index * sizeof(sample), &sample, sizeof(sample));
            }
        }
    }
}

// PKEY_AudioEndpoint_FormFactor, con su valor literal: no todas las
// distribuciones de MinGW-w64 lo declaran (mismo motivo que los GUID de
// subformato mas arriba).
constexpr PROPERTYKEY kPkeyEndpointFormFactor = {
    {0x1da5d803, 0xd492, 0x4edd, {0x8e, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};

// Identificador del dispositivo fisico detras del endpoint (p. ej.
// "{2}.USB\\VID_046D&PID_0ABA&MI_00\\..."): el endpoint en si solo dice
// "MMDEVAPI", el bus esta en el nodo al que se conecta su primer conector.
std::wstring connectedDeviceId(IMMDevice* device) {
    IDeviceTopology* topology = nullptr;
    if (FAILED(device->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(&topology)))) {
        return {};
    }
    std::wstring result;
    IConnector* connector = nullptr;
    if (SUCCEEDED(topology->GetConnector(0, &connector))) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(connector->GetDeviceIdConnectedTo(&id)) && id != nullptr) {
            result = id;
            CoTaskMemFree(id);
        }
        connector->Release();
    }
    topology->Release();
    return result;
}

// Los identificadores de dispositivo de Windows son ASCII; lo que no lo sea
// se sustituye por '?' (solo se buscan fragmentos como "usb#" o "hdaudio").
engine::DeviceKind classifyDevice(const std::wstring& connectedTo, unsigned formFactor) {
    std::string narrow;
    narrow.reserve(connectedTo.size());
    for (const wchar_t c : connectedTo) {
        narrow.push_back(c < 128 ? static_cast<char>(c) : '?');
    }
    return engine::classifyDeviceId(narrow, formFactor);
}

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
    std::wstring defaultId;
    {
        IMMDevice* defaultDevice = nullptr;
        LPWSTR id = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &defaultDevice))) {
            if (SUCCEEDED(defaultDevice->GetId(&id))) {
                defaultId = id;
                CoTaskMemFree(id);
            }
            defaultDevice->Release();
        }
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
                PROPVARIANT formFactor;
                PropVariantInit(&formFactor);
                unsigned formFactorValue = 0;
                if (SUCCEEDED(props->GetValue(kPkeyEndpointFormFactor, &formFactor)) && formFactor.vt == VT_UI4) {
                    formFactorValue = formFactor.ulVal;
                }
                PropVariantClear(&formFactor);
                props->Release();
                info.connectedTo = connectedDeviceId(device);
                info.kind = classifyDevice(info.connectedTo, formFactorValue);
            }
            device->Release();
            info.isSystemDefault = !info.id.empty() && info.id == defaultId;
            if (!info.id.empty()) {
                result.push_back(std::move(info));
            }
        }
        collection->Release();
    }
    enumerator->Release();
    return result;
}

std::optional<WasapiDeviceInfo> pickPreferredWasapiDevice() {
    auto devices = listWasapiPlaybackDevices();
    std::vector<engine::DeviceCandidate> candidates;
    candidates.reserve(devices.size());
    for (const auto& device : devices) {
        candidates.push_back({device.kind, device.isSystemDefault});
    }
    const auto picked = engine::pickExternalDac(candidates);
    if (!picked) {
        return std::nullopt;
    }
    return std::move(devices[*picked]);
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

    WAVEFORMATEXTENSIBLE probeFormat;
    if (!toWaveFormat(fmt, probeFormat)) {
        return std::nullopt;
    }
    IAudioClient* client = activateClient();
    if (client == nullptr) {
        return std::nullopt;
    }

    const auto isSupported = [&](unsigned rate) {
        AudioFormat candidate = fmt;
        candidate.sampleRate = rate;
        return pickExclusiveLayout(client, candidate, forcedContainer_).has_value(); // incluye ensanche y mono -> estereo
    };

    std::optional<unsigned> picked;
    if (!isSupported(fmt.sampleRate)) {
        picked = engine::pickNativeRate(fmt.sampleRate, isSupported);
    }
    client->Release();
    return picked; // nullopt: ya nativo, o ninguna tasa candidata sirve
}

bool WasapiOutput::supportsHighBitDepth(const AudioFormat& highDepthFormat) const {
    if (!selectedDevice_) {
        return true; // solo hay compartido: el motor de Windows convierte
    }
    ensureComOnThisThread();
    IAudioClient* client = activateClient();
    if (client == nullptr) {
        return false;
    }
    const auto isSupported = [&](unsigned rate) {
        AudioFormat candidate = highDepthFormat;
        candidate.sampleRate = rate;
        return pickExclusiveLayout(client, candidate, forcedContainer_).has_value();
    };
    // A la tasa de la fuente o, si no, a una que el pipeline resamplee (en S32).
    const bool ok = isSupported(highDepthFormat.sampleRate) ||
                    engine::pickNativeRate(highDepthFormat.sampleRate, isSupported).has_value();
    client->Release();
    return ok;
}

bool WasapiOutput::open(const AudioFormat& fmt, bool exclusiveMode) {
    ensureComOnThisThread();
    close();
    format_ = fmt;
    exclusive_ = exclusiveMode;
    lateBuffers_.store(0, std::memory_order_relaxed);
    invalidated_ = false;
    fadeInPending_ = false;
    upmixMono_ = false;
    deviceChannels_ = fmt.channels;
    deviceFormat_ = fmt.sampleFormat;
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
    audioClient_ = activateClient();
    if (audioClient_ == nullptr) {
        return false;
    }
    // Formato exacto o nada: sin AUTOCONVERTPCM, ni conversion ni mezcla de
    // Windows (eso es lo que hace bit-perfect al modo exclusivo). Unica
    // excepcion: fuente mono en dispositivo solo estereo, que duplica la
    // muestra (pickExclusiveLayout).
    const auto layout = pickExclusiveLayout(audioClient_, fmt, forcedContainer_);
    if (!layout) {
        return false;
    }
    WAVEFORMATEXTENSIBLE wfx = layout->wfx;
    upmixMono_ = layout->upmixMono;
    deviceChannels_ = wfx.Format.nChannels;
    deviceFormat_ = layout->deviceFormat;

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

    const std::size_t bytesPerFrame = engine::sampleFormatBytes(deviceFormat_) * deviceChannels_;
    staging_.assign(static_cast<std::size_t>(bufferFrameCount_) * bytesPerFrame, std::byte{0});
    stagedBytes_ = 0;

    // Start() se difiere a la primera write() (startStream): el stream
    // exclusivo solo corre mientras hay audio que dar (ver flush()).
    return true;
}

// Exclusivo: el motor pide el buffer lleno antes de Start(); se llena con
// silencio (arrancar directo con audio real sono cortado al iniciar,
// verificado al oido en la VM). Corre en la primera write() tras open() o
// flush(), sin reservar memoria (solo llamadas COM).
bool WasapiOutput::startStream() {
    BYTE* data = nullptr;
    const HRESULT getResult = renderClient_->GetBuffer(bufferFrameCount_, &data);
    if (SUCCEEDED(getResult)) {
        if (FAILED(renderClient_->ReleaseBuffer(bufferFrameCount_, AUDCLNT_BUFFERFLAGS_SILENT))) {
            return false;
        }
    } else if (getResult != AUDCLNT_E_BUFFER_TOO_LARGE) {
        return false; // sin Reset tras una pausa, el buffer puede seguir lleno (de silencio)
    }
    // Un evento senalado antes de la pausa (o del Stop) no corresponde
    // a este stream: limpiarlo antes de arrancar.
    ResetEvent(static_cast<HANDLE>(event_));
    started_ = SUCCEEDED(audioClient_->Start());
    return started_;
}

std::size_t WasapiOutput::write(std::span<const std::byte> frames) {
    if (audioClient_ == nullptr || renderClient_ == nullptr) {
        return 0;
    }
    ensureComOnThisThread();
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
        const HRESULT paddingResult = audioClient_->GetCurrentPadding(&padding);
        if (FAILED(paddingResult)) {
            invalidated_ = invalidated_ || paddingResult == AUDCLNT_E_DEVICE_INVALIDATED;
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
    if (invalidated_) {
        // Dispositivo desconectado: no esperar el evento (nunca llegara).
        // shortcut: RealtimePipeline todavia no recibe este error; sigue
        // leyendo el ring y descartando. Pendiente con la deteccion de DAC.
        Sleep(20);
        return 0;
    }
    if (!started_ && !startStream()) {
        return 0;
    }
    // staging_ esta en el formato del DISPOSITIVO (contenedor ensanchado y/o
    // mono duplicado): n cuenta bytes de la FUENTE, staged los bytes que
    // ocupan en staging_.
    const std::size_t sampleBytes = engine::sampleFormatBytes(format_.sampleFormat);
    const std::size_t deviceSampleBytes = engine::sampleFormatBytes(deviceFormat_);
    const std::size_t factor = upmixMono_ ? 2 : 1;
    const bool sameLayout = deviceFormat_ == format_.sampleFormat;
    std::size_t consumed = 0;
    while (consumed < frames.size()) {
        const std::size_t samples = std::min((frames.size() - consumed) / sampleBytes,
                                             (staging_.size() - stagedBytes_) / (deviceSampleBytes * factor));
        const std::size_t n = samples * sampleBytes;
        const std::size_t staged = samples * deviceSampleBytes * factor;
        const auto in = frames.subspan(consumed, n);
        const auto out = std::span<std::byte>(staging_).subspan(stagedBytes_, staged);
        if (!sameLayout) {
            engine::convertPcm(in, format_.sampleFormat, out, deviceFormat_, upmixMono_);
        } else if (upmixMono_) {
            engine::duplicateMonoToStereo(in, out, sampleBytes);
        } else {
            std::memcpy(out.data(), in.data(), n);
        }
        stagedBytes_ += staged;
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
            stagedBytes_ -= staged;
            return consumed - n;
        }
        BYTE* data = nullptr;
        HRESULT bufferResult = renderClient_->GetBuffer(bufferFrameCount_, &data);
        // Un evento viejo (de antes de una pausa) puede llegar con el buffer
        // aun ocupado: se espera el siguiente en vez de descartar el tramo
        // (descartarlo sonaba entrecortado al reanudar).
        for (int retry = 0; bufferResult == AUDCLNT_E_BUFFER_TOO_LARGE && retry < 3; ++retry) {
            if (WaitForSingleObject(static_cast<HANDLE>(event_), kEventTimeoutMs) != WAIT_OBJECT_0) {
                break;
            }
            bufferResult = renderClient_->GetBuffer(bufferFrameCount_, &data);
        }
        if (FAILED(bufferResult)) {
            invalidated_ = invalidated_ || bufferResult == AUDCLNT_E_DEVICE_INVALIDATED;
            stagedBytes_ -= staged;
            return consumed - n;
        }
        if (fadeInPending_) {
            fadeInPending_ = false;
            applyRamp(staging_.data(), std::min<std::size_t>(fadeFrames(), bufferFrameCount_), deviceChannels_,
                      deviceFormat_, /*fadeIn=*/true);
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
    if (renderClient_ == nullptr || invalidated_) {
        return; // sin dispositivo no hay nada que esperar
    }
    if (exclusive_) {
        // El driver exclusivo cicla sus buffers mientras el stream corre: si
        // nadie los alimenta (pausa, seek, fin de pista) repite el ultimo
        // audio (zumbido; verificado en la VM). Se entrega la cola parcial
        // rellena con silencio, se espera a que suene y se detiene el
        // stream; la siguiente write() lo vuelve a arrancar. staging_ queda
        // vacio (sin datos viejos que se mezclen tras un seek).
        if (!started_) {
            return;
        }
        // Tras la cola se escribe un buffer de silencio para que el driver
        // no conserve audio viejo (reanudar reproducia el buffer anterior a
        // la pausa: sonaba entrecortado). Un evento por escritura. No se
        // llama a Reset(): en la VM tardaba 220-270 ms y bloqueaba stop();
        // sin el, lo que queda en el dispositivo es el silencio recien
        // escrito, y startStream() tolera el buffer ocupado. Medido en la VM:
        // stop() de ~450 ms a ~130-180 ms (tail + 1 silencio ~ 2 periodos);
        // verificado al oido con 2 y con 1 silencio, ambos limpios.
        for (int pass = 0; pass < 2; ++pass) {
            if (WaitForSingleObject(static_cast<HANDLE>(event_), kEventTimeoutMs) != WAIT_OBJECT_0) {
                break;
            }
            if (pass > 0) {
                std::memset(staging_.data(), 0, staging_.size());
            } else {
                std::memset(staging_.data() + stagedBytes_, 0, staging_.size() - stagedBytes_);
            }
            BYTE* data = nullptr;
            if (FAILED(renderClient_->GetBuffer(bufferFrameCount_, &data))) {
                break;
            }
            std::memcpy(data, staging_.data(), staging_.size());
            renderClient_->ReleaseBuffer(bufferFrameCount_, 0);
        }
        audioClient_->Stop();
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

std::size_t WasapiOutput::fadeFrames() const {
    return static_cast<std::size_t>(format_.sampleRate) * kFadeMs / 1000;
}

void WasapiOutput::onAudioThreadStart() {
    ensureComOnThisThread();
    ensureMmcssOnThisThread();
}

void WasapiOutput::flush(bool endOfStream) {
    if (audioClient_ == nullptr) {
        return;
    }
    ensureComOnThisThread();
    if (exclusive_ && started_ && !endOfStream) {
        // Pausa o seek: la cola parcial baja a 0 en vez de cortarse en seco
        // (chasquido, confirmado al oido en la VM), y la siguiente
        // reanudacion sube desde 0. Fin de pista: el audio termina como esta.
        const std::size_t bytesPerFrame = engine::sampleFormatBytes(deviceFormat_) * deviceChannels_;
        const std::size_t stagedFrames = stagedBytes_ / bytesPerFrame;
        const std::size_t rampFrames = std::min(stagedFrames, fadeFrames());
        applyRamp(staging_.data() + (stagedFrames - rampFrames) * bytesPerFrame, rampFrames, deviceChannels_,
                  deviceFormat_, /*fadeIn=*/false);
        fadeInPending_ = true;
    }
    drain();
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
