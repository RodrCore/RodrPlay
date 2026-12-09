#include "backends/aaudio/AndroidAudioDevices.h"

#include <android/api-level.h>

#include <utility>

namespace rodrplay::backends {

using engine::SampleFormat;

namespace {

JavaVM* gVm = nullptr;
jobject gContext = nullptr; // referencia global

constexpr jint kGetDevicesOutputs = 2;   // AudioManager.GET_DEVICES_OUTPUTS
constexpr jint kUsageMedia = 1;          // AudioAttributes.USAGE_MEDIA
constexpr jint kMixerBehaviorBitPerfect = 1; // AudioMixerAttributes.MIXER_BEHAVIOR_BIT_PERFECT
constexpr int kApiMixerAttributes = 34;  // Android 14

// Adjunta el hilo a la JVM si hace falta y acota las referencias locales de la
// llamada. Las excepciones de Java se limpian en check() (nunca se propagan).
class Jni {
public:
    Jni() {
        if (gVm == nullptr) {
            return;
        }
        if (gVm->GetEnv(reinterpret_cast<void**>(&env_), JNI_VERSION_1_6) == JNI_EDETACHED) {
            if (gVm->AttachCurrentThread(&env_, nullptr) != JNI_OK) {
                env_ = nullptr;
                return;
            }
            attached_ = true;
        }
        if (env_ != nullptr && env_->PushLocalFrame(256) != 0) {
            env_ = nullptr;
        }
    }
    ~Jni() {
        if (env_ != nullptr) {
            env_->PopLocalFrame(nullptr);
        }
        if (attached_) {
            gVm->DetachCurrentThread();
        }
    }
    Jni(const Jni&) = delete;
    Jni& operator=(const Jni&) = delete;

