#include "nso_module.h"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-braces"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include "../../dm/host/fpslocker_plan.h"
#include "../../dm/host/fpslocker_rows.h"
#pragma clang diagnostic pop

#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

extern "C" int dm_movie_playing(void);

namespace {

constexpr uint64_t guest_page = 0x1000, key_size = 0x4000;
constexpr uint32_t breakpoint = 0xd43e0000; // brk #0xf000
constexpr uint64_t image_limit = 0x80000000;

using Table = std::unordered_map<std::string, std::string>;

std::filesystem::path sidecar(std::filesystem::path prefix, const char *suffix)
{
    return prefix += suffix;
}

uint64_t number(std::string_view input)
{
    int radix = 10;
    if (input.starts_with("0x")) {
        input.remove_prefix(2);
        radix = 16;
    }
    uint64_t value;
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), value, radix);
    if (error != std::errc{} || end != input.data() + input.size() || value > image_limit)
        throw std::runtime_error("Invalid number in NSO layout");
    return value;
}

int64_t displacement(std::string_view input)
{
    if (input.starts_with("-")) return -static_cast<int64_t>(number(input.substr(1)));
    return static_cast<int64_t>(number(input));
}

Table read_layout(const std::filesystem::path &file)
{
    std::ifstream input(file);
    if (!input) throw std::runtime_error("Cannot open NSO fixups.tsv");
    Table layout;
    std::string row;
    while (std::getline(input, row)) {
        const auto sep = row.find('\t');
        if (!row.starts_with("# ") || sep == row.npos || sep <= 2 ||
            !layout.emplace(row.substr(2, sep - 2), row.substr(sep + 1)).second)
            throw std::runtime_error("Malformed NSO fixups.tsv");
    }
    if (input.bad()) throw std::runtime_error("Cannot read NSO fixups.tsv");
    return layout;
}

bool fits(uint64_t offset, uint64_t size, uint64_t end)
{
    return offset <= end && size <= end - offset;
}

template<class T> T read(std::span<const std::byte> image, uint64_t offset)
{
    if (!fits(offset, sizeof(T), image.size())) throw std::runtime_error("NSO field outside image");
    T value;
    std::memcpy(&value, image.data() + offset, sizeof(value));
    return value;
}

template<class T> void write(std::span<std::byte> image, uint64_t offset, T value)
{
    if (!fits(offset, sizeof(T), image.size())) throw std::runtime_error("NSO write outside image");
    std::memcpy(image.data() + offset, &value, sizeof(value));
}

struct DynEntry { int64_t tag; uint64_t value; };
struct Rela { uint64_t location, info; int64_t addend; };
struct Symbol { uint32_t name; uint8_t info, other; uint16_t section; uint64_t value, size; };
static_assert(sizeof(Symbol) == 24);

std::vector<DynEntry> read_dynamic(std::span<const std::byte> image, uint64_t initialized_end)
{
    std::vector<DynEntry> entries;
    const auto mod = read<uint32_t>(image, 4);
    if (!mod) return entries;
    constexpr uint32_t mod0 = 0x30444f4d;
    if (!fits(mod, 8, initialized_end) || read<uint32_t>(image, mod) != mod0)
        throw std::runtime_error("Invalid NSO MOD0 header");
    const auto dyn = int64_t(mod) + read<int32_t>(image, uint64_t(mod) + 4);
    if (dyn < 0 || uint64_t(dyn) >= initialized_end)
        throw std::runtime_error("Invalid NSO dynamic table offset");

    for (uint64_t at = dyn; ; at += sizeof(DynEntry)) {
        if (!fits(at, sizeof(DynEntry), initialized_end) || entries.size() >= 1024)
            throw std::runtime_error("Unterminated NSO dynamic table");
        const auto entry = read<DynEntry>(image, at);
        if (!entry.tag) break;
        entries.push_back(entry);
    }
    return entries;
}

template<class T>
std::vector<T> read_table(std::span<const std::byte> image, uint64_t offset, uint64_t size)
{
    if (!size) return {};
    if (!offset || size % sizeof(T) || !fits(offset, size, image.size()))
        throw std::runtime_error("Invalid NSO dynamic table bounds");
    std::vector<T> table(size / sizeof(T));
    std::memcpy(table.data(), image.data() + offset, size);
    return table;
}

