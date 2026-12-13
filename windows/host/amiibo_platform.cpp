#include "amiibo_platform.h"
#include "horizon.h"

#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

struct EventBinding {
    const void *guest = nullptr;
    HANDLE event = nullptr;
    uint64_t id = 0;
};

SRWLOCK events_lock = SRWLOCK_INIT;
std::array<EventBinding, 16> events{};
uint64_t next_event = 1;

struct EventLock {
    EventLock() { AcquireSRWLockExclusive(&events_lock); }
    ~EventLock() { ReleaseSRWLockExclusive(&events_lock); }
};

using Path = std::filesystem::path;

std::string read(const Path &path, size_t limit)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open the Amiibo descriptor or application area");
    std::string text(limit + 1, '\0');
    file.read(text.data(), text.size());
    if (file.bad() || static_cast<size_t>(file.gcount()) > limit)
        throw std::runtime_error("Cannot read the Amiibo descriptor or application area");
    text.resize(static_cast<size_t>(file.gcount()));
    return text;
}

bool enable()
{
    return _putenv_s("PN_AMIIBO", "1") == 0 &&
           peanuts_amiibo_force("_ZN2nn3nfp10InitializeEv") != nullptr;
}

} // namespace

extern "C" {
static const amiibo_import amiibo_import_start __attribute__((section(".amiibo$a"), used)) = {};
static const amiibo_import amiibo_import_end __attribute__((section(".amiibo$z"), used)) = {};

const amiibo_import *windows_amiibo_imports(size_t *count)
{
    const auto start = reinterpret_cast<uintptr_t>(&amiibo_import_start) + sizeof(amiibo_import);
    const auto end = reinterpret_cast<uintptr_t>(&amiibo_import_end);
    *count = (end - start) / sizeof(amiibo_import);
    return reinterpret_cast<const amiibo_import *>(start);
}

void hle_bind_system_event(void *guest, int clear_mode)
{
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!event || !windows_attach_readable_event(guest, event, clear_mode)) {
        if (event) CloseHandle(event);
        LOG("[RED] Cannot bind the Amiibo system event");
        std::_Exit(42);
    }
    const EventLock lock;
    auto slot = std::ranges::find(events, guest, &EventBinding::guest);
    if (slot == events.end()) slot = std::ranges::find(events, static_cast<const void *>(nullptr), &EventBinding::guest);
    if (slot == events.end()) {
        CloseHandle(event);
        LOG("[RED] Cannot allocate an Amiibo event binding");
        std::_Exit(42);
    }
    if (slot->event) CloseHandle(slot->event);
    *slot = {guest, event, next_event++};
}

uint64_t hle_system_event_binding(const void *event)
{
    const EventLock lock;
    const auto slot = std::ranges::find(events, event, &EventBinding::guest);
    return slot == events.end() ? 0 : slot->id;
}

void hle_signal_system_event_binding(uint64_t id)
{
    if (!id) return;
    const EventLock lock;
    const auto slot = std::ranges::find(events, id, &EventBinding::id);
    if (slot != events.end()) SetEvent(slot->event);
}

void windows_release_amiibo_events()
{
    const EventLock lock;
    for (auto &slot : events) {
        if (slot.event) CloseHandle(slot.event);
        slot = {};
    }
}

int windows_write_amiibo_file(const char *directory, const char *name, const void *data, size_t size)
{
    // The descriptor's own directory is set by the launcher adapter.
    try {
        if (std::string_view(name).find_first_of("\\/") != std::string_view::npos) return 0;
        const auto file = Path(reinterpret_cast<const char8_t *>(directory)) / name;
        auto temporary = file;
        temporary += L".tmp-" + std::to_wstring(GetCurrentProcessId());
        const auto handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return 0;
        DWORD written = 0;
        const bool ok = WriteFile(handle, data, static_cast<DWORD>(size), &written, nullptr) && written == size &&
                        FlushFileBuffers(handle);
        CloseHandle(handle);
        if (ok && MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return 1;
        DeleteFileW(temporary.c_str());
    } catch (const std::exception &) {}
    LOG("[RED] Cannot write Amiibo application data");
    return 0;
}
} // extern "C"

