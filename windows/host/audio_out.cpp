#include "audio_out.h"
#include "horizon.h"

#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace {

constexpr uint32_t invalid_argument = 0xcc01, audio_unavailable = 0xf001;
constexpr uint32_t pcm16 = 2, started = 0, stopped = 1;
constexpr size_t buffer_limit = 64, byte_limit = 16 * 1024 * 1024;

struct AudioOutParameters {
    uint32_t rate;
    uint16_t channels;
    uint16_t reserved;
};

struct AudioOutInfo {
    uint32_t rate, channels, format, state;
};

struct AudioBuffer {
    uint64_t next;
    const std::byte *data;
    uint64_t capacity, size;
};
static_assert(sizeof(AudioBuffer) == 32 && offsetof(AudioBuffer, data) == 8);

class AudioOut {
public:
    explicit AudioOut(HANDLE event) noexcept : event_(event) {}

    ~AudioOut()
    {
        if (device_) {
            waveOutReset(device_);
            for (const auto &block : buffers_)
                if (block->submitted) waveOutUnprepareHeader(device_, &block->header, sizeof(WAVEHDR));
            waveOutClose(device_);
        }
        if (event_) CloseHandle(event_);
    }

    HANDLE create_release_event() noexcept
    {
        event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        return event_;
    }

    bool open(unsigned rate, unsigned channels) noexcept
    {
        // WAVEFORMATEXTENSIBLE uses canonical FL, FR, FC, LFE, BL, BR ordering.
        struct Format {
            WAVEFORMATEX basic;
            WORD valid_bits;
            DWORD channel_mask;
            GUID subtype;
        };
        static_assert(offsetof(Format, subtype) == 24 && sizeof(Format) == 40);
        const auto frame_bytes = static_cast<WORD>(channels * sizeof(int16_t));
        const DWORD mask = channels == 1 ? 4 : channels == 2 ? 3 : 0x3f;
        const Format format{{0xfffe, static_cast<WORD>(channels), rate, rate * frame_bytes, frame_bytes, 16, 22},
                            16, mask, {1, 0, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}}};
        frame_bytes_ = frame_bytes;
        HWAVEOUT device = nullptr;
        if (waveOutOpen(&device, WAVE_MAPPER, &format.basic, reinterpret_cast<DWORD_PTR>(notify_release),
                        reinterpret_cast<DWORD_PTR>(event_), CALLBACK_FUNCTION) != MMSYSERR_NOERROR)
            return false;
        device_ = device;
        return true;
    }

    bool start() noexcept
    {
        if (running_) return true;
        for (const auto &block : buffers_) {
            if (!block->submitted && !block->returned && !submit(*block)) {
                waveOutReset(device_);
                return false;
            }
        }
        running_ = true;
        return true;
    }

    bool stop() noexcept
    {
        if (!running_) return true;
        if (waveOutReset(device_) != MMSYSERR_NOERROR) return false;
        running_ = false;
        return true;
    }

    bool append(const void *id, const AudioBuffer &buffer)
    {
        if (!buffer.size || buffer.size > buffer.capacity || buffer.size > byte_limit - queued_bytes_ ||
            buffer.size % frame_bytes_ || buffers_.size() == buffer_limit ||
            std::ranges::any_of(buffers_, [id](const auto &block) { return block->id == id; }))
            return false;
        auto block = std::make_unique<Block>();
        block->id = id;
        block->samples.assign(buffer.data, buffer.data + buffer.size);
        block->header.lpData = reinterpret_cast<char *>(block->samples.data());
        block->header.dwBufferLength = static_cast<DWORD>(block->samples.size());
        buffers_.push_back(std::move(block));
        if (running_ && !submit(*buffers_.back())) {
            buffers_.pop_back();
            return false;
        }
        queued_bytes_ += buffer.size;
        return true;
    }

    const void *release() noexcept
    {
        if (buffers_.empty()) return nullptr;
        auto &block = *buffers_.front();
        if (pending(block) || (block.submitted &&
            waveOutUnprepareHeader(device_, &block.header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR))
            return nullptr;
        const auto *id = block.id;
        queued_bytes_ -= block.samples.size();
        buffers_.pop_front();
        return id;
    }

    uint32_t pending_count() const noexcept
    {
        return static_cast<uint32_t>(std::ranges::count_if(buffers_, [](const auto &buffer) {
            return pending(*buffer);
        }));
    }

    bool flush() noexcept
    {
        if (running_) return false;
        bool released = false;
        for (auto &block : buffers_) {
            if (!block->submitted && !block->returned) {
                block->returned = true;
                released = true;
            }
        }
        if (released && event_) SetEvent(event_);
        return released;
    }

private:
    static void CALLBACK notify_release(HWAVEOUT, UINT message, DWORD_PTR event, DWORD_PTR, DWORD_PTR) noexcept
    {
        if (message == WOM_DONE && event) SetEvent(reinterpret_cast<HANDLE>(event));
    }

    struct Block {
        const void *id = nullptr;
        WAVEHDR header{};
        std::vector<std::byte> samples;
        bool submitted = false;
        bool returned = false;
    };

    static bool pending(const Block &block) noexcept
    {
        return !block.returned && !(block.header.dwFlags & WHDR_DONE);
    }

    bool submit(Block &block) noexcept
    {
        auto &header = block.header;
        if (waveOutPrepareHeader(device_, &header, sizeof(header)) != MMSYSERR_NOERROR) return false;
        if (waveOutWrite(device_, &header, sizeof(header)) != MMSYSERR_NOERROR) {
            waveOutUnprepareHeader(device_, &header, sizeof(header));
            return false;
        }
        block.submitted = true;
        return true;
    }
    std::deque<std::unique_ptr<Block>> buffers_;
    size_t queued_bytes_ = 0;
    unsigned frame_bytes_ = 0;
    bool running_ = false;
    HANDLE event_ = nullptr;
    HWAVEOUT device_ = nullptr;
};