std::vector<GuestGate> read_gates(const std::filesystem::path &file, const std::byte *base,
                                  uint64_t front, uint64_t front_len,
                                  uint64_t back, uint64_t back_len, uint64_t text)
{
    std::ifstream input(file);
    if (!input) throw std::runtime_error("Cannot open NSO gates.tsv");
    std::vector<GuestGate> gates;
    std::string row;
    while (std::getline(input, row)) {
        std::array<std::string_view, 4> fields;
        auto rest = std::string_view(row);
        for (size_t i = 0; i < fields.size(); ++i) {
            const auto end = rest.find('\t');
            if ((end == rest.npos) != (i == fields.size() - 1))
                throw std::runtime_error("Malformed NSO gate table");
            fields[i] = rest.substr(0, end);
            if (end != rest.npos) rest.remove_prefix(end + 1);
        }
        const auto off = displacement(fields[0]);
        const auto arg = number(fields[2]), original = number(fields[3]);
        const auto kind = fields[1];
        GateKind tag;
        if (kind == "svc" && arg <= 0xffff) tag = GateKind::svc;
        else if ((kind == "cntpct" || kind == "cntvct") && arg < 32) tag = GateKind::counter;
        else if (kind == "spin") tag = GateKind::spin;
        else if (kind == "obs") tag = GateKind::observation;
        else throw std::runtime_error("Invalid Windows NSO gate kind or argument");
        const bool in_front = off < 0 && off >= -static_cast<int64_t>(front) &&
                              fits(front + off, sizeof(uint32_t), front_len);
        const bool in_back = off >= static_cast<int64_t>(back) &&
                             fits(off - back, sizeof(uint32_t), back_len);
        if (off % 4 || original % 4 || original >= text || !(in_front || in_back))
            throw std::runtime_error("Windows NSO gate outside patch code");
        uint32_t word;
        std::memcpy(&word, base + off, sizeof(word));
        if (word != breakpoint) throw std::runtime_error("Windows NSO gate is not a breakpoint");
        gates.push_back({off, original, tag, static_cast<uint32_t>(arg)});
    }
    if (input.bad()) throw std::runtime_error("Cannot read NSO gates.tsv");
    std::ranges::sort(gates, {}, &GuestGate::offset);
    for (size_t i = 1; i < gates.size(); ++i)
        if (gates[i - 1].offset == gates[i].offset) throw std::runtime_error("Duplicate Windows NSO gate");
    return gates;
}

void protect(std::byte *address, uint64_t size, DWORD permission)
{
    if (!size) return;
    DWORD previous;
    if (!VirtualProtect(address, size, permission, &previous))
        throw std::system_error(GetLastError(), std::system_category(), "Lock NSO segment permissions");
    if (permission == PAGE_EXECUTE_READ && !FlushInstructionCache(GetCurrentProcess(), address, size))
        throw std::system_error(GetLastError(), std::system_category(), "Flush NSO instructions");
}

} // namespace

struct NsoModule::Dynamic {
    std::array<uint64_t, 38> tags{};
    std::vector<std::string_view> needed;
    std::string module_name;
    std::string_view soname;
    std::span<const std::byte> strings;
    std::vector<Symbol> symbols;
    std::unordered_map<std::string_view, uint64_t> exports;
    std::vector<Rela> relocations, plt;
    std::vector<uint64_t> relr;
    std::vector<void (*)()> initializers;

    std::string_view name(uint64_t offset) const
    {
        if (offset >= strings.size()) throw std::runtime_error("Invalid NSO symbol name offset");
        const auto *start = reinterpret_cast<const char *>(strings.data() + offset);
        const auto *end = static_cast<const char *>(std::memchr(start, 0, strings.size() - offset));
        if (!end) throw std::runtime_error("Unterminated NSO symbol name");
        return {start, static_cast<size_t>(end - start)};
    }
};

