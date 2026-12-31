#include "audio_capture.h"
#include "common/com_ptr.h"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <QVariantMap>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmsystem.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>
#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

namespace {
constexpr REFERENCE_TIME BufferDuration = 1000000;
constexpr auto PollInterval = std::chrono::milliseconds(2);
constexpr auto RetryInterval = std::chrono::milliseconds(1000);
constexpr auto FallbackProbeInterval = std::chrono::milliseconds(2000);
constexpr PROPERTYKEY FriendlyNameKey = {{0xa45c254e, 0xdf1c, 0x4efd,
                                          {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

inline int16_t boost(int16_t sample, float gain)
{
    constexpr float Knee = 0.75f;
    const float x = sample / 32768.0f * gain;
    const float magnitude = std::fabs(x);
    const float y =
        magnitude <= Knee ? magnitude : Knee + (1.0f - Knee) * std::tanh((magnitude - Knee) / (1.0f - Knee));
    return int16_t(std::lround(std::copysign(y, x) * 32767.0f));
}

// foundId is the ID of the endpoint opened: `id` if it is active, else the one named `name`.
HRESULT openChosen(IMMDeviceEnumerator* enumerator, const QString& id, const QString& name,
                   Com<IMMDevice>& device, QString& foundId)
{
    const std::wstring wideId = id.toStdWString();
    DWORD state = 0;
    if (SUCCEEDED(enumerator->GetDevice(wideId.c_str(), device.put())) &&
        SUCCEEDED(device->GetState(&state)) && state == DEVICE_STATE_ACTIVE)
    {
        foundId = id;
        return S_OK;
    }
    if (!name.isEmpty())
    {
        for (const auto& item : AudioCapture::devices())
        {
            const auto entry = item.toMap();
            if (!entry.value("name").toString().contains(name, Qt::CaseInsensitive))
                continue;
            const std::wstring replacement = entry.value("id").toString().toStdWString();
            if (SUCCEEDED(enumerator->GetDevice(replacement.c_str(), device.put())))
            {
                foundId = entry.value("id").toString();
                return S_OK;
            }
            break;
        }
    }
    return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}
} // namespace

AudioCapture::AudioCapture(QObject* parent) : QObject(parent) {}
AudioCapture::~AudioCapture() { stop(); }

QVariantList AudioCapture::devices()
{
    const bool comReady = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    Com<IMMDeviceEnumerator> enumerator;
    Com<IMMDeviceCollection> collection;
    QVariantList result;
    HRESULT hr = CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                  IID_IMMDeviceEnumerator,
                                  reinterpret_cast<void**>(enumerator.put()));
    if (SUCCEEDED(hr))
        hr = enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, collection.put());
    UINT count = 0;
    if (SUCCEEDED(hr))
        hr = collection->GetCount(&count);
    for (UINT i = 0; SUCCEEDED(hr) && i < count; ++i)
    {
        Com<IMMDevice> device;
        LPWSTR id = nullptr;
        Com<IPropertyStore> properties;
        if (FAILED(collection->Item(i, device.put())) || FAILED(device->GetId(&id)))
            continue;
        QString endpointId = QString::fromWCharArray(id);
        CoTaskMemFree(id);
        QString name = endpointId;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, properties.put())))
        {
            PROPVARIANT value;
            PropVariantInit(&value);
            if (SUCCEEDED(properties->GetValue(FriendlyNameKey, &value)) && value.pwszVal)
                name = QString::fromWCharArray(value.pwszVal);
            PropVariantClear(&value);
        }
        result.append(QVariantMap{{"id", endpointId}, {"name", name}});
    }
    if (comReady)
        CoUninitialize();
    return result;
}

void AudioCapture::start()
{
    if (thread_.joinable())
        return;
    stop_ = false;
    thread_ = std::thread([this] { run(); });
}

void AudioCapture::stop()
{
    if (!thread_.joinable())
        return;
    stop_ = true;
    thread_.join();
}