std::mutex outputs_lock;
std::map<const AudioOutInfo *, std::unique_ptr<AudioOut>> outputs;

uint32_t open_audio_out(AudioOutInfo *guest, void *event, const char *name, const AudioOutParameters *parameters) noexcept
{
    if (!windows_guest_writable(reinterpret_cast<uint64_t>(guest), sizeof(*guest)) ||
        !windows_guest_readable(reinterpret_cast<uint64_t>(parameters), sizeof(*parameters)))
        return invalid_argument;
    if (name) {
        constexpr char device[] = "DeviceOut";
        if (!windows_guest_readable(reinterpret_cast<uint64_t>(name), 1) ||
            (*name && (!windows_guest_readable(reinterpret_cast<uint64_t>(name), sizeof(device)) ||
                       std::memcmp(name, device, sizeof(device))))) return invalid_argument;
    }
    const auto rate = parameters->rate ? parameters->rate : 48000u;
    const auto channels = parameters->channels ? parameters->channels : 2u;
    if (rate < 8000 || rate > 192000 || (channels != 1 && channels != 2 && channels != 6))
        return invalid_argument;
    try {
        const std::lock_guard lock(outputs_lock);
        const auto [where, inserted] = outputs.try_emplace(guest);
        if (!inserted) return invalid_argument;
        try {
            auto stream = std::make_unique<AudioOut>(nullptr);
            const auto release = event ? stream->create_release_event() : nullptr;
            if ((!event || release) && stream->open(rate, channels) &&
                (!event || windows_attach_readable_event(event, release, 1))) {
                where->second = std::move(stream);
                *guest = {rate, channels, pcm16, stopped};
                return 0;
            }
        } catch (...) {
            outputs.erase(where);
            throw;
        }
        outputs.erase(where);
    } catch (const std::bad_alloc &) { return 0xce01; }
    return audio_unavailable;
}

uint32_t default_audio_out(AudioOutInfo *guest, const AudioOutParameters *parameters) noexcept
{
    return open_audio_out(guest, nullptr, nullptr, parameters);
}

uint32_t default_audio_out_event(AudioOutInfo *guest, void *event, const AudioOutParameters *parameters) noexcept
{
    return open_audio_out(guest, event, nullptr, parameters);
}

uint32_t named_audio_out(AudioOutInfo *guest, const char *name, const AudioOutParameters *parameters) noexcept
{
    return open_audio_out(guest, nullptr, name, parameters);
}

uint32_t audio_out_start(AudioOutInfo *guest) noexcept
{
    const std::lock_guard lock(outputs_lock);
    const auto stream = outputs.find(guest);
    if (stream == outputs.end() || !stream->second->start()) return audio_unavailable;
    guest->state = started;
    return 0;
}

void audio_out_stop(AudioOutInfo *guest) noexcept
{
    const std::lock_guard lock(outputs_lock);
    const auto stream = outputs.find(guest);
    if (stream != outputs.end() && stream->second->stop()) guest->state = stopped;
}

void audio_out_close(AudioOutInfo *guest) noexcept
{
    const std::lock_guard lock(outputs_lock);
    if (outputs.erase(guest)) guest->state = stopped;
}