bool GuestRegion::contains(uint64_t start, uint64_t length) const noexcept
{
    return start >= address && fits(start - address, length, size);
}

struct NsoModule::FrameClock {
    uint64_t *pair = nullptr;
    fpw_rows rows{};
    fpw_step_filter filter{};
    std::chrono::steady_clock::time_point last{};
    bool trace = std::getenv("DM_HORIZON_TIMING") != nullptr;
    unsigned samples = 0;
    double measured_seconds = 0, published_seconds = 0;
};

// The elapsed-step stub accumulates simulated seconds in the shared
// FPS_STATE page. Sample it independently of the host-driven clock.
struct NsoModule::ElapsedTrace {
    bool fixed = false;
    uint64_t *counter;
    std::chrono::steady_clock::time_point last{};
    double previous = 0;
    unsigned frames = 0;

    void record() noexcept
    {
        if (frames++ % 120) return;
        const auto now = std::chrono::steady_clock::now();
        const auto seconds = std::bit_cast<double>(std::atomic_ref(*counter).load(std::memory_order_relaxed));
        if (frames > 1) {
            const double elapsed = std::chrono::duration<double>(now - last).count();
            std::printf("[timing] Elapsed step at present %u: %.4f s wall, %.4f s game over 120 intervals\n",
                        frames, elapsed, seconds - previous);
        }
        previous = seconds;
        last = now;
    }
};

unsigned NsoModule::present_interval(unsigned requested) noexcept
{
    if (frame_clock_) return 1;
    if (!movie_flag_) return requested;

    // Match fps_limit_wait for elapsed-step games. Their fixed cinematics
    // consume one picture per guest update, independent of generated frames.
    const uint32_t movie = dm_movie_playing();
    const bool fixed = movie || std::atomic_ref(*fixed_step_).load(std::memory_order_relaxed);
    std::atomic_ref(*movie_flag_).store(movie, std::memory_order_relaxed);
    if (elapsed_trace_ && elapsed_trace_->fixed != fixed) {
        elapsed_trace_->fixed = fixed;
        std::printf("[timing] Fixed cinematic pacing %s at present %u\n",
                    fixed ? "on (30 Hz)" : "off", elapsed_trace_->frames);
    }
    return fixed ? 2u : requested;
}

void NsoModule::record_presented_frame() noexcept
{
    if (elapsed_trace_) elapsed_trace_->record();
    for (auto *field : frame_limits_) {
        const std::atomic_ref value(*field);
        if (value.load(std::memory_order_relaxed) != frame_limit_value_)
            value.store(frame_limit_value_, std::memory_order_relaxed);
    }
    if (!frame_clock_) return;
    auto &clock = *frame_clock_;
    const auto now = std::chrono::steady_clock::now();
    const double elapsed = clock.last.time_since_epoch().count() ?
        std::chrono::duration<double>(now - clock.last).count() : 0;
    clock.last = now;
    double filtered;
    if (!fpw_step_filter_push(&clock.filter, elapsed, &filtered)) return;
    fpw_apply_context_storage(&clock.rows, 0, reinterpret_cast<uint64_t>(clock.pair), 60, elapsed, filtered,
        [](uint64_t address, void *out, size_t bytes) {
            if (bytes != sizeof(uint64_t)) return 0;
            const auto pair = std::atomic_ref(*reinterpret_cast<uint64_t *>(address)).load(std::memory_order_relaxed);
            std::memcpy(out, &pair, bytes);
            return 1;
        }, nullptr, nullptr, [](uint64_t address, uint64_t pair) {
            std::atomic_ref(*reinterpret_cast<uint64_t *>(address)).store(pair, std::memory_order_release);
        });
    if (clock.trace) {
        const auto pair = std::atomic_ref(*clock.pair).load(std::memory_order_relaxed);
        clock.measured_seconds += elapsed;
        clock.published_seconds += std::bit_cast<float>(static_cast<uint32_t>(pair >> 32));
        if (++clock.samples == 120) {
            std::printf("[timing] Real-time frame clock over %u samples: %.3f s measured, %.3f s published\n",
                        clock.samples, clock.measured_seconds, clock.published_seconds);
            clock.samples = 0;
            clock.published_seconds = clock.measured_seconds = 0;
        }
    }
}