void AudioCapture::run()
{
    const bool comReady = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    timeBeginPeriod(1);
    QByteArray pending;
    bool reported = false;
    bool onFallback = false;
    while (!stop_)
    {
        Com<IMMDeviceEnumerator> enumerator;
        Com<IMMDevice> device;
        Com<IAudioClient> client;
        Com<IAudioCaptureClient> capture;

        constexpr DWORD rate = 24000;
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 2;
        format.nSamplesPerSec = rate;
        format.wBitsPerSample = 16;
        format.nBlockAlign = 4;
        format.nAvgBytesPerSec = rate * 4;
        HRESULT hr = CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                      IID_IMMDeviceEnumerator,
                                      reinterpret_cast<void**>(enumerator.put()));
        if (SUCCEEDED(hr))
        {
            if (deviceId_.isEmpty())
                hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put());
            else
            {
                QString foundId;
                hr = openChosen(enumerator.p, deviceId_, deviceName_, device, foundId);
                if (SUCCEEDED(hr))
                {
                    if (foundId != deviceId_)
                    {
                        deviceId_ = foundId;
                        emit failed("Playback device endpoint changed; reconnected to " +
                                    deviceName_ + ".");
                    } else if (onFallback)
                        emit failed("Selected playback device is back; reconnected.");
                    onFallback = false;
                } else
                {
                    if (!onFallback)
                        emit failed("Selected playback device is unavailable; using the Windows "
                                    "default device.");
                    onFallback = true;
                    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put());
                }
            }
        }
        if (SUCCEEDED(hr))
            hr = device->Activate(IID_IAudioClient, CLSCTX_ALL, nullptr,
                                  reinterpret_cast<void**>(client.put()));
        if (SUCCEEDED(hr))
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                    AUDCLNT_STREAMFLAGS_LOOPBACK |
                                        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                        AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                    BufferDuration, 0, &format, nullptr);
        if (SUCCEEDED(hr))
            hr = client->GetService(IID_IAudioCaptureClient, reinterpret_cast<void**>(capture.put()));
        if (SUCCEEDED(hr))
            hr = client->Start();
        if (FAILED(hr))
        {
            if (!reported)
                emit failed(QString("Audio capture unavailable (0x%1)")
                                .arg(quint32(hr), 8, 16, QLatin1Char('0')));
            reported = true;
            for (int i = 0; i < 10 && !stop_; ++i)
                std::this_thread::sleep_for(RetryInterval / 10);
            continue;
        }
        reported = false;
        pending.clear();
        auto lastProbe = std::chrono::steady_clock::now();
        while (!stop_ && SUCCEEDED(hr))
        {
            if (onFallback && std::chrono::steady_clock::now() - lastProbe >= FallbackProbeInterval)
            {
                lastProbe = std::chrono::steady_clock::now();
                Com<IMMDevice> chosen;
                QString foundId;
                if (SUCCEEDED(openChosen(enumerator.p, deviceId_, deviceName_, chosen, foundId)))
                    break;
            }
            UINT32 frames = 0;
            while (SUCCEEDED(hr = capture->GetNextPacketSize(&frames)) && frames)
            {
                BYTE* data = nullptr;
                DWORD flags = 0;
                hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(hr))
                    break;
                const int bytes = int(frames) * format.nBlockAlign;
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
                    pending.append(bytes, '\0');
                else
                {
                    const float gain = gain_;
                    const auto* samples = reinterpret_cast<const int16_t*>(data);
                    const int count = bytes / 2;
                    const int start = pending.size();
                    pending.resize(start + bytes);
                    auto* out = reinterpret_cast<int16_t*>(pending.data() + start);
                    for (int i = 0; i < count; ++i)
                        out[i] = gain == 1.0f ? samples[i] : boost(samples[i], gain);
                }
                capture->ReleaseBuffer(frames);
                while (pending.size() >= int(AUDIO_CHUNK_BYTES))
                {
                    emit chunk(pending.left(AUDIO_CHUNK_BYTES));
                    pending.remove(0, AUDIO_CHUNK_BYTES);
                }
            }
            std::this_thread::sleep_for(PollInterval);
        }
        client->Stop();
    }
    timeEndPeriod(1);
    if (comReady)
        CoUninitialize();
}
