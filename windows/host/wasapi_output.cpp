#include "wasapi_output.h"

#include <mmsystem.h>
#include <unknwn.h>
#include <algorithm>
#include <cstring>
#include <new>

namespace {

// The ARM64 MinGW sysroot can omit the Core Audio headers. These interfaces
// describe the public COM ABI and keep activation on the audio worker.
struct AudioEndpoint : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Activate(REFIID, DWORD, void *, void **) = 0;
};
struct EndpointEnumerator : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE EnumAudioEndpoints(int, DWORD, void **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDefaultAudioEndpoint(int, int, AudioEndpoint **) = 0;
};
struct AudioClient : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Initialize(int, DWORD, int64_t, int64_t, const WAVEFORMATEX *, const GUID *) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetBufferSize(UINT32 *) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetStreamLatency(int64_t *) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentPadding(UINT32 *) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsFormatSupported(int, const WAVEFORMATEX *, WAVEFORMATEX **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(WAVEFORMATEX **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDevicePeriod(int64_t *, int64_t *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Start() = 0;
    virtual HRESULT STDMETHODCALLTYPE Stop() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reset() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEventHandle(HANDLE) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetService(REFIID, void **) = 0;
};
struct AudioClient3 : AudioClient {
    virtual HRESULT STDMETHODCALLTYPE IsOffloadCapable(int, BOOL *) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetClientProperties(const void *) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetBufferSizeLimits(const WAVEFORMATEX *, BOOL, int64_t *, int64_t *) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSharedModeEnginePeriod(const WAVEFORMATEX *, UINT32 *, UINT32 *, UINT32 *, UINT32 *) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSharedModeEnginePeriod(WAVEFORMATEX **, UINT32 *) = 0;
    virtual HRESULT STDMETHODCALLTYPE InitializeSharedAudioStream(DWORD, UINT32, const WAVEFORMATEX *, const GUID *) = 0;
};
struct AudioRenderClient : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetBuffer(UINT32, BYTE **) = 0;
    virtual HRESULT STDMETHODCALLTYPE ReleaseBuffer(UINT32, DWORD) = 0;
};

constexpr GUID enumerator_class{0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
constexpr GUID enumerator_id{0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
constexpr GUID client_id{0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}};
constexpr GUID client3_id{0x7ed4ee07, 0x8e67, 0x4cd4, {0x8c, 0x1a, 0x2b, 0x7a, 0x59, 0x87, 0xad, 0x42}};
constexpr GUID render_id{0xf294acfc, 0x3146, 0x4483, {0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2}};
constexpr DWORD event_callback = 0x00040000, auto_convert_pcm = 0x80000000, src_default_quality = 0x08000000;
constexpr DWORD inproc_server = 1;
constexpr int shared_mode = 0, render_flow = 0, console_role = 0;
constexpr WORD format_float = 3, format_extensible = 0xfffe;

struct ComRelease {
    void operator()(IUnknown *object) const noexcept { if (object) object->Release(); }
};
template<class T> using ComPtr = std::unique_ptr<T, ComRelease>;

WORD sample_format(const WAVEFORMATEX &format) noexcept
{
    if (format.wFormatTag != format_extensible) return format.wFormatTag;
    if (format.cbSize < 22) return 0;
    // WAVEFORMATEXTENSIBLE appends valid bits, channel mask and a subtype GUID.
    GUID subtype;
    std::memcpy(&subtype, reinterpret_cast<const BYTE *>(&format) + 24, sizeof(subtype));
    constexpr GUID pcm_subtype{1, 0, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
    auto float_subtype = pcm_subtype;
    float_subtype.Data1 = format_float;
    if (IsEqualGUID(subtype, pcm_subtype)) return WAVE_FORMAT_PCM;
    if (IsEqualGUID(subtype, float_subtype)) return format_float;
    return 0;
}

} // namespace

struct WasapiOutput::Stream {
    HMODULE ole = LoadLibraryExW(L"ole32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HRESULT (WINAPI *initialize_com)(void *, DWORD) = load<decltype(initialize_com)>("CoInitializeEx");
    void (WINAPI *uninitialize_com)() = load<decltype(uninitialize_com)>("CoUninitialize");
    HRESULT (WINAPI *create)(REFCLSID, IUnknown *, DWORD, REFIID, void **) = load<decltype(create)>("CoCreateInstance");
    void (WINAPI *free_format)(void *) = load<decltype(free_format)>("CoTaskMemFree");
    bool own_com = false, floating = false, running = false;
    ComPtr<AudioClient> client;
    ComPtr<AudioRenderClient> renderer;
    HANDLE event = nullptr;
    unsigned buffer_size = 0, target_frames = 0, period_frames = 0, rate;

    template<class T> T load(const char *name) const noexcept
    {
        return ole ? reinterpret_cast<T>(GetProcAddress(ole, name)) : nullptr;
    }

    explicit Stream(unsigned sample_rate, unsigned block) noexcept : rate(sample_rate)
    {
        if (!initialize_com || !uninitialize_com || !create || !free_format) return;
        const auto com = initialize_com(nullptr, 0);
        if (FAILED(com) && com != RPC_E_CHANGED_MODE) return;
        own_com = SUCCEEDED(com);
        EndpointEnumerator *enumerator_raw = nullptr;
        if (FAILED(create(enumerator_class, nullptr, inproc_server, enumerator_id,
                          reinterpret_cast<void **>(&enumerator_raw)))) return;
        ComPtr<EndpointEnumerator> enumerator(enumerator_raw);
        AudioEndpoint *device_raw = nullptr;
        if (FAILED(enumerator->GetDefaultAudioEndpoint(render_flow, console_role, &device_raw))) return;
        ComPtr<AudioEndpoint> device(device_raw);
        if (!open_low_period(*device)) {
            AudioClient *base = nullptr;
            if (FAILED(device->Activate(client_id, inproc_server, nullptr, reinterpret_cast<void **>(&base)))) return;
            client.reset(base);
            int64_t default_period = 0;
            if (FAILED(client->GetDevicePeriod(&default_period, nullptr)) || default_period <= 0) return;
            period_frames = static_cast<unsigned>((default_period * rate + 9999999) / 10000000);
            const WAVEFORMATEX pcm{WAVE_FORMAT_PCM, 2, rate, rate * 4, 4, 16, 0};
            if (FAILED(client->Initialize(shared_mode, event_callback | auto_convert_pcm | src_default_quality,
                                          0, 0, &pcm, nullptr))) return;
        }
        if (FAILED(client->GetBufferSize(&buffer_size)) || !buffer_size) return;
        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!event || FAILED(client->SetEventHandle(event))) return;
        AudioRenderClient *render = nullptr;
        if (FAILED(client->GetService(render_id, reinterpret_cast<void **>(&render)))) return;
        renderer.reset(render);
        target_frames = std::min(buffer_size, period_frames + block);
    }

    bool open_low_period(AudioEndpoint &device) noexcept
    {
        AudioClient3 *advanced = nullptr;
        if (FAILED(device.Activate(client3_id, inproc_server, nullptr, reinterpret_cast<void **>(&advanced)))) return false;
        ComPtr<AudioClient3> stream(advanced);
        WAVEFORMATEX *mix_raw = nullptr;
        if (FAILED(stream->GetMixFormat(&mix_raw))) return false;
        const std::unique_ptr<WAVEFORMATEX, decltype(free_format)> mix(mix_raw, free_format);
        const auto format = sample_format(*mix);
        const bool float_stereo = format == format_float && mix->wBitsPerSample == 32 && mix->nBlockAlign == 8;
        const bool pcm_stereo = format == WAVE_FORMAT_PCM && mix->wBitsPerSample == 16 && mix->nBlockAlign == 4;
        if (mix->nSamplesPerSec != rate || mix->nChannels != 2 || (!float_stereo && !pcm_stereo)) return false;
        UINT32 normal = 0, fundamental = 0, minimum = 0, maximum = 0;
        if (FAILED(stream->GetSharedModeEnginePeriod(mix.get(), &normal, &fundamental, &minimum, &maximum)) ||
            !minimum || FAILED(stream->InitializeSharedAudioStream(event_callback, minimum, mix.get(), nullptr))) return false;
        client.reset(stream.release());
        period_frames = minimum;
        floating = float_stereo;
        return true;
    }

    ~Stream()
    {
        if (running) client->Stop();
        renderer.reset();
        client.reset();
        if (event) CloseHandle(event);
        if (own_com) uninitialize_com();
        if (ole) FreeLibrary(ole);
    }
};

WasapiOutput::WasapiOutput(unsigned rate, unsigned block_frames) : stream_(new (std::nothrow) Stream(rate, block_frames)) {}
WasapiOutput::~WasapiOutput() = default;
WasapiOutput::operator bool() const noexcept { return stream_ && stream_->renderer; }
HANDLE WasapiOutput::ready_event() const noexcept { return stream_->event; }
unsigned WasapiOutput::target() const noexcept { return stream_->target_frames; }
unsigned WasapiOutput::capacity() const noexcept { return stream_->buffer_size; }
double WasapiOutput::period_ms() const noexcept { return stream_->period_frames * 1000.0 / stream_->rate; }

bool WasapiOutput::start() noexcept
{
    if (FAILED(stream_->client->Start())) return false;
    stream_->running = true;
    return true;
}

bool WasapiOutput::reset() noexcept
{
    if (stream_->running && FAILED(stream_->client->Stop())) return false;
    stream_->running = false;
    if (FAILED(stream_->client->Reset())) return false;
    ResetEvent(stream_->event);
    return true;
}

bool WasapiOutput::padding(unsigned &frames) noexcept
{
    return SUCCEEDED(stream_->client->GetCurrentPadding(&frames)) && frames <= stream_->buffer_size;
}

bool WasapiOutput::write(std::span<const int16_t> stereo) noexcept
{
    const auto frames = static_cast<UINT32>(stereo.size() / 2);
    BYTE *target = nullptr;
    if (FAILED(stream_->renderer->GetBuffer(frames, &target))) return false;
    if (stream_->floating) {
        auto *samples = reinterpret_cast<float *>(target);
        for (const auto sample : stereo) *samples++ = sample / 32768.f;
    } else std::memcpy(target, stereo.data(), stereo.size_bytes());
    return SUCCEEDED(stream_->renderer->ReleaseBuffer(frames, 0));
}