uint32_t audio_out_append(AudioOutInfo *guest, const AudioBuffer *buffer) noexcept
{
    if (!windows_guest_readable(reinterpret_cast<uint64_t>(buffer), sizeof(*buffer))) return 0;
    const auto description = *buffer;
    if (description.size > byte_limit ||
        !windows_guest_readable(reinterpret_cast<uint64_t>(description.data), description.size)) return 0;
    const std::lock_guard lock(outputs_lock);
    const auto stream = outputs.find(guest);
    try {
        return stream != outputs.end() && stream->second->append(buffer, description);
    } catch (const std::bad_alloc &) { return 0; }
}

const void *audio_out_release(AudioOutInfo *guest) noexcept
{
    const std::lock_guard lock(outputs_lock);
    const auto stream = outputs.find(guest);
    return stream == outputs.end() ? nullptr : stream->second->release();
}

uint32_t audio_out_count(const AudioOutInfo *guest) noexcept
{
    const std::lock_guard lock(outputs_lock);
    const auto stream = outputs.find(guest);
    return stream == outputs.end() ? 0 : stream->second->pending_count();
}

uint32_t audio_out_flush(AudioOutInfo *guest) noexcept
{
    const std::lock_guard lock(outputs_lock);
    const auto stream = outputs.find(guest);
    return stream != outputs.end() && stream->second->flush();
}

} // namespace

std::span<const HostImport> windows_audio_out_imports() noexcept
{
    static const std::array imports{
        HostImport{"_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE", reinterpret_cast<uint64_t>(default_audio_out)},
        HostImport{"_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutEPNS_2os11SystemEventERKNS0_17AudioOutParameterE", reinterpret_cast<uint64_t>(default_audio_out_event)},
        HostImport{"_ZN2nn5audio12OpenAudioOutEPNS0_8AudioOutEPNS_2os11SystemEventEPKcRKNS0_17AudioOutParameterE", reinterpret_cast<uint64_t>(open_audio_out)},
        HostImport{"_ZN2nn5audio12OpenAudioOutEPNS0_8AudioOutEPKcRKNS0_17AudioOutParameterE", reinterpret_cast<uint64_t>(named_audio_out)},
        HostImport{"_ZN2nn5audio13StartAudioOutEPNS0_8AudioOutE", reinterpret_cast<uint64_t>(audio_out_start)},
        HostImport{"_ZN2nn5audio12StopAudioOutEPNS0_8AudioOutE", reinterpret_cast<uint64_t>(audio_out_stop)},
        HostImport{"_ZN2nn5audio13CloseAudioOutEPNS0_8AudioOutE", reinterpret_cast<uint64_t>(audio_out_close)},
        HostImport{"_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE", reinterpret_cast<uint64_t>(audio_out_append)},
        HostImport{"_ZN2nn5audio25GetReleasedAudioOutBufferEPNS0_8AudioOutE", reinterpret_cast<uint64_t>(audio_out_release)},
        HostImport{"_ZN2nn5audio22GetAudioOutBufferCountEPKNS0_8AudioOutE", reinterpret_cast<uint64_t>(audio_out_count)},
        HostImport{"_ZN2nn5audio20FlushAudioOutBuffersEPNS0_8AudioOutE", reinterpret_cast<uint64_t>(audio_out_flush)},
    };
    return imports;
}

void test_windows_audio_out()
{
    const auto event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event) throw std::runtime_error("Cannot create the AudioOut self-test event");
    AudioOut output(event);
    std::array<std::byte, 480 * 4> silence{};
    const AudioBuffer buffer{0, silence.data(), silence.size(), silence.size()};
    const AudioBuffer invalid{0, silence.data(), silence.size(), silence.size() + 1};
    if (!output.open(48000, 2)) throw std::runtime_error("Cannot open the Windows AudioOut test stream");
    if (output.append(&invalid, invalid) || !output.append(&buffer, buffer) || output.append(&buffer, buffer))
        throw std::runtime_error("Windows AudioOut accepted an invalid buffer or refused a valid buffer");
    if (output.pending_count() != 1 || output.release())
        throw std::runtime_error("Windows AudioOut released a buffer before playback started");
    if (!output.start() || WaitForSingleObject(event, 2500) != WAIT_OBJECT_0 || output.release() != &buffer ||
        output.release()) throw std::runtime_error("Windows AudioOut completion or release notification failed");
    if (!output.stop() || !output.append(&buffer, buffer) || !output.start() || !output.stop() ||
        output.release() != &buffer) throw std::runtime_error("Windows AudioOut stop did not return queued audio");
    if (!output.append(&buffer, buffer) || !output.flush() || output.release() != &buffer)
        throw std::runtime_error("Windows AudioOut flush did not return the stopped buffer");
    std::puts("Windows AudioOut PCM playback, release notification and restart passed");
}
