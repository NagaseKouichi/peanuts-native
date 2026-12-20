#include "guest_audio.h"
#include "horizon.h"
#include "wasapi_output.h"

#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>

namespace {

constexpr char work_size_symbol[] = "_ZN2nn5audio30GetAudioRendererWorkBufferSizeERKNS0_22AudioRendererParameterE";
constexpr char open_symbol[] = "_ZN2nn5audio17OpenAudioRendererEPNS0_19AudioRendererHandleERKNS0_22AudioRendererParameterEPvm";
constexpr char open_event_symbol[] = "_ZN2nn5audio17OpenAudioRendererEPNS0_19AudioRendererHandleEPNS_2os11SystemEventERKNS0_22AudioRendererParameterEPvm";
constexpr char start_symbol[] = "_ZN2nn5audio18StartAudioRendererENS0_19AudioRendererHandleE";
constexpr char stop_symbol[] = "_ZN2nn5audio17StopAudioRendererENS0_19AudioRendererHandleE";
constexpr char close_symbol[] = "_ZN2nn5audio18CloseAudioRendererENS0_19AudioRendererHandleE";
constexpr char execute_symbol[] = "_ZN2nn5audio29ExecuteAudioRendererRenderingENS0_19AudioRendererHandleE";
constexpr char setup_symbol[] = "_ZN2nn5audio3dsp20CommandListProcessor5SetupEPKvm";
constexpr char generate_symbol[] = "_ZN2nn5audio6server17AudioRenderSystem15GenerateCommandENS_4SpanISt4byteEE";
constexpr char generate_raw_symbol[] = "_ZN2nn5audio6server17AudioRenderSystem15GenerateCommandEPvm";
constexpr char update_symbol[] = "_ZN2nn5audio6server17AudioRenderSystem10UpdateImplEPvmS3_mPKvm";
constexpr char update_symbol_outer[] = "_ZN2nn5audio6server17AudioRenderSystem6UpdateEPvmS3_mPKvm";
constexpr char lock_symbol[] = "_ZN2nn2os12SdkMutexType4LockEv";
constexpr char unlock_symbol[] = "_ZN2nn2os12SdkMutexType6UnlockEv";
constexpr char mutex_lock_symbol[] = "_ZN2nn2os9LockMutexEPNS0_9MutexTypeE";
constexpr char mutex_unlock_symbol[] = "_ZN2nn2os11UnlockMutexEPNS0_9MutexTypeE";
using Parameters = std::array<uint32_t, 16>;
using Frame = std::array<int16_t, 1024>;
using ChangeRenderer = uint32_t (*)(void *, void *);

template<class Function>
Function guest_function(const char *name)
{
    return reinterpret_cast<Function>(windows_guest_symbol(name));
}

struct AudioCommands {
    const uint8_t *data = nullptr;
    size_t bytes = 0;
};
thread_local AudioCommands *active_commands;
thread_local void *generated_system;
using MutexOperation = void (*)(void *);
struct RenderMutex {
    size_t offset = 0;
    MutexOperation lock = nullptr, unlock = nullptr;
};
thread_local RenderMutex render_mutex;

uintptr_t plt_target(const uint32_t *code)
{
    const auto address = reinterpret_cast<uintptr_t>(code);
    if (!windows_guest_readable(address, 2 * sizeof(uint32_t))) return 0;
    const auto [page, load] = std::array{code[0], code[1]};
    if ((page & 0x9f00001fu) != 0x90000010u || (load & 0xffc003ffu) != 0xf9400211u) return address;
    int32_t displacement = ((page >> 5) & 0x7ffffu) * 4 + ((page >> 29) & 3);
    if (displacement & (1 << 20)) displacement -= (1 << 21);
    const auto slot = (address & ~uintptr_t{4095}) + int64_t(displacement) * 4096 + ((load >> 10) & 0xfff) * 8;
    if (!windows_guest_readable(slot, sizeof(uintptr_t))) return 0;
    return *reinterpret_cast<const uintptr_t *>(slot);
}

RenderMutex find_render_mutex(const char *update)
{
    const auto code = guest_function<const uint32_t *>(update);
    constexpr size_t instructions = 24;
    if (!code || !windows_guest_readable(reinterpret_cast<uint64_t>(code), instructions * sizeof(*code))) return {};
    uint32_t system = 1;
    std::array<size_t, 32> offsets{};
    for (size_t i = 0; i < instructions; ++i) {
        const auto word = code[i];
        const auto dst = word & 31, base = (word >> 5) & 31, src = (word >> 16) & 31;
        if ((word & 0xffe0ffe0u) == 0xaa0003e0u) {
            offsets[dst] = offsets[src];
            const bool alias = (system >> src) & 1;
            system = (system & ~(1u << dst)) | (uint32_t(alias) << dst);
        } else if ((word & 0xffc00000u) == 0x91000000u && base != 31 && ((system >> base) & 1)) {
            offsets[dst] = (word >> 10) & 0xfff;
            system &= ~(1u << dst);
        } else if ((word & 0xfc000000u) == 0x94000000u) {
            const auto relative = static_cast<int32_t>(word << 6) / 16;
            const auto lock = plt_target(code + static_cast<ptrdiff_t>(i) + relative / 4);
            if (offsets[0] && lock) {
                if (lock == windows_guest_symbol(lock_symbol))
                    return {offsets[0], reinterpret_cast<MutexOperation>(lock), guest_function<MutexOperation>(unlock_symbol)};
                if (lock == windows_guest_symbol(mutex_lock_symbol))
                    return {offsets[0], reinterpret_cast<MutexOperation>(lock), guest_function<MutexOperation>(mutex_unlock_symbol)};
            }
            return {};
        }
    }
    return {};
}

struct CommandSpan { void *data; size_t bytes; };

template<class Result, const char *Symbol>
Result generate_commands(void *system, void *storage, size_t bytes)
{
    generated_system = system;
    const auto generate = guest_function<Result (*)(void *, void *, size_t)>(Symbol);
    if (!render_mutex.lock) return generate(system, storage, bytes);
    auto *mutex = static_cast<uint8_t *>(system) + render_mutex.offset;
    render_mutex.lock(mutex);
    const auto result = generate(system, storage, bytes);
    render_mutex.unlock(mutex);
    return result;
}

void setup_commands(void *processor, const void *commands, size_t size)
{
    if (active_commands) *active_commands = {static_cast<const uint8_t *>(commands), size};
    if (const auto setup = guest_function<void (*)(void *, const void *, size_t)>(setup_symbol))
        setup(processor, commands, size);
}

template<class Value>
Value field(const uint8_t *data, size_t offset)
{
    Value value;
    std::memcpy(&value, data + offset, sizeof(value));
    return value;
}

size_t get_pcm(AudioCommands list, Frame &pcm, unsigned rate, unsigned samples, bool raw_commands)
{
    if (!list.data || list.bytes < 0x20 ||
        !windows_guest_readable(reinterpret_cast<uint64_t>(list.data), list.bytes))
        return 0;
    const auto commands = field<uint32_t>(list.data, 4);
    const auto mix = field<uint64_t>(list.data, 8);
    if (!mix || field<uint32_t>(list.data, 0x14) != samples || field<uint32_t>(list.data, 0x18) != rate)
        return 0;
    size_t position = 0x20;
    const uint8_t *sink = nullptr;
    if (!commands || list.bytes - position < 8) return 0;
    constexpr uint32_t command_magic = 0xcafebabe;
    // SDK 20 returns a Span, but keeps the magic-tagged wire format.
    const bool magic_header = field<uint32_t>(list.data, position) == command_magic;
    const size_t header_bytes = magic_header ? 8 : 16;
    const size_t sink_bytes = magic_header ? 0x148 : 0x140;
    const unsigned sink_id = raw_commands ? 0x13 : 0x14;
    for (uint32_t i = 0; i < commands; ++i) {
        if (list.bytes - position < header_bytes) return 0;
        const auto *command = list.data + position;
        if (magic_header && field<uint32_t>(command, 0) != command_magic) return 0;
        const auto bytes = field<uint16_t>(command, magic_header ? 6 : 2);
        if (bytes < header_bytes || bytes > list.bytes - position) return 0;
        if (bytes == sink_bytes && (command[magic_header ? 4 : 0] & 1) &&
            command[magic_header ? 5 : 1] == sink_id) sink = command;
        position += bytes;
    }
    if (!sink) return 0;
    const auto channel_offset = magic_header ? 0x130u : 0x128u;
    const auto channels = field<uint32_t>(sink, channel_offset);
    if (!channels || channels > 6) return 0;
    std::array<const int32_t *, 6> buffer{};
    for (uint32_t channel = 0; channel < channels; ++channel) {
        const auto index = field<int16_t>(sink, channel_offset + sizeof(uint32_t) + channel * sizeof(int16_t));
        if (index < 0) return 0;
        const uint64_t address = mix + uint64_t(index) * samples * sizeof(int32_t);
        if (address < mix || !windows_guest_readable(address, samples * sizeof(int32_t))) return 0;
        buffer[channel] = reinterpret_cast<const int32_t *>(address);
    }
    for (unsigned i = 0; i < samples; ++i) {
        int64_t left = buffer[0][i], right = channels > 1 ? buffer[1][i] : left;
        if (channels == 6) {
            const auto center = int64_t(buffer[2][i]) * 23167 + int64_t(buffer[3][i]) * 8224;
            left += (center + int64_t(buffer[4][i]) * 23167) >> 15;
            right += (center + int64_t(buffer[5][i]) * 23167) >> 15;
        }
        pcm[i * 2] = static_cast<int16_t>(std::clamp<int64_t>(left, -32768, 32767));
        pcm[i * 2 + 1] = static_cast<int16_t>(std::clamp<int64_t>(right, -32768, 32767));
    }
    return samples;
}

class PcmOutput {
public:
    explicit PcmOutput(unsigned rate)
    {
        library_ = LoadLibraryExW(L"winmm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library_) return;
        const auto open = resolve<decltype(&waveOutOpen)>("waveOutOpen");
        reset_ = resolve<decltype(&waveOutReset)>("waveOutReset");
        prepare_ = resolve<decltype(&waveOutPrepareHeader)>("waveOutPrepareHeader");
        unprepare_ = resolve<decltype(&waveOutUnprepareHeader)>("waveOutUnprepareHeader");
        write_ = resolve<decltype(&waveOutWrite)>("waveOutWrite");
        close_ = resolve<decltype(&waveOutClose)>("waveOutClose");
        position_ = resolve<decltype(&waveOutGetPosition)>("waveOutGetPosition");
        if (!open || !reset_ || !prepare_ || !unprepare_ || !write_ || !close_) return;
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, rate, rate * 4, 4, 16, 0};
        if (open(&output_, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            output_ = nullptr;
    }
    ~PcmOutput()
    {
        if (output_) {
            reset_(output_);
            for (auto &block : blocks_)
                if (block.header.dwFlags & WHDR_PREPARED) unprepare_(output_, &block.header, sizeof(WAVEHDR));
            close_(output_);
        }
        if (library_) FreeLibrary(library_);
    }
    bool enqueue(const Frame &pcm, size_t samples)
    {
        if (!output_) return false;
        auto &block = blocks_[next_];
        auto &header = block.header;
        if (header.dwFlags & WHDR_INQUEUE) return false;
        if ((header.dwFlags & WHDR_PREPARED) &&
            unprepare_(output_, &header, sizeof(header)) != MMSYSERR_NOERROR)
            return false;
        std::copy_n(pcm.data(), samples * 2, block.pcm.data());
        header = {};
        header.lpData = reinterpret_cast<char *>(block.pcm.data());
        header.dwBufferLength = static_cast<DWORD>(samples * 4);
        if (prepare_(output_, &header, sizeof(header)) != MMSYSERR_NOERROR ||
            write_(output_, &header, sizeof(header)) != MMSYSERR_NOERROR)
            return false;
        next_ = (next_ + 1) % blocks_.size();
        submitted_ += samples;
        return true;
    }

    bool pending_frames(uint64_t &pending) const noexcept
    {
        if (!position_ || !output_) return false;
        MMTIME time{};
        time.wType = TIME_SAMPLES;
        if (position_(output_, &time, sizeof(time)) != MMSYSERR_NOERROR) return false;
        const uint64_t played = time.wType == TIME_SAMPLES ? time.u.sample :
                                time.wType == TIME_BYTES ? time.u.cb / 4 : UINT64_MAX;
        if (played > submitted_) return false;
        pending = submitted_ - played;
        return true;
    }

    void reset() noexcept
    {
        if (output_ && reset_(output_) == MMSYSERR_NOERROR) submitted_ = 0;
    }

private:
    template<class Function>
    Function resolve(const char *name) { return reinterpret_cast<Function>(GetProcAddress(library_, name)); }

    struct Block { Frame pcm{}; WAVEHDR header{}; };
    HMODULE library_ = nullptr;
    decltype(&waveOutReset) reset_ = nullptr;
    decltype(&waveOutPrepareHeader) prepare_ = nullptr;
    decltype(&waveOutUnprepareHeader) unprepare_ = nullptr;
    decltype(&waveOutWrite) write_ = nullptr;
    decltype(&waveOutClose) close_ = nullptr;
    decltype(&waveOutGetPosition) position_ = nullptr;
    HWAVEOUT output_ = nullptr;
    std::array<Block, 8> blocks_{};
    size_t next_ = 0;
    uint64_t submitted_ = 0;
};

struct AudioWorker {
    void *objects[2]{};
    void *allocation = nullptr;
    void *thread = nullptr;
    HANDLE finish = nullptr, changed = nullptr;
    unsigned rate = 0, samples = 0;
    RenderMutex mutex{};
    bool raw_commands = false, effects = false;
    void *render_system = nullptr;
    uint64_t renders = 0, last_update = 0;
    bool updated = false;
    struct CapturedFrame { Frame pcm; size_t samples; };
    std::deque<CapturedFrame> catch_up;
    // The low bit is the guest's running state. The sequence also distinguishes
    // a stop/start pair that happens between two audio worker wakeups.
    std::atomic<uint64_t> run_state{0};
    void set_started(bool started) noexcept
    {
        const auto state = run_state.load(std::memory_order_relaxed);
        if (bool(state & 1) == started) return;
        run_state.store(state + 1, std::memory_order_release);
        SetEvent(changed);
    }
    ~AudioWorker()
    {
        if (finish) CloseHandle(finish);
        if (changed) CloseHandle(changed);
    }
};
std::mutex workers_lock;
std::map<void *, std::shared_ptr<AudioWorker>> workers;
std::mutex render_lock;
std::condition_variable frame_ready;

AudioWorker::CapturedFrame capture_frame(AudioWorker &worker, ChangeRenderer render, uint32_t &result)
{
    AudioCommands commands{};
    const auto saved_mutex = render_mutex;
    auto *saved_commands = active_commands;
    render_mutex = worker.mutex;
    generated_system = nullptr;
    active_commands = &commands;
    result = render(worker.objects[0], worker.objects[1]);
    active_commands = saved_commands;
    render_mutex = saved_mutex;

    AudioWorker::CapturedFrame frame{};
    if (!result) {
        if (generated_system) worker.render_system = generated_system;
        ++worker.renders;
        frame.samples = get_pcm(commands, frame.pcm, worker.rate, worker.samples, worker.raw_commands);
        frame_ready.notify_all();
    }
    return frame;
}

uint32_t update_audio(void *system, void *output, size_t output_size, void *performance,
                          size_t performance_size, const void *input, size_t input_size)
{
    using Update = uint32_t (*)(void *, void *, size_t, void *, size_t, const void *, size_t);
    const auto original = guest_function<Update>(update_symbol_outer);
    if (!original) return 0xf001;
    std::unique_lock lock(render_lock);
    std::shared_ptr<AudioWorker> selected, unassigned;
    unsigned available = 0;
    {
        const std::lock_guard registry_lock(workers_lock);
        for (const auto &[handle, worker] : workers) {
            if (worker->render_system == system) {
                selected = worker;
                break;
            }
            if (!worker->render_system) {
                ++available;
                unassigned = worker;
            }
        }
    }
    if (!selected && available == 1) {
        selected = std::move(unassigned);
        selected->render_system = system;
    }
    if (!selected || !selected->effects) {
        lock.unlock();
        return original(system, output, output_size, performance, performance_size, input, input_size);
    }
    // Both SDK command layouts take the outer Update path. A second
    // update can replace the new effect state before its first DSP block.
    auto &worker = *selected;
    if (worker.updated && worker.last_update == worker.renders) {
        using namespace std::chrono_literals;
        const auto rendered = [&] { return worker.last_update != worker.renders; };
        if ((worker.run_state.load(std::memory_order_acquire) & 1) && worker.catch_up.empty())
            frame_ready.wait_for(lock, 15ms, rendered);
        if (!rendered()) {
            constexpr size_t queue_limit = 8;
            if (worker.catch_up.size() >= queue_limit)
                frame_ready.wait_for(lock, 40ms, [&] { return worker.catch_up.size() < queue_limit; });
            if (const auto render = guest_function<ChangeRenderer>(execute_symbol)) {
                // Run the DSP before the next update can overwrite an effect's new-state bit.
                uint32_t result;
                auto frame = capture_frame(worker, render, result);
                if (frame.samples && worker.catch_up.size() < queue_limit)
                    worker.catch_up.push_back(std::move(frame));
            }
        }
    }
    const auto result = original(system, output, output_size, performance, performance_size, input, input_size);
    worker.updated = true;
    worker.last_update = worker.renders;
    return result;
}

struct AudioScheduling {
    HMODULE library = LoadLibraryExW(L"avrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HANDLE task = nullptr;
    BOOL (WINAPI *revert)(HANDLE) = nullptr;

    AudioScheduling() noexcept
    {
        if (!library) return;
        const auto set = reinterpret_cast<HANDLE (WINAPI *)(LPCWSTR, LPDWORD)>(GetProcAddress(library, "AvSetMmThreadCharacteristicsW"));
        revert = reinterpret_cast<decltype(revert)>(GetProcAddress(library, "AvRevertMmThreadCharacteristics"));
        DWORD index = 0;
        if (set && revert) task = set(L"Pro Audio", &index);
    }
    ~AudioScheduling()
    {
        if (task) revert(task);
        if (library) FreeLibrary(library);
    }
};

void run_audio(void *data)
{
    auto &worker = *static_cast<AudioWorker *>(data);
    const auto render = guest_function<ChangeRenderer>(execute_symbol);
    if (!render) return;
    render_mutex = worker.mutex;
    const AudioScheduling scheduling;
    const auto timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                             TIMER_MODIFY_STATE | SYNCHRONIZE);
    std::unique_ptr<WasapiOutput> stream;
    if (!GetEnvironmentVariableW(L"DM_HORIZON_WAVEOUT", nullptr, 0)) {
        stream = std::make_unique<WasapiOutput>(worker.rate, worker.samples);
        if (!*stream) stream.reset();
    }
    std::unique_ptr<PcmOutput> legacy;
    const auto use_legacy = [&] {
        stream.reset();
        legacy = std::make_unique<PcmOutput>(worker.rate);
        std::puts("[audio] Windows output uses waveOut");
        std::fflush(stdout);
    };
    if (!stream) use_legacy();
    else {
        std::printf("[audio] WASAPI shared event stream, %.2f ms period, target %u/%u frames\n",
                    stream->period_ms(), stream->target(), stream->capacity());
        std::fflush(stdout);
    }
    Frame pcm{};
    bool queued = false, heard = false;
    bool playing = false, audible = false, buffered = false;
    size_t staged = 0, offset = 0;
    const bool trace = GetEnvironmentVariableW(L"DM_HORIZON_AUDIO_TRACE", nullptr, 0) != 0;
    const bool latency_trace = GetEnvironmentVariableW(L"DM_HORIZON_LATENCY_TRACE", nullptr, 0) != 0;
    unsigned rendered = 0, decoded = 0, non_silent = 0;
    unsigned queue_rejections = 0, observations = 0, missed_periods = 0, staged_peak = 0;
    uint64_t pending_min = UINT64_MAX, pending_max = 0, pending_sum = 0;
    int64_t worst_interval = 0, previous_render = 0;
    LARGE_INTEGER frequency, counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    const auto period = int64_t(worker.samples) * frequency.QuadPart / worker.rate;
    if (latency_trace) {
        std::printf("[latency] qpc_hz=%lld audio_rate=%u audio_block_frames=%u\n",
                    frequency.QuadPart, worker.rate, worker.samples);
        std::fflush(stdout);
    }
    auto deadline = counter.QuadPart;
    const auto render_block = [&] {
        if (latency_trace) {
            QueryPerformanceCounter(&counter);
            if (previous_render) {
                const auto gap = counter.QuadPart - previous_render;
                worst_interval = std::max(worst_interval, gap);
                if (gap > period * 3 / 2) ++missed_periods;
            }
            previous_render = counter.QuadPart;
        }
        uint32_t result = 0;
        size_t samples = 0;
        {
            const std::lock_guard lock(render_lock);
            AudioWorker::CapturedFrame frame;
            if (worker.catch_up.empty()) {
                frame = capture_frame(worker, render, result);
            } else {
                frame = worker.catch_up.front();
                worker.catch_up.pop_front();
                frame_ready.notify_all();
            }
            pcm = frame.pcm;
            samples = frame.samples;
        }
        ++rendered;
        audible = false;
        if (samples) {
            audible = std::any_of(pcm.begin(), pcm.begin() + 2 * samples, [](auto sample) { return sample; });
            ++decoded;
            non_silent += audible;
        }
        if (trace && rendered % 400 == 0) {
            std::printf("[audio] SDK blocks %u, decoded %u, non-silent %u, last result %#x\n",
                        rendered, decoded, non_silent, result);
            std::fflush(stdout);
        }
        return samples;
    };
    const auto submitted = [&] {
        if (!queued || (audible && !heard)) {
            if (!queued) std::puts("[audio] Submitted SDK renderer PCM to Windows");
            if (audible && !heard) std::puts("[audio] Submitted non-silent SDK renderer PCM to Windows");
            std::fflush(stdout);
        }
        queued = true;
        heard |= audible;
    };
    const auto record_pending = [&](uint64_t pending) {
        ++observations;
        pending_min = std::min(pending_min, pending);
        pending_max = std::max(pending_max, pending);
        pending_sum += pending;
    };
    unsigned last_report = 0;
    const auto summarize = [&] {
        if (latency_trace && rendered / 400 > last_report) {
            last_report = rendered / 400;
            const double sample_ms = 1000.0 / worker.rate;
            const double worst_ms = worst_interval * 1000.0 / frequency.QuadPart;
            const char *output = stream ? "WASAPI" : "waveOut";
            if (observations) {
            std::printf("[latency] %s after write %.2f/%.2f/%.2f ms (min/mean/max, %u observations), rejected %u, render gaps >1.5 periods %u, max %.2f ms, staged max %.2f ms\n",
                            output, pending_min * sample_ms, pending_sum * sample_ms / observations,
                        pending_max * sample_ms, observations, queue_rejections, missed_periods, worst_ms, staged_peak * sample_ms);
            } else std::printf("[latency] %s playback position unavailable, rejected %u, render gaps >1.5 periods %u, max %.2f ms\n",
                               output, queue_rejections, missed_periods, worst_ms);
            std::fflush(stdout);
        queue_rejections = observations = missed_periods = staged_peak = 0;
            pending_min = UINT64_MAX;
            pending_max = pending_sum = 0;
            worst_interval = 0;
        }
    };
    unsigned writes = 0;
    uint64_t run_state = 0;
    for (;;) {
        if (WaitForSingleObject(worker.finish, 0) == WAIT_OBJECT_0) break;
        if (const auto current = worker.run_state.load(std::memory_order_acquire); current != run_state) {
            run_state = current;
            if (buffered) {
                if (legacy) legacy->reset();
                else if (!stream->reset()) use_legacy();
            }
            playing = buffered = false;
            staged = offset = previous_render = 0;
            QueryPerformanceCounter(&counter);
            deadline = counter.QuadPart;
        }
        if (!(run_state & 1)) {
            const HANDLE idle[]{worker.finish, worker.changed};
            if (WaitForMultipleObjects(2, idle, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) break;
            continue;
        }

        if (stream) {
            unsigned padding = 0;
            if (!stream->padding(padding)) {
                use_legacy();
                continue;
            }
            auto wanted = stream->target() - std::min(stream->target(), padding);
            while (wanted && worker.run_state.load(std::memory_order_acquire) == run_state) {
                if (!staged) {
                    const auto samples = render_block();
                    staged = worker.samples;
                    offset = 0;
                    std::fill(pcm.begin() + samples * 2, pcm.begin() + staged * 2, 0);
                }
                if (worker.run_state.load(std::memory_order_acquire) != run_state) break;
                const auto frames = std::min<size_t>(wanted, staged);
                if (!stream->write(std::span(pcm).subspan(offset * 2, frames * 2))) {
                    ++queue_rejections;
                    use_legacy();
                    break;
                }
                buffered = true;
                submitted();
                offset += frames;
                staged -= frames;
                wanted -= static_cast<unsigned>(frames);
                if (latency_trace) {
                    staged_peak = std::max(staged_peak, static_cast<unsigned>(staged));
                    if (++writes % 10 == 0 && stream->padding(padding)) record_pending(padding);
                }
                summarize();
            }
            if (!stream) continue;
            if (!playing && worker.run_state.load(std::memory_order_acquire) == run_state) {
                if (!stream->start()) {
                    use_legacy();
                    continue;
                }
                playing = true;
            }
            const HANDLE events[]{worker.finish, worker.changed, stream->ready_event()};
            const auto ready = WaitForMultipleObjects(3, events, FALSE, 100);
            if (ready == WAIT_OBJECT_0 || ready == WAIT_FAILED) break;
            continue;
        }

        if (const auto samples = render_block()) {
            if (worker.run_state.load(std::memory_order_acquire) != run_state) continue;
            if (legacy->enqueue(pcm, samples)) {
                buffered = true;
                uint64_t pending;
                if (latency_trace && rendered % 10 == 0 && legacy->pending_frames(pending)) record_pending(pending);
                submitted();
            } else if (latency_trace) ++queue_rejections;
        }
        summarize();
        QueryPerformanceCounter(&counter);
        const auto now = counter.QuadPart;
        deadline += period;
        if (deadline + period < now) deadline = now + period;
        if (deadline <= now) continue;
        const auto ticks_to_wait = deadline - now;
        const auto wait_100ns = (ticks_to_wait * 10000000 + frequency.QuadPart - 1) / frequency.QuadPart;
        LARGE_INTEGER due;
        due.QuadPart = -wait_100ns;
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
            const HANDLE events[]{worker.finish, worker.changed, timer};
            const auto ready = WaitForMultipleObjects(3, events, FALSE, INFINITE);
            if (ready == WAIT_OBJECT_0 || ready == WAIT_FAILED) break;
        } else if (WaitForSingleObject(worker.finish, static_cast<DWORD>((wait_100ns + 9999) / 10000)) != WAIT_TIMEOUT) {
            break;
        }
    }
    if (timer) CloseHandle(timer);
}

void create_audio_worker(void *handle, const Parameters &parameters)
{
    const unsigned rate = parameters[0], samples = parameters[1];
    const bool raw_commands = !windows_guest_symbol(generate_symbol) && windows_guest_symbol(generate_raw_symbol);
    const auto mutex = find_render_mutex(raw_commands ? update_symbol_outer : update_symbol);
    if ((rate != 48000 && rate != 32000) || !samples || samples > Frame{}.size() / 2 ||
        !mutex.lock || !mutex.unlock || (!raw_commands && !windows_guest_symbol(generate_symbol)) ||
        !guest_function<ChangeRenderer>(execute_symbol))
        return;
    const auto allocate = guest_function<void *(*)(size_t)>("malloc");
    const auto release = guest_function<void (*)(void *)>("free");
    using Create = uint32_t (*)(void *, void (*)(void *), void *, void *, size_t, int);
    const auto create = guest_function<Create>("_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi");
    const auto start = guest_function<void (*)(void *)>("_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE");
    if (!allocate || !release || !create || !start) return;
    auto worker = std::make_shared<AudioWorker>();
    std::memcpy(worker->objects, handle, sizeof(worker->objects));
    if (!worker->objects[0]) return;
    worker->rate = rate;
    worker->samples = samples;
    worker->mutex = mutex;
    worker->raw_commands = raw_commands;
    worker->effects = parameters[6] != 0;
    worker->finish = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    worker->changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!worker->finish || !worker->changed) return;
    constexpr size_t stack_size = 65536, page = 4096, thread_size = 0x200;
    worker->allocation = allocate(stack_size + page + thread_size);
    if (!worker->allocation) return;
    worker->thread = worker->allocation;
    std::memset(worker->thread, 0, thread_size);
    const auto stack = (reinterpret_cast<uintptr_t>(worker->allocation) + thread_size + page - 1) & ~(page - 1);
    if (create(worker->thread, run_audio, worker.get(), reinterpret_cast<void *>(stack), stack_size, 16)) {
        release(worker->allocation);
        return;
    }
    void *thread = worker->thread;
    {
        const std::lock_guard lock(workers_lock);
        const auto key = worker->objects[0];
        workers.emplace(key, std::move(worker));
    }
    start(thread);
    std::puts("[audio] Started guest-aware SDK renderer worker");
    std::fflush(stdout);
}

uint32_t audio_start(void *object, void *state)
{
    const auto original = guest_function<ChangeRenderer>(start_symbol);
    const auto result = original ? original(object, state) : 0xf001u;
    if (!result) {
        const std::lock_guard lock(workers_lock);
        if (auto item = workers.find(object); item != workers.end()) item->second->set_started(true);
    }
    return result;
}

uint32_t audio_stop(void *object, void *state)
{
    {
        const std::lock_guard lock(workers_lock);
        if (auto item = workers.find(object); item != workers.end()) item->second->set_started(false);
    }
    const auto original = guest_function<ChangeRenderer>(stop_symbol);
    return original ? original(object, state) : 0xf001u;
}

void audio_close(void *object, void *state)
{
    std::shared_ptr<AudioWorker> worker;
    {
        const std::lock_guard lock(workers_lock);
        if (auto item = workers.find(object); item != workers.end()) {
            worker = std::move(item->second);
            workers.erase(item);
        }
    }
    if (worker) {
        SetEvent(worker->finish);
        const auto wait = guest_function<void (*)(void *)>("_ZN2nn2os10WaitThreadEPNS0_10ThreadTypeE");
        const auto destroy = guest_function<void (*)(void *)>("_ZN2nn2os13DestroyThreadEPNS0_10ThreadTypeE");
        const auto release = guest_function<void (*)(void *)>("free");
        wait(worker->thread);
        destroy(worker->thread);
        release(worker->allocation);
    }
    if (const auto original = guest_function<void (*)(void *, void *)>(close_symbol)) original(object, state);
}

bool manual_parameters(const void *guest, Parameters &copy)
{
    // SDK 9+ puts the revision after the rendering device and execution mode.
    // Keep the extra word used by SDK 8 when the whole source is accessible.
    const auto address = reinterpret_cast<uint64_t>(guest);
    size_t bytes = sizeof(copy);
    if (!windows_guest_readable(address, bytes)) {
        bytes = 0x38;
        if (!windows_guest_readable(address, bytes)) return false;
    }
    std::memcpy(copy.data(), guest, bytes);
    copy[0x2c / 4] = 1; // CPU device.
    copy[0x30 / 4] = 1; // Manual execution.
    return true;
}

size_t audio_work_size(const void *guest)
{
    auto original = reinterpret_cast<size_t (*)(const void *)>(windows_guest_symbol(work_size_symbol));
    Parameters parameter{};
    if (!original || !manual_parameters(guest, parameter)) return 0;
    const auto bytes = original(parameter.data());
    std::printf("[audio] SDK CPU renderer work buffer %#zx\n", bytes);
    std::fflush(stdout);
    return bytes;
}

uint32_t audio_open(void *handle, void *event, const void *guest, void *work, size_t size)
{
    using Open = uint32_t (*)(void *, const void *, void *, size_t);
    using OpenWithEvent = uint32_t (*)(void *, void *, const void *, void *, size_t);
    const auto call = [&](const void *parameter) {
        if (event) {
            auto original = reinterpret_cast<OpenWithEvent>(windows_guest_symbol(open_event_symbol));
            return original ? original(handle, event, parameter, work, size) : 0xf001u;
        }
        auto original = reinterpret_cast<Open>(windows_guest_symbol(open_symbol));
        return original ? original(handle, parameter, work, size) : 0xf001u;
    };
    // Some SDK event overloads call the other form through the PLT.
    thread_local bool nested = false;
    if (nested) return call(guest);
    Parameters parameter{};
    if (!manual_parameters(guest, parameter)) return 0xcc01;
    nested = true;
    const auto result = call(parameter.data());
    nested = false;
    if (!result) {
        std::puts("[audio] Opened SDK CPU renderer");
        std::fflush(stdout);
        create_audio_worker(handle, parameter);
    }
    return result;
}

uint32_t audio_open_no_event(void *handle, const void *guest, void *work, size_t size)
{
    return audio_open(handle, nullptr, guest, work, size);
}

// The hardware C API normally opens hwopus. As in hle_codec.c, use the
// guest SDK's software decoder and keep its larger object out of the game's
// HardwareOpusDecoderType. Reserve the first 512 bytes of the work buffer
// for that state, preserving the alignment of the remaining decoder work.
constexpr size_t opus_state_size = 0x200;
struct HardwareOpus { void *state; };

size_t opus_size(int rate, int channels, int)
{
    const auto size = guest_function<size_t (*)(int, int)>("_ZN2nn5codec28GetOpusDecoderWorkBufferSizeEii");
    const auto bytes = size ? size(rate, channels) : 0;
    return bytes && bytes <= SIZE_MAX - opus_state_size ? bytes + opus_state_size : 0;
}

int opus_initialize(HardwareOpus *decoder, int rate, int channels, void *buffer, size_t bytes, int)
{
    const auto init = guest_function<int (*)(void *, int, int, void *, size_t)>(
        "_ZN2nn5codec21InitializeOpusDecoderEPNS0_15OpusDecoderTypeEiiPvm");
    if (!init || !buffer || bytes <= opus_state_size || !decoder) return 8;
    std::memset(buffer, 0, opus_state_size);
    const auto result = init(buffer, rate, channels, static_cast<std::byte *>(buffer) + opus_state_size,
                             bytes - opus_state_size);
    decoder->state = result ? nullptr : buffer;
    return result;
}

void opus_finalize(HardwareOpus *decoder)
{
    const auto finish = guest_function<void (*)(void *)>("_ZN2nn5codec19FinalizeOpusDecoderEPNS0_15OpusDecoderTypeE");
    if (decoder->state && finish) finish(decoder->state);
    decoder->state = nullptr;
}

void opus_reset(HardwareOpus *decoder)
{
    const auto reset = guest_function<void (*)(void *)>("_ZN2nn5codec16ResetOpusDecoderEPNS0_15OpusDecoderTypeE");
    if (decoder->state && reset) reset(decoder->state);
}

int opus_rate(const HardwareOpus *decoder)
{
    const auto rate = guest_function<int (*)(const void *)>("_ZN2nn5codec24GetOpusDecoderSampleRateEPKNS0_15OpusDecoderTypeE");
    return decoder->state && rate ? rate(decoder->state) : 0;
}

int opus_channels(const HardwareOpus *decoder)
{
    const auto channels = guest_function<int (*)(const void *)>("_ZN2nn5codec26GetOpusDecoderChannelCountEPKNS0_15OpusDecoderTypeE");
    return decoder->state && channels ? channels(decoder->state) : 0;
}

int opus_decode(HardwareOpus *decoder, size_t *consumed, int *samples, int16_t *out, size_t capacity,
                const void *packet, size_t bytes)
{
    using Decode = int (*)(void *, size_t *, int *, int16_t *, size_t, const void *, size_t);
    const auto decode = guest_function<Decode>("_ZN2nn5codec21DecodeOpusInterleavedEPNS0_15OpusDecoderTypeEPmPiPsmPKvm");
    return decoder->state && decode ? decode(decoder->state, consumed, samples, out, capacity, packet, bytes) : 4;
}

} // namespace

std::span<const HostImport> windows_audio_imports() noexcept
{
    static const std::array imports{
        HostImport{"_ZN2nn5codec36GetHardwareOpusDecoderWorkBufferSizeEiii", reinterpret_cast<uint64_t>(opus_size)},
        HostImport{"_ZN2nn5codec29InitializeHardwareOpusDecoderEPNS0_23HardwareOpusDecoderTypeEiiPvmi", reinterpret_cast<uint64_t>(opus_initialize)},
        HostImport{"_ZN2nn5codec27FinalizeHardwareOpusDecoderEPNS0_23HardwareOpusDecoderTypeE", reinterpret_cast<uint64_t>(opus_finalize)},
        HostImport{"_ZN2nn5codec24ResetHardwareOpusDecoderEPNS0_23HardwareOpusDecoderTypeE", reinterpret_cast<uint64_t>(opus_reset)},
        HostImport{"_ZN2nn5codec32GetHardwareOpusDecoderSampleRateEPKNS0_23HardwareOpusDecoderTypeE", reinterpret_cast<uint64_t>(opus_rate)},
        HostImport{"_ZN2nn5codec34GetHardwareOpusDecoderChannelCountEPKNS0_23HardwareOpusDecoderTypeE", reinterpret_cast<uint64_t>(opus_channels)},
        HostImport{"_ZN2nn5codec33DecodeOpusInterleavedWithHardwareEPNS0_23HardwareOpusDecoderTypeEPmPiPsmPKvm", reinterpret_cast<uint64_t>(opus_decode)},
        HostImport{work_size_symbol, reinterpret_cast<uint64_t>(audio_work_size)},
        HostImport{open_symbol, reinterpret_cast<uint64_t>(audio_open_no_event)},
        HostImport{open_event_symbol, reinterpret_cast<uint64_t>(audio_open)},
        HostImport{start_symbol, reinterpret_cast<uint64_t>(audio_start)},
        HostImport{stop_symbol, reinterpret_cast<uint64_t>(audio_stop)},
        HostImport{close_symbol, reinterpret_cast<uint64_t>(audio_close)},
        HostImport{setup_symbol, reinterpret_cast<uint64_t>(setup_commands)},
        HostImport{generate_symbol, reinterpret_cast<uint64_t>(generate_commands<CommandSpan, generate_symbol>)},
        HostImport{generate_raw_symbol, reinterpret_cast<uint64_t>(generate_commands<size_t, generate_raw_symbol>)},
        HostImport{update_symbol_outer, reinterpret_cast<uint64_t>(update_audio)},
    };
    return imports;
}