NsoModule::NsoModule(const std::filesystem::path &prefix, uint64_t teb_tls_offset, std::span<std::byte> reservation)
{
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    if (system.dwPageSize != guest_page)
        throw std::runtime_error("The Windows NSO loader needs 4 KiB host pages");
    const auto layout = read_layout(sidecar(prefix, ".fixups.tsv"));
    const auto get = [&](const char *key) {
        const auto entry = layout.find(key);
        return entry == layout.end() ? uint64_t{0} : number(entry->second);
    };
    if (get("TARGET_WINDOWS") != 1 || get("TARGET_ANDROID"))
        throw std::runtime_error("The NSO must be rewritten with --target windows");
    const auto patch = displacement(layout.at("PATCH_OFF"));
    const uint64_t text = get("TEXT_END"), ro = get("RO_OFF"), data = get("DATA_OFF");
    const uint64_t key = get("KEY_PAGE_OFF");
    const auto file = sidecar(prefix, ".patched.bin");
    const uint64_t size = std::filesystem::file_size(file);
    if (!patch || !text || text % 4 || text > ro || ro > data || data > key ||
        patch % guest_page || ro % guest_page || data % guest_page || key % key_size ||
        get("KEY_PAGE_SIZE") != key_size || size >= image_limit)
        throw std::runtime_error("Invalid Windows NSO segment layout");

    const bool front_patches = patch < 0;
    const uint64_t front = front_patches ? -patch : 0;
    const uint64_t back = front_patches ? get("BACK_OFF") : patch;
    const uint64_t initialized = front_patches ? get("FILE_IMAGE_LEN") : key;
    const uint64_t image_size = front_patches ? get("IMAGE_SIZE") : size;
    const uint64_t tail = front_patches ? get("BACK_LEN") : (back <= size ? size - back : 0);
    if (size < initialized || image_size + front >= image_limit || data > initialized ||
        !fits(key, key_size, image_size) || (front_patches && initialized % key_size) ||
        (!front_patches && (!fits(key, key_size, back) || back > size)) ||
        (front_patches && (tail > size - initialized || size - initialized - tail > front ||
                 initialized > key || (tail && (!fits(key, key_size, back) || back % key_size ||
                 back + tail != image_size)))) ||
        (!tail && front_patches && back))
        throw std::runtime_error("Invalid Windows NSO patch layout");
    const uint64_t front_len = front_patches ? size - initialized - tail : 0;
    const uint64_t first_part = front_patches ? initialized : size;
    std::unique_ptr<fpw_plan> frame_plan;
    fpl_rows frame_limits{};
    if (prefix.filename() == L"main") {
        if (const auto *target = std::getenv("DM_FPS_TARGET"); target &&
            (!std::strcmp(target, "60") || !std::strcmp(target, "30"))) {
            const auto build = layout.find("BUILD_ID");
            if (build != layout.end() &&
                fpl_parse(std::getenv("DM_FPS_LOCK_ROWS"), build->second.c_str(), &frame_limits) < 0)
                throw std::runtime_error("Malformed engine frame-limit rows for the Windows NSO");
            frame_limit_value_ = *target == '3' ? 0x0101 : 0;
        }
        if (const auto *spec = std::getenv("DM_HORIZON_FPS_PLAN"); spec && *spec) {
            const auto build = layout.find("BUILD_ID");
            frame_plan = std::make_unique<fpw_plan>();
            frame_clock_ = std::make_unique<FrameClock>();
            if (build == layout.end() || fpw_plan_parse(spec, build->second.c_str(), frame_plan.get()) <= 0 ||
                !frame_plan->clock || !frame_plan->aux ||
                fpw_parse(std::getenv("DM_HORIZON_FPS_MEMORY"), build->second.c_str(), &frame_clock_->rows) != 1)
                throw std::runtime_error("No verified real-time frame clock for this Windows NSO build");
            const auto &row = frame_clock_->rows.row[0];
            if (row.kind != 13 || !row.aux || row.offset || row.a <= 0 || row.b <= 0)
                throw std::runtime_error("Unsupported Windows real-time frame clock data row");
            unsigned data_words = 0;
            std::unordered_set<uint64_t> code_words;
            for (const auto &word : std::span(frame_plan->row).first(frame_plan->n)) {
                if (word.where == 'd' && (word.off == 0 || word.off == 4)) {
                    const auto bit = 1u << (word.off / 4);
                    const auto initial = std::bit_cast<float>(word.word);
                    if ((data_words & bit) || !std::isfinite(initial) || initial <= 0)
                        throw std::runtime_error("Invalid initial Windows real-time frame clock data");
                    data_words |= bit;
                } else if (word.where != 'm' || !fits(word.off, 4, text) ||
                           (word.op != 'w' && (word.op != 'p' || word.arg)) || !code_words.insert(word.off).second) {
                    throw std::runtime_error("Unsupported Windows real-time frame clock patch row");
                }
            }
            if (data_words != 3) throw std::runtime_error("Missing Windows real-time frame clock data words");
        }
    }
    text_ = text;
    data_ = data;
    initialized_ = initialized;
    key_ = key;
    front_ = front;
    front_length_ = front_len;
    back_ = back;
    back_length_ = tail;
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open NSO patched.bin");
    const uint64_t mapped_size = (image_size + front + guest_page - 1) & ~(guest_page - 1);
    allocation_size_ = mapped_size + (frame_plan ? FPW_AUX_PAGE : 0);
    if (allocation_size_ > reservation.size()) throw std::runtime_error("Windows NSO code region is full");
    allocation_ = VirtualAlloc(reservation.data(), allocation_size_, MEM_COMMIT, PAGE_READWRITE);
    if (!allocation_) throw std::system_error(GetLastError(), std::system_category(), "Map Windows NSO");
    base_ = static_cast<std::byte *>(allocation_) + front;
    try {
        auto copy = [&](void *dst, uint64_t count) {
            if (count && !input.read(static_cast<char *>(dst), count))
                throw std::runtime_error("Truncated NSO patched.bin");
        };
        copy(base_, first_part);
        if (front_patches) {
            copy(allocation_, front_len);
            if (tail) copy(base_ + back, tail);
        }
        // The rewriter emits this page only for a build with FRAME_STEP sites.
        // The view-size stub reads scale even when the original clock is selected.
        if (const auto state = get("FPS_STATE_OFF")) {
            if (prefix.filename() != L"main" || state != key + key_size ||
                !fits(state, key_size, tail ? back : image_size))
                throw std::runtime_error("Invalid Windows NSO frame step page");
            const std::span page(base_ + state, key_size);
            float scale = 1.f;
            if (const auto *value = std::getenv("DM_RENDER_SCALE"); get("RENDER_SCALE") && value && *value) {
                if (!std::strcmp(value, "native")) {
                    if (!get("NATIVE_VIEW"))
                        throw std::runtime_error("Prepare the game again to enable native view dimensions");
                    scale = -1.f;
                    std::printf("[graphics] Native view extents requested\n");
                } else {
                    const bool fixed = std::strncmp(value, "fixed:", 6) == 0;
                    if (fixed && !get("FIXED_VIEW"))
                        throw std::runtime_error("Prepare the game again to enable fixed view scaling");
                    if (fixed) value += 6;
                    const auto end = value + std::strlen(value);
                    const auto parsed = std::from_chars(value, end, scale);
                    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(scale) ||
                        scale < 0.5f || scale > 1.f)
                        throw std::runtime_error("Invalid Windows render scale");
                    std::printf("[graphics] %s scale factor %.6g\n", fixed ? "Fixed view" : "View", scale);
                    if (fixed) scale = -scale;
                }
            }
            write(page, 0x10, scale);
            const auto *elapsed = std::getenv("DM_FPS_ELAPSED_STEP");
            const auto *target = std::getenv("DM_FPS_TARGET");
            if (!frame_plan && elapsed && !std::strcmp(elapsed, "1") && target &&
                (!std::strcmp(target, "30") || !std::strcmp(target, "60"))) {
                write(page, 0, *target == '3' ? 30.0f : 60.0f);
                write(page, 0x3c, uint32_t{1});
                movie_flag_ = reinterpret_cast<uint32_t *>(page.data() + 4);
                fixed_step_ = reinterpret_cast<uint32_t *>(page.data() + 0x24);
                if (std::getenv("DM_HORIZON_TIMING")) {
                    elapsed_trace_ = std::make_unique<ElapsedTrace>();
                    elapsed_trace_->counter = reinterpret_cast<uint64_t *>(page.data() + 0x18);
                }
                std::printf("[timing] Enabled elapsed frame step at %s FPS\n", target);
            }
        }
        // A direct extra-vsyncs row belongs to the game's controller, which
        // still chooses its own update and present interval on the next frame.
        for (const auto &row : std::span(frame_limits.row).first(frame_limits.n)) {
            if (row.kind != FPL_EXTRA_VSYNCS_U8 || row.ptr_off || row.copies != 1) continue;
            if (row.field % std::atomic_ref<uint16_t>::required_alignment ||
                row.field < data || !fits(row.field, sizeof(uint16_t), key))
                throw std::runtime_error("Engine frame-limit row requires an aligned pair in writable Windows NSO data");
            frame_limits_.push_back(reinterpret_cast<uint16_t *>(base_ + row.field));
        }
        if (!frame_limits_.empty())
            std::printf("[timing] Enabled %zu build-matched engine frame-limit rows at %d FPS\n",
                        frame_limits_.size(), frame_limit_value_ ? 30 : 60);
        if (frame_plan) {
            const auto data_offset = mapped_size - front;
            frame_clock_->pair = std::construct_at(reinterpret_cast<uint64_t *>(base_ + data_offset), 0);
            if (fpw_plan_apply(frame_plan.get(), reinterpret_cast<uint8_t *>(base_), text,
                               0, data_offset, 0) != static_cast<int>(frame_plan->n))
                throw std::runtime_error("Windows real-time frame clock instructions did not match the verified build");
            std::puts("[timing] Enabled the verified Windows real-time frame clock at a 60 FPS cap");
        }
        dynamic_ = std::make_unique<Dynamic>();
        auto &dyn = *dynamic_;
        const auto filename = prefix.filename().u8string();
        dyn.module_name.assign(reinterpret_cast<const char *>(filename.data()), filename.size());
        const std::span<const std::byte> image(base_, initialized);
        const auto entries = read_dynamic(image, initialized);
        for (const auto &entry : entries)
            if (entry.tag > 1 && entry.tag < static_cast<int64_t>(dyn.tags.size())) dyn.tags[entry.tag] = entry.value;
        const auto &t = dyn.tags;
        if (t[17] || (t[9] && t[9] != sizeof(Rela)) ||
            (t[37] && t[37] != sizeof(uint64_t)) || (t[2] && t[20] != 7))
            throw std::runtime_error("Unsupported NSO relocation record format");
        dyn.relocations = read_table<Rela>(image, t[7], t[8]);
        dyn.plt = read_table<Rela>(image, t[23], t[2]);
        dyn.relr = read_table<uint64_t>(image, t[36], t[35]);
        if (t[5]) {
            if (t[5] >= initialized || (t[10] && !fits(t[5], t[10], initialized)))
                throw std::runtime_error("Invalid NSO string table");
            dyn.strings = image.subspan(t[5], t[10] ? t[10] : initialized - t[5]);
        }
        if (t[6]) {
            if (dyn.strings.empty() || (t[11] && t[11] != sizeof(Symbol)))
                throw std::runtime_error("Invalid NSO symbol table");
            if (t[4] && !fits(t[4], 8, initialized)) throw std::runtime_error("Invalid NSO symbol hash");
            const auto size = t[4] ? uint64_t(read<uint32_t>(image, t[4] + 4)) * sizeof(Symbol)
                                    : t[5] > t[6] ? t[5] - t[6] : 0;
            if (!size) throw std::runtime_error("Missing NSO symbol table size");
            dyn.symbols = read_table<Symbol>(image, t[6], size);
            for (const auto &symbol : dyn.symbols) {
                const auto visibility = symbol.other & 3;
                if (!symbol.section || !symbol.name || !(symbol.info >> 4) || visibility == 1 || visibility == 2)
                    continue;
                // Linker boundary symbols such as end can name one byte past
                // the guest image. A symbol with storage must still fit.
                if (symbol.section != 0xfff1 && !fits(symbol.value, symbol.size, key))
                    throw std::runtime_error("NSO symbol outside its image");
                const uint64_t address = symbol.section == 0xfff1 ? symbol.value
                    : reinterpret_cast<uint64_t>(base_) + symbol.value;
                dyn.exports.try_emplace(dyn.name(symbol.name), address);
            }
        }
        for (const auto &entry : entries)
            if (entry.tag == 1) dyn.needed.push_back(dyn.name(entry.value));
        if (t[14]) dyn.soname = dyn.name(t[14]);
        const std::array<const char *, 5> names{"KEY_K18_IDX", "KEY_KTLS_IDX", "KEY_KTLR_IDX",
                                                "KEY_KGATE_IDX", "KEY_TEB_TLS_IDX"};
        const std::array<uint64_t, 5> values{0, 8, 16, 24, teb_tls_offset};
        std::array<uint64_t, 5> seen{};
        for (size_t i = 0; i < names.size(); ++i) {
            const auto slot = number(layout.at(names[i]));
            if (slot >= key_size / 8 || std::find(seen.begin(), seen.begin() + i, slot) != seen.begin() + i)
                throw std::runtime_error("Invalid Windows NSO thread slot key");
            seen[i] = slot;
            write({base_ + key, key_size}, slot * 8, values[i]);
        }
        gates_ = read_gates(sidecar(prefix, ".gates.tsv"), base_, front, front_len, back, tail, text);
        protect(base_, ro, PAGE_EXECUTE_READ);
        protect(base_ + ro, data - ro, PAGE_READONLY);
        protect(base_ + key, key_size, PAGE_READONLY);
        if (front_len) protect(static_cast<std::byte *>(allocation_), front_len, PAGE_EXECUTE_READ);
        if (tail) protect(base_ + back, tail, PAGE_EXECUTE_READ);
        auto address = reinterpret_cast<uint64_t>(base_);
        regions_ = {{{address, ro, 3, 5}, {address + ro, data - ro, 3, 1},
                     {address + data, key - data, 4, 3}}};
    } catch (...) {
        VirtualFree(allocation_, allocation_size_, MEM_DECOMMIT);
        throw;
    }
}