bool windows_prepare_amiibo()
{
    constexpr wchar_t variable[] = L"DM_HORIZON_AMIIBO_DESCRIPTOR";
    const auto length = GetEnvironmentVariableW(variable, nullptr, 0);
    if (!length) return false;
    std::wstring setting(length, L'\0');
    const auto written = GetEnvironmentVariableW(variable, setting.data(), length);
    if (!written || written >= length) throw std::runtime_error("Cannot read the Amiibo descriptor path");
    setting.resize(written);
    const auto descriptor = std::filesystem::absolute(Path(setting));
    const auto directory = descriptor.parent_path();
    const auto directory_utf8 = directory.u8string();
    if (directory_utf8.size() >= 512) throw std::runtime_error("The Amiibo data directory is too long");
    const auto source = read(descriptor, 16384);
    std::string text;
    const auto current = directory / "common.txt";
    const bool has_persisted_state = std::filesystem::exists(current);
    if (has_persisted_state) text = read(current, 256) + '\n';
    for (size_t start = source.starts_with("\xef\xbb\xbf") ? 3 : 0; start < source.size();) {
        const auto end = source.find('\n', start);
        auto line = std::string_view(source).substr(start, end == source.npos ? source.npos : end - start);
        if (line.ends_with('\r')) line.remove_suffix(1);
        const bool from_file = line.starts_with("writes=") || line.starts_with("written=");
        if (!line.starts_with("dir=") && !line.starts_with("title=") &&
            (!from_file || !has_persisted_state)) {
            text.append(line);
            text += '\n';
        }
        if (end == source.npos) break;
        start = end + 1;
    }
    // Put the persisted application areas first, before any original areas in the descriptor.
    std::string areas;
    constexpr char hex[] = "0123456789abcdef";
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        const auto filename = entry.path().filename().u8string();
        if (filename.size() != 17 || !filename.starts_with(u8"area-") || !filename.ends_with(u8".bin")) continue;
        const auto access = std::string(reinterpret_cast<const char *>(filename.data()) + 5, 8);
        if (access.find_first_not_of(hex) != access.npos || entry.is_symlink()) continue;
        const auto bytes = read(entry.path(), 0xd8);
        if (bytes.size() != 0xd8) continue;
        areas += "area=" + access + ':';
        for (const unsigned char byte : bytes) {
            areas += hex[byte >> 4];
            areas += hex[byte & 15];
        }
        areas += '\n';
    }
    text = areas + text + "dir=" + reinterpret_cast<const char *>(directory_utf8.c_str()) + '\n';
    if (const auto *title = std::getenv("DM_GAME")) text += std::string("title=") + title + '\n';
    if (!enable() || !nxhost_peanuts_amiibo_place(text.c_str()))
        throw std::runtime_error("Invalid Amiibo descriptor");
    return true;
}

void test_windows_amiibo()
{
    if (!enable()) throw std::runtime_error("Cannot enable the Amiibo self-test");
    using State = uint32_t (*)();
    using Control = void (*)();
    using Device = std::array<uint32_t, 2>;
    using List = uint32_t (*)(Device *, int *, int);
    using DeviceCommand = uint32_t (*)(const Device *);
    using GetTag = uint32_t (*)(void *, const Device *);
    const auto initialize = reinterpret_cast<Control>(peanuts_amiibo_force("_ZN2nn3nfp10InitializeEv"));
    const auto finalize = reinterpret_cast<Control>(peanuts_amiibo_force("_ZN2nn3nfp8FinalizeEv"));
    const auto state = reinterpret_cast<State>(peanuts_amiibo_force("_ZN2nn3nfp8GetStateEv"));
    const auto list = reinterpret_cast<List>(peanuts_amiibo_force("_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii"));
    const auto start = reinterpret_cast<DeviceCommand>(peanuts_amiibo_force("_ZN2nn3nfp14StartDetectionERKNS0_12DeviceHandleE"));
    const auto device_state = reinterpret_cast<DeviceCommand>(peanuts_amiibo_force("_ZN2nn3nfp14GetDeviceStateERKNS0_12DeviceHandleE"));
    const auto tag_info = reinterpret_cast<GetTag>(peanuts_amiibo_force("_ZN2nn3nfp10GetTagInfoEPNS0_7TagInfoERKNS0_12DeviceHandleE"));
    if (!initialize || !finalize || !state || !list || !start || !device_state || !tag_info)
        throw std::runtime_error("Amiibo SDK import table is incomplete");
    initialize();
    Device device{};
    int count = 0;
    const auto descriptor = std::string("key=test\nid=0123456789abcdef\nuid=01020304050607\ndir=.\nmii=") +
                            std::string(0x58 * 2, '0') + '\n';
    std::array<uint8_t, 0x58> tag{};
    const bool found = state() == 1 && list(&device, &count, 1) == 0 && count == 1 && start(&device) == 0 &&
                       device_state(&device) == 1 && nxhost_peanuts_amiibo_place(descriptor.c_str()) == 1 &&
                       device_state(&device) == 2 && tag_info(tag.data(), &device) == 0 &&
                       tag[0] == 1 && tag[6] == 7 && tag[10] == 7;
    nxhost_peanuts_amiibo_remove();
    finalize();
    if (!found || state() != 0) throw std::runtime_error("Windows Amiibo detection self-test failed");
    std::puts("Windows virtual Amiibo initialization, detection, tag data and finalization passed");
}