    JNIEnv* env() const { return env_; }
    explicit operator bool() const { return env_ != nullptr; }
    // true si hubo una excepcion de Java (y la deja limpia).
    bool failed() const {
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            return true;
        }
        return false;
    }

private:
    JNIEnv* env_ = nullptr;
    bool attached_ = false;
};

jobject audioManager(const Jni& jni) {
    JNIEnv* env = jni.env();
    jclass contextClass = env->GetObjectClass(gContext);
    jmethodID getSystemService =
        env->GetMethodID(contextClass, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    jstring name = env->NewStringUTF("audio");
    jobject manager = env->CallObjectMethod(gContext, getSystemService, name);
    return jni.failed() ? nullptr : manager;
}

std::string toStdString(const Jni& jni, jobject charSequence) {
    if (charSequence == nullptr) {
        return {};
    }
    JNIEnv* env = jni.env();
    jclass cls = env->FindClass("java/lang/CharSequence");
    jmethodID toString = env->GetMethodID(cls, "toString", "()Ljava/lang/String;");
    auto str = static_cast<jstring>(env->CallObjectMethod(charSequence, toString));
    if (jni.failed() || str == nullptr) {
        return {};
    }
    const char* chars = env->GetStringUTFChars(str, nullptr);
    std::string result = chars != nullptr ? chars : "";
    if (chars != nullptr) {
        env->ReleaseStringUTFChars(str, chars);
    }
    return result;
}

bool toSampleFormat(jint encoding, SampleFormat& out) {
    switch (encoding) {
    case 2: // ENCODING_PCM_16BIT
        out = SampleFormat::PCM_S16;
        return true;
    case 21: // ENCODING_PCM_24BIT_PACKED
        out = SampleFormat::PCM_S24;
        return true;
    case 22: // ENCODING_PCM_32BIT
        out = SampleFormat::PCM_S32;
        return true;
    case 4: // ENCODING_PCM_FLOAT
        out = SampleFormat::PCM_F32;
        return true;
    default:
        return false; // 8 bits, compresados, etc.: no son PCM que el motor produzca
    }
}

// Lee el nombre, tipo e id del AudioDeviceInfo `device` (sin los formatos).
AndroidAudioDevice readDevice(const Jni& jni, jobject device) {
    JNIEnv* env = jni.env();
    jclass cls = env->GetObjectClass(device);
    AndroidAudioDevice info;
    info.id = env->CallIntMethod(device, env->GetMethodID(cls, "getId", "()I"));
    info.type = env->CallIntMethod(device, env->GetMethodID(cls, "getType", "()I"));
    jobject productName =
        env->CallObjectMethod(device, env->GetMethodID(cls, "getProductName", "()Ljava/lang/CharSequence;"));
    info.name = toStdString(jni, productName);
    info.kind = engine::classifyAndroidDeviceType(info.type);
    return info;
}

// AudioManager.getSupportedMixerAttributes(device): los formatos bit-perfect.
// Solo Android 14+. Cada elemento es un AudioMixerAttributes; `raw` (opcional)
// recibe, por formato valido, el objeto Java para poder pasarlo a
// setPreferredMixerAttributes.
std::vector<AndroidMixerFormat> bitPerfectFormatsOf(const Jni& jni, jobject manager, jobject device,
                                                    std::vector<jobject>* raw = nullptr) {
    std::vector<AndroidMixerFormat> formats;
    if (android_get_device_api_level() < kApiMixerAttributes) {
        return formats;
    }
    JNIEnv* env = jni.env();
    jclass managerClass = env->GetObjectClass(manager);
    jmethodID getSupported = env->GetMethodID(managerClass, "getSupportedMixerAttributes",
                                              "(Landroid/media/AudioDeviceInfo;)Ljava/util/List;");
    if (getSupported == nullptr) {
        jni.failed();
        return formats;
    }
    jobject list = env->CallObjectMethod(manager, getSupported, device);
    if (jni.failed() || list == nullptr) {
        return formats;
    }
    jclass listClass = env->FindClass("java/util/List");
    const jint size = env->CallIntMethod(list, env->GetMethodID(listClass, "size", "()I"));
    jmethodID get = env->GetMethodID(listClass, "get", "(I)Ljava/lang/Object;");

    jclass attrsClass = env->FindClass("android/media/AudioMixerAttributes");
    jmethodID getBehavior = env->GetMethodID(attrsClass, "getMixerBehavior", "()I");
    jmethodID getFormat = env->GetMethodID(attrsClass, "getFormat", "()Landroid/media/AudioFormat;");
    jclass formatClass = env->FindClass("android/media/AudioFormat");
    jmethodID getEncoding = env->GetMethodID(formatClass, "getEncoding", "()I");
    jmethodID getRate = env->GetMethodID(formatClass, "getSampleRate", "()I");
    jmethodID getMask = env->GetMethodID(formatClass, "getChannelMask", "()I");
    if (jni.failed()) {
        return formats;
    }

    for (jint i = 0; i < size; ++i) {
        jobject attrs = env->CallObjectMethod(list, get, i);
        if (jni.failed() || attrs == nullptr || env->CallIntMethod(attrs, getBehavior) != kMixerBehaviorBitPerfect) {
            continue;
        }
        jobject format = env->CallObjectMethod(attrs, getFormat);
        if (jni.failed() || format == nullptr) {
            continue;
        }
        AndroidMixerFormat f;
        const jint mask = env->CallIntMethod(format, getMask);
        f.sampleRate = static_cast<unsigned>(env->CallIntMethod(format, getRate));
        f.channels = static_cast<unsigned>(__builtin_popcount(static_cast<unsigned>(mask)));
        if (jni.failed() || !toSampleFormat(env->CallIntMethod(format, getEncoding), f.format) ||
            f.sampleRate == 0 || f.channels == 0) {
            continue;
        }
        formats.push_back(f);
        if (raw != nullptr) {
            raw->push_back(attrs);
        }
    }
    return formats;
}

// new AudioAttributes.Builder().setUsage(USAGE_MEDIA).build(): la musica.
jobject mediaAttributes(const Jni& jni) {
    JNIEnv* env = jni.env();
    jclass builderClass = env->FindClass("android/media/AudioAttributes$Builder");
    jobject builder = env->NewObject(builderClass, env->GetMethodID(builderClass, "<init>", "()V"));
    env->CallObjectMethod(builder, env->GetMethodID(builderClass, "setUsage", "(I)Landroid/media/AudioAttributes$Builder;"),
                          kUsageMedia);
    jobject attributes =
        env->CallObjectMethod(builder, env->GetMethodID(builderClass, "build", "()Landroid/media/AudioAttributes;"));
    return jni.failed() ? nullptr : attributes;
}

// El AudioDeviceInfo con ese id (referencia local), o nullptr.
jobject findDevice(const Jni& jni, jobject manager, int deviceId) {
    JNIEnv* env = jni.env();
    jclass managerClass = env->GetObjectClass(manager);
    jmethodID getDevices =
        env->GetMethodID(managerClass, "getDevices", "(I)[Landroid/media/AudioDeviceInfo;");
    auto devices = static_cast<jobjectArray>(env->CallObjectMethod(manager, getDevices, kGetDevicesOutputs));
    if (jni.failed() || devices == nullptr) {
        return nullptr;
    }
    const jsize count = env->GetArrayLength(devices);
    for (jsize i = 0; i < count; ++i) {
        jobject device = env->GetObjectArrayElement(devices, i);
        jclass cls = env->GetObjectClass(device);
        if (env->CallIntMethod(device, env->GetMethodID(cls, "getId", "()I")) == deviceId) {
            return device;
        }
    }
    return nullptr;
}

} // namespace

void initAndroidAudioDevices(JavaVM* vm, jobject applicationContext) {
    gVm = vm;
    JNIEnv* env = nullptr;
    if (vm != nullptr && applicationContext != nullptr &&
        vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) {
        gContext = env->NewGlobalRef(applicationContext);
    }
}

std::vector<AndroidAudioDevice> listAndroidOutputDevices() {
    std::vector<AndroidAudioDevice> result;
    const Jni jni;
    if (!jni || gContext == nullptr) {
        return result;
    }
    JNIEnv* env = jni.env();
    jobject manager = audioManager(jni);
    if (manager == nullptr) {
        return result;
    }
    jclass managerClass = env->GetObjectClass(manager);
    jmethodID getDevices =
        env->GetMethodID(managerClass, "getDevices", "(I)[Landroid/media/AudioDeviceInfo;");
    auto devices = static_cast<jobjectArray>(env->CallObjectMethod(manager, getDevices, kGetDevicesOutputs));
    if (jni.failed() || devices == nullptr) {
        return result;
    }
    const jsize count = env->GetArrayLength(devices);
    for (jsize i = 0; i < count; ++i) {
        jobject device = env->GetObjectArrayElement(devices, i);
        AndroidAudioDevice info = readDevice(jni, device);
        // Solo vale la pena preguntar por el modo bit-perfect en lo que puede
        // tenerlo (un DAC USB): el altavoz o el Bluetooth nunca lo ofrecen.
        if (info.kind == engine::DeviceKind::ExternalUsb) {
            info.bitPerfectFormats = bitPerfectFormatsOf(jni, manager, device);
        }
        result.push_back(std::move(info));
    }
    return result;
}

std::optional<AndroidAudioDevice> pickPreferredAndroidDevice() {
    const auto devices = listAndroidOutputDevices();
    std::vector<engine::DeviceCandidate> candidates;
    candidates.reserve(devices.size());
    for (const auto& d : devices) {
        candidates.push_back({d.kind, false}); // Android decide la salida predeterminada; no la consultamos
    }
    if (const auto picked = engine::pickExternalDac(candidates)) {
        return devices[*picked];
    }
    return std::nullopt;
}

bool enableBitPerfectMixer(int deviceId, const AndroidMixerFormat& format) {
    if (android_get_device_api_level() < kApiMixerAttributes) {
        return false;
    }
    const Jni jni;
    if (!jni || gContext == nullptr) {
        return false;
    }
    JNIEnv* env = jni.env();
    jobject manager = audioManager(jni);
    jobject device = manager != nullptr ? findDevice(jni, manager, deviceId) : nullptr;
    if (device == nullptr) {
        return false;
    }
    std::vector<jobject> raw;
    const auto formats = bitPerfectFormatsOf(jni, manager, device, &raw);
    for (std::size_t i = 0; i < formats.size(); ++i) {
        if (!(formats[i] == format)) {
            continue;
        }
        jobject attributes = mediaAttributes(jni);
        if (attributes == nullptr) {
            return false;
        }
        jclass managerClass = env->GetObjectClass(manager);
        jmethodID setPreferred = env->GetMethodID(
            managerClass, "setPreferredMixerAttributes",
            "(Landroid/media/AudioAttributes;Landroid/media/AudioDeviceInfo;Landroid/media/AudioMixerAttributes;)Z");
        const jboolean ok = env->CallBooleanMethod(manager, setPreferred, attributes, device, raw[i]);
        return !jni.failed() && ok == JNI_TRUE;
    }
    return false;
}

void clearBitPerfectMixer(int deviceId) {
    if (android_get_device_api_level() < kApiMixerAttributes) {
        return;
    }
    const Jni jni;
    if (!jni || gContext == nullptr) {
        return;
    }
    JNIEnv* env = jni.env();
    jobject manager = audioManager(jni);
    jobject device = manager != nullptr ? findDevice(jni, manager, deviceId) : nullptr;
    if (device == nullptr) {
        return; // el dispositivo ya no esta: el sistema limpio la preferencia solo
    }
    jobject attributes = mediaAttributes(jni);
    if (attributes == nullptr) {
        return;
    }
    jclass managerClass = env->GetObjectClass(manager);
    jmethodID clear = env->GetMethodID(managerClass, "clearPreferredMixerAttributes",
                                       "(Landroid/media/AudioAttributes;Landroid/media/AudioDeviceInfo;)Z");
    env->CallBooleanMethod(manager, clear, attributes, device);
    jni.failed();
}

} // namespace rodrplay::backends