NsoModule::~NsoModule() { VirtualFree(allocation_, allocation_size_, MEM_DECOMMIT); }

const GuestGate *NsoModule::gate_at(const void *pc) const noexcept
{
    const auto address = reinterpret_cast<uintptr_t>(pc);
    const auto origin = reinterpret_cast<uintptr_t>(base_);
    if ((address >= origin ? address - origin : origin - address) >= image_limit) return nullptr;
    const auto offset = address >= origin ? int64_t(address - origin) : -int64_t(origin - address);
    const auto at = std::ranges::lower_bound(gates_, offset, {}, &GuestGate::offset);
    return at != gates_.end() && at->offset == offset ? &*at : nullptr;
}

std::optional<int64_t> NsoModule::code_offset(uint64_t address) const noexcept
{
    const auto base = reinterpret_cast<uint64_t>(base_);
    if (address < base) {
        const auto offset = base - address;
        if (offset <= front_ && front_ - offset < front_length_) return -static_cast<int64_t>(offset);
        return std::nullopt;
    }
    const auto offset = address - base;
    if (offset < text_ || (offset >= back_ && offset - back_ < back_length_))
        return static_cast<int64_t>(offset);
    return std::nullopt;
}

bool NsoModule::has_name(std::string_view name) const noexcept
{
    return name == dynamic_->module_name || (!dynamic_->soname.empty() && name == dynamic_->soname);
}

std::string_view NsoModule::name() const noexcept { return dynamic_->module_name; }

uint64_t NsoModule::export_address(std::string_view name) const noexcept
{
    auto hit = dynamic_->exports.find(name);
    return hit == dynamic_->exports.end() ? 0 : hit->second;
}

std::span<const std::string_view> NsoModule::dependencies() const noexcept { return dynamic_->needed; }

void NsoModule::link(std::span<NsoModule *const> modules, std::span<const HostImport> host_imports)
{
    auto &dyn = *dynamic_;
    std::span<std::byte> image(base_, key_);
    const auto base = reinterpret_cast<uint64_t>(base_);
    const auto relative = [&](uint64_t addend) {
        if (addend > key_) throw std::runtime_error("NSO relative relocation outside its image");
        return base + addend;
    };
    const auto lookup = [&](uint64_t id) -> uint64_t {
        if (!id) return 0;
        if (id >= dyn.symbols.size()) throw std::runtime_error("Invalid NSO relocation symbol");
        const auto &symbol = dyn.symbols[id];
        const auto name = symbol.name ? dyn.name(symbol.name) : std::string_view{};
        for (const auto &import : host_imports)
            if (name == import.name) return import.address;
        if (symbol.section) return symbol.section == 0xfff1 ? symbol.value : relative(symbol.value);
        for (const auto *module : modules) {
            const auto &table = module->dynamic_->exports;
            auto found = table.find(name);
            if (found != table.end()) return found->second;
        }
        if (symbol.info >> 4 == 2) return 0;  // STB_WEAK
        throw std::runtime_error("Unresolved Windows NSO import: " + std::string(name));
    };
    const auto store = [&](uint64_t where, uint64_t value) {
        if (where < data_ || where % sizeof(uint64_t))
            throw std::runtime_error("NSO relocation outside writable data");
        write(image, where, value);
    };
    for (const auto *table : {&dyn.relocations, &dyn.plt}) {
        for (const auto &entry : *table) {
            const auto symbol = entry.info >> 32;
            const auto type = static_cast<uint32_t>(entry.info);
            switch (type) {
            case 0: break; // R_AARCH64_NONE
            case 257: case 1025: // ABS64, GLOB_DAT
                store(entry.location, lookup(symbol) + entry.addend);
                break;
            case 1026: // JUMP_SLOT
                store(entry.location, lookup(symbol));
                break;
            case 1027: // RELATIVE
                if (symbol) throw std::runtime_error("Unexpected symbol in NSO relative relocation");
                store(entry.location, relative(static_cast<uint64_t>(entry.addend)));
                break;
            default: throw std::runtime_error("Unsupported AArch64 relocation " + std::to_string(type));
            }
        }
    }
    uint64_t cursor = 0;
    for (const auto entry : dyn.relr) {
        if (!(entry & 1)) {
            store(entry, relative(read<uint64_t>(image, entry)));
            cursor = entry + sizeof(uint64_t);
        } else {
            if (!cursor || cursor > image.size()) throw std::runtime_error("Invalid NSO packed relocation");
            for (unsigned bit = 1; bit < 64; ++bit) {
                if (!(entry & (uint64_t{1} << bit))) continue;
                const auto where = cursor + (bit - 1) * sizeof(uint64_t);
                store(where, relative(read<uint64_t>(image, where)));
            }
            cursor += 63 * sizeof(uint64_t);
        }
    }
    const auto remember_initializer = [&](uint64_t address) {
        if (address == 0 || address == UINT64_MAX) return;
        for (const auto *module : modules) {
            const auto start = reinterpret_cast<uint64_t>(module->base_);
            if (address >= start && address - start < module->text_ && !(address & 3)) {
                dyn.initializers.push_back(reinterpret_cast<void (*)()>(address));
                return;
            }
        }
        throw std::runtime_error("NSO initializer outside executable text");
    };
    if (dyn.tags[12]) {
        // The Horizon module's DT_INIT wrapper walks its own init array.
        remember_initializer(relative(dyn.tags[12]));
    } else {
        for (const auto address : read_table<uint64_t>(image.first(initialized_), dyn.tags[25], dyn.tags[27]))
            remember_initializer(address);
    }
}

void NsoModule::initialize() const
{
    for (const auto entry : dynamic_->initializers) entry();
}
