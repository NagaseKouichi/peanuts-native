#include "guest_code.h"
#include "audio_out.h"
#include "amiibo_platform.h"
#include "graphics_bridge.h"
#include "hid_input.h"
#include "hipc.h"
#include "horizon.h"
#include "linear_write_watch.h"
#include "nvn_d3d12.h"
#include "compact_positions.h"
#include "packed_vertices.h"
#include "projected_positions.h"
#include "upload_cache.h"
extern "C" {
#include "nvn_tex.h"
}
#include "nvn_obj.h"
#include "sprite_preview.h"
#include "selftest_bounded_constants_dxil.h"
#include "selftest_compute_dxil.h"
#include "selftest_read_storage_dxil.h"
#include "selftest_write_image_dxil.h"
#include "selftest_fragment_dxil.h"
#include "selftest_feedback_dxil.h"
#include "selftest_dimensions_dxil.h"
#include "selftest_vertex_dxil.h"
#include "selftest_color_dxil.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <future>
#include <thread>
#include <vector>

extern "C" {
extern const unsigned char nx_guest_fixture_begin[];
extern const unsigned char nx_guest_fixture_end[];
}

int windows_launcher_input(DWORD launcher_pid);

namespace {

void test_service_ipc(bool android_layout, bool device_only)
{
    wchar_t temp[MAX_PATH]{}, name[MAX_PATH]{};
    const auto temp_length = GetTempPathW(MAX_PATH, temp);
    if (!temp_length || temp_length >= MAX_PATH ||
        !GetTempFileNameW(temp, L"nxs", 0, name) || !DeleteFileW(name) || !CreateDirectoryW(name, nullptr))
        throw std::runtime_error("Cannot create the save IPC test directory");
    struct TestDirectory {
        std::filesystem::path path;
        ~TestDirectory()
        {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } root{name};
    const auto main_save = root.path / "0100000000000000";
    const auto device = android_layout ? (device_only ? main_save : root.path / "0100000000000000_device")
                                       : root.path / "device";
    std::filesystem::create_directories(std::filesystem::path(device.wstring() + L".nx-old") / "last-commit");
    std::filesystem::create_directories(std::filesystem::path(device.wstring() + L".nx-new") / "interrupted");
    std::filesystem::create_directories(std::filesystem::path(device.wstring() + L".nx-work") / "uncommitted");
    std::filesystem::create_directory(device); // An older launcher may recreate it before recovery.
    const auto romfs_path = root.path / L"romfs.bin";
    constexpr uint32_t bulk_size = 256 * 1024;
    std::vector<uint8_t> romfs_bytes(bulk_size + 128);
    for (size_t i = 0; i < romfs_bytes.size(); ++i) romfs_bytes[i] = uint8_t(i ^ (i >> 10));
    {
        std::ofstream image(romfs_path, std::ios::binary);
        image.write(reinterpret_cast<const char *>(romfs_bytes.data()), romfs_bytes.size());
        image.close();
        if (!image) throw std::runtime_error("Cannot write the RomFS IPC fixture");
    }
    struct TestEnvironment {
        const wchar_t *name;
        wchar_t previous[MAX_PATH]{};
        explicit TestEnvironment(const wchar_t *key) : name(key)
        {
            if (GetEnvironmentVariableW(name, previous, MAX_PATH) >= MAX_PATH)
                throw std::runtime_error("Cannot preserve the IPC environment for self-test");
        }
        ~TestEnvironment() { SetEnvironmentVariableW(name, *previous ? previous : nullptr); }
    } environment(L"DM_HORIZON_SAVE"), romfs_environment(L"DM_HORIZON_ROMFS"),
      main_environment(L"DM_HORIZON_SAVE_MAIN"), device_environment(L"DM_HORIZON_DEVICE_ONLY");
    SetEnvironmentVariableW(main_environment.name, android_layout ? main_save.c_str() : nullptr);
    SetEnvironmentVariableW(device_environment.name, device_only ? L"1" : nullptr);
    if (!SetEnvironmentVariableW(L"DM_HORIZON_SAVE", name))
        throw std::runtime_error("Cannot set the save environment for self-test");
    if (!SetEnvironmentVariableW(L"DM_HORIZON_ROMFS", romfs_path.c_str()))
        throw std::runtime_error("Cannot set the RomFS environment for self-test");

    HorizonIpc ipc;
    struct Buffers {
        char first[0x301]{};
        char second[0x301]{};
        std::array<uint8_t, bulk_size> entry{};
    };
    const auto owned_buffers = std::make_unique<Buffers>();
    auto &buffers = *owned_buffers;
    const auto accessible = +[](const void *context, uint64_t address, uint64_t size) noexcept {
        const auto begin = reinterpret_cast<uint64_t>(context);
        return address >= begin && address - begin <= sizeof(Buffers) && size <= sizeof(Buffers) - (address - begin);
    };
    const HorizonIpc::GuestMemory memory{&buffers, accessible, accessible};
    std::array<uint32_t, 64> message{};
    uint32_t domain_object = 0;
    const auto expect = [](bool ok, const char *operation) {
        if (!ok) throw std::runtime_error(std::string("Horizon IPC self-test: ") + operation);
    };
    const auto call = [&](uint32_t handle, uint32_t command, std::initializer_list<uint32_t> args = {},
                          const char *path = nullptr, const char *destination = nullptr,
                          bool read = false, bool pid = false, bool control = false, uint32_t output_size = 0x310,
                          bool current_process = false) {
        message.fill(0);
        message[0] = control ? 5 : 4;
        size_t data = 2;
        if (pid) {
            message[2] = 1;
            data += 3;
            if (current_process) {
                message[2] = 3;
                message[data++] = 0xffff8001;
            }
        }
        const auto pointer = [&](char *out, const char *in) {
            std::strcpy(out, in);
            const auto address = reinterpret_cast<uint64_t>(out);
            message[0] += 1u << 16;
            message[data++] = (0x301u << 16) | ((address >> 32) & 15) << 12 | ((address >> 36) & 63) << 6;
            message[data++] = static_cast<uint32_t>(address);
        };
        if (path) pointer(buffers.first, path);
        if (destination) pointer(buffers.second, destination);
        if (read) {
            const auto output = reinterpret_cast<uint64_t>(buffers.entry.data());
            message[0] |= 0x100u << 16;
            message[data++] = output_size;
            message[data++] = static_cast<uint32_t>(output);
            message[data++] = ((output >> 32) & 15) << 28 | (output >> 36) << 2;
        }
        auto cmif = (data + 3) & ~size_t{3};
        if (domain_object && !control) {
            message[cmif] = 1 | static_cast<uint32_t>((4 + args.size()) * 4) << 16;
            message[cmif + 1] = domain_object;
            cmif += 4;
        }
        message[cmif] = 0x49434653;
        message[cmif + 2] = command;
        std::copy(args.begin(), args.end(), message.begin() + cmif + 4);
        message[1] = static_cast<uint32_t>(cmif + 4 + args.size() - data) | (pid ? 1u << 31 : 0);
        expect(ipc.send(handle, message, memory) == 0, "CMIF transport");
        return message[domain_object && !control ? 10 : 6];
    };
    uint64_t sm = 0;
    expect(ipc.connect_sm(sm) == 0, "connect sm");
    expect(call(sm, 0, {}, nullptr, nullptr, false, true) == 0, "initialize sm");
    expect(call(sm, 1, {0x6d7061, 0}) == 0, "open apm");
    const auto apm = message[3];
    expect(call(apm, 0) == 0, "open APM configuration session");
    const auto performance = message[3];
    const auto configured = windows_apm_get_configuration(1);
    expect(call(performance, 0, {1, 0x20003}) == 0 && windows_apm_get_configuration(1) == 0x20003,
           "set performance configuration through IPC");
    windows_apm_set_configuration(1, configured);
    expect(call(performance, 1, {1}) == 0 && message[8] == configured && call(performance, 1, {2}) != 0,
           "read performance configuration through IPC");
    expect(call(sm, 1, {0x6c746370, 0}) == 0, "open pctl factory");
    const auto pctl = message[3];
    expect(call(pctl, 1, {0, 0}, nullptr, nullptr, false, true) == 0, "create application pctl service");
    const auto parental = message[3];
    expect(call(parental, 1018) != 0 && call(parental, 1) == 0 &&
           call(parental, 1018) == 0x1ba8e && call(parental, 1001) == 0x1ba8e && call(parental, 1017) == 0,
           "keep communication unavailable offline");
    std::puts("Windows APM configuration and PCTL offline policy passed");
    expect(call(sm, 1, {0x2d707366, 0x00767273}) == 0, "open fsp-srv");
    const auto fsp = message[3];
    expect(call(fsp, 1, {0, 0}, nullptr, nullptr, false, true) == 0, "initialize fsp-srv");
    expect(call(fsp, 200) == 0, "open RomFS storage");
    const auto romfs = message[3];
    constexpr uint32_t bulk_offset = 23;
    expect(call(romfs, 0, {bulk_offset, 0, bulk_size, 0}, nullptr, nullptr, true, false, false, bulk_size) == 0 &&
           std::equal(buffers.entry.begin(), buffers.entry.end(), romfs_bytes.begin() + bulk_offset),
           "read unaligned bulk RomFS range");
    expect(call(romfs, 0, {7, 0, 13, 0}, nullptr, nullptr, true) == 0 &&
           std::equal(buffers.entry.begin(), buffers.entry.begin() + 13, romfs_bytes.begin() + 7),
           "read a small RomFS range at its own offset");
    expect(call(romfs, 0, {bulk_size + 120, 0, 13, 0}, nullptr, nullptr, true) == 0xca01,
           "reject a read beyond the RomFS image");
    expect(ipc.close(romfs) == 0, "close RomFS storage");
    std::puts("Windows RomFS bulk reads, unaligned offsets and range validation passed");
    expect(call(sm, 1, {0x6c707061, 0x454f7465}) == 0, "open appletOE");
    const auto manager = message[3];
    expect(call(manager, 0, {0, 0}, nullptr, nullptr, false, true, false, 0, true) == 0, "application proxy");
    const auto proxy = message[3];
    expect(call(proxy, 20) == 0, "application functions");
    const auto functions = message[3];
    expect(call(functions, 123) == 0 && message[8] == UINT32_MAX, "direct launch has no previous program");
    expect(call(functions, 27, {7, 0, 0x4000, 0, 0x2000, 0}) == 0, "ensure cache storage");
    expect(call(fsp, 62) == 0, "open cache storage reader");
    const auto reader = message[3];
    expect(call(reader, 0, {}, nullptr, nullptr, true, false, false, 0x60) == 0 &&
           message[8] == 1 && buffers.entry[0x38] == 7, "read cache index");
    expect(call(reader, 0, {}, nullptr, nullptr, true, false, false, 0x60) == 0 && !message[8],
           "cache reader reaches end");
    expect(call(fsp, 51, {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5}) == 0x202, "cache indices are distinct");
    expect(call(fsp, 51, {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x70005}) == 0, "open indexed cache");
    const auto cache = message[3];
    expect(call(cache, 2, {}, "/assets") == 0 && call(cache, 10) == 0, "commit cache directory");
    for (auto handle : {cache, reader, functions, proxy, manager}) expect(ipc.close(handle) == 0, "close cache test handles");
    std::puts("Windows direct launch and indexed cache storage passed");
    const std::initializer_list<uint32_t> device_save{1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3};
    expect(call(fsp, 51, device_save) == 0, "open writable device save");
    const auto save = message[3];
    expect(call(save, 7, {}, "/last-commit") == 0 && call(save, 7, {}, "/interrupted") == 0x202 &&
           call(save, 7, {}, "/uncommitted") == 0x202, "recover the preceding commit after interrupted publication");
    expect(call(fsp, 53, device_save) == 0, "open read-only device save");
    const auto readonly = message[3];
    expect(call(save, 2, {}, "/first") == 0 && call(save, 2, {}, "/first/child") == 0, "create test directories");
    expect(call(save, 0, {0, 0, 5, 0}, "/first/sample") == 0, "create test file");
    expect(call(save, 3, {}, "/first") != 0 && call(save, 1, {}, "/first/child") == 0x202, "reject wrong deletion");
    expect(call(readonly, 1, {}, "/first/sample") != 0 &&
           call(readonly, 5, {}, "/first/sample", "/first/changed") != 0, "reject read-only mutations");
    expect(call(save, 5, {}, "/first/sample", "/first/child") == 0x402 &&
           call(save, 5, {}, "/first/sample", "/../outside") != 0, "reject replacement and path escape");
    expect(call(save, 5, {}, "/first/sample", "/first/changed") == 0 &&
           call(save, 6, {}, "/first", "/second") == 0, "rename file and directory");
    const auto committed_file = device / "second" / "changed";
    expect(!std::filesystem::exists(committed_file), "hide writes before commit");
    expect(call(save, 8, {3}, "/second/changed") == 0, "open a writable file across commit");
    const auto open_file = message[3];
    expect(call(save, 10) == 0 && std::filesystem::file_size(committed_file) == 5 &&
           call(open_file, 4) == 0 && message[8] == 5, "publish complete save with a live working-file handle");
    expect(ipc.close(open_file) == 0, "close working-file handle");
    expect(call(readonly, 9, {2}, "/second") == 0, "open files-only directory");
    const auto directory = message[3];
    expect(call(directory, 1) == 0 && message[8] == 1, "filtered entry count");
    expect(call(directory, 0, {}, nullptr, nullptr, true) == 0 && message[8] == 1 &&
           std::strcmp(reinterpret_cast<const char *>(buffers.entry.data()), "changed") == 0 &&
           buffers.entry[0x304] == 1 && buffers.entry[0x308] == 5, "read entry name, type and size");
    expect(call(directory, 1) == 0 && message[8] == 1 &&
           call(directory, 0, {}, nullptr, nullptr, true) == 0 && message[8] == 0, "entry count and end of directory");
    expect(ipc.close(directory) == 0, "close directory");
    expect(call(readonly, 0, {}, nullptr, nullptr, false, false, true) == 0, "convert to domain");
    domain_object = message[8];
    expect(call(readonly, 9, {0x80000003}, "/second") == 0, "open mixed directory in domain");
    domain_object = message[12];
    expect(call(readonly, 1) == 0 && message[12] == 2, "count domain directory entries");
    expect(call(readonly, 0, {}, nullptr, nullptr, true) == 0 && message[12] == 1 && !buffers.entry[0x308] &&
           call(readonly, 0, {}, nullptr, nullptr, true) == 0 && message[12] == 1 && !buffers.entry[0x308],
           "paged domain directory with sizes omitted");
    domain_object = 0;
    expect(ipc.close(readonly) == 0, "close directory domain");
    expect(call(save, 11, {}, "/") == 0 && call(save, 12, {}, "/") == 0 && (message[8] || message[9]),
           "query volume space");
    expect(call(save, 1, {}, "/second/changed") == 0 && call(save, 3, {}, "/second/child") == 0,
           "delete file and empty directory");
    expect(call(save, 2, {}, "/second/child") == 0 &&
           call(save, 4, {}, "/second") == 0 && call(save, 7, {}, "/second") == 0x202, "delete directory tree");
    expect(std::filesystem::exists(committed_file) && call(save, 10) == 0 &&
           !std::filesystem::exists(committed_file), "publish deletions only at commit");
    expect(call(save, 4, {}, "/") != 0 && call(save, 7, {}, "/") == 0, "keep the mount root");
    std::puts("Windows save IPC renames, deletion, directory handles and space queries passed");
}

void test_linear_watch()
{
    constexpr size_t bytes = 2u << 20;
    auto *memory = static_cast<volatile uint8_t *>(VirtualAlloc(nullptr, bytes,
        MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
    if (!memory) throw std::runtime_error("Cannot allocate write-watch test memory");
    LinearWriteWatch watch;
    const auto address = reinterpret_cast<uint64_t>(memory) + 1;
    uint64_t a = 0, b = 0;
    const auto clean = [&] { return watch.unchanged(address, bytes - 1, a); };
    bool ok = !clean() && clean();
    memory[bytes - 1] = 1;
    ok = ok && !clean() && clean();
    memory[4097] = 2;
    ok = ok && !watch.unchanged(address + 4096, bytes - 4097, b) && !clean() && clean();
    watch.invalidate();
    ok = ok && !clean() && clean();
    uint64_t left = 0, right = 0;
    const auto first = [&] { return watch.unchanged(address, 65536, left); };
    const auto last = [&] { return watch.unchanged(address + 65536, 65536, right); };
    ok = ok && !first() && !last() && first() && last();
    memory[65536] = 3;
    ok = ok && !first() && !last() && first() && last();
    memory[1] = 4;
    ok = ok && last() && !first() && first();
    ok = ok && !watch.unchanged(address + 1, 65536, left);
    watch.invalidate();
    ok = ok && !last();
    VirtualFree(const_cast<uint8_t *>(memory), 0, MEM_RELEASE);
    if (!ok) throw std::runtime_error("Linear texture write tracking missed a change");
    std::puts("Linear texture writes, overlapping ranges and invalidation passed");
}

void test_guest_code()
{
    constexpr uint32_t code[] = {
        0x91000400, // add x0, x0, #1
        0xd65f03c0, // ret
    };
    GuestCode image(code, sizeof(code));
    auto add_one = reinterpret_cast<uint64_t (*)(uint64_t)>(image.entry(0));
    if (add_one(41) != 42) throw std::runtime_error("ARM64 guest code returned the wrong value");
    std::puts("ARM64 executable mapping and native entry passed");
}

std::atomic<unsigned> connected_controllers{0};
std::array<std::atomic<uint32_t>, XUSER_MAX_COUNT> controller_motors{};

DWORD WINAPI test_controller_state(DWORD index, XINPUT_STATE *state)
{
    if (!(connected_controllers.load() & (1u << index))) return ERROR_DEVICE_NOT_CONNECTED;
    state->Gamepad = {};
    if (index == 2) {
        state->Gamepad.wButtons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START;
        state->Gamepad.bLeftTrigger = 128;
        state->Gamepad.sThumbLX = 2000;
        state->Gamepad.sThumbRY = -32768;
    } else state->Gamepad.wButtons = XINPUT_GAMEPAD_B;
    return ERROR_SUCCESS;
}

DWORD WINAPI test_controller_vibration(DWORD index, XINPUT_VIBRATION *motors)
{
    controller_motors[index] = motors->wLeftMotorSpeed | (uint32_t{motors->wRightMotorSpeed} << 16);
    return ERROR_SUCCESS;
}

void test_hid_ring()
{
    std::array<uint64_t, HidInput::shared_size / sizeof(uint64_t)> storage{};
    HidInput input(test_controller_state, test_controller_vibration);
    if (!input.map(reinterpret_cast<std::byte *>(storage.data())))
        throw std::runtime_error("Cannot map the Windows HID test buffer");
    const uint32_t id = 0x20;
    input.set_styles(2);
    input.activate(true);
    auto *condition = reinterpret_cast<std::byte *>(storage.data()) + 0x3e200;
    if (!std::to_integer<uint8_t>(condition[12]))
        throw std::runtime_error("Activated Npad condition was not published");
    input.set_joy_hold_type(1);
    uint32_t hold_type;
    std::memcpy(&hold_type, condition + 8, sizeof(hold_type));
    if (input.joy_hold_type() != 1 || hold_type != 1)
        throw std::runtime_error("Npad hold orientation did not reach shared memory");
    input.set_ids(std::span(&id, 1));
    input.set_styles(2);
    constexpr size_t ring = (0x9a00 + 8 * 0x5000 + 0x378) / sizeof(uint64_t);
    const auto read = [&](size_t index) { return std::atomic_ref(storage[index]).load(std::memory_order_acquire); };
    const auto tail = read(ring + 2);
    if (tail >= 17 || read(ring + 3) < 2) throw std::runtime_error("Invalid Npad ring header");
    const auto recent = ring + 4 + 6 * tail;
    const auto previous = ring + 4 + 6 * ((tail + 16) % 17);
    const auto sequence = read(recent), prior_sequence = read(previous);
    if (!sequence || !prior_sequence ||
        ((sequence | prior_sequence) & 1) ||
        read(recent + 1) != read(previous + 1) + 1 ||
        sequence != read(recent) || prior_sequence != read(previous))
        throw std::runtime_error("HID published an incomplete or discontinuous Npad sample");
    std::puts("Windows HID publishes complete consecutive Npad samples");

    const auto buttons = [&](size_t slot, size_t style_ring) {
        const auto offset = (0x9a00 + slot * 0x5000 + style_ring) / sizeof(uint64_t);
        return read(offset + 6 + 6 * read(offset + 2));
    };
    windows_hid_key('Z', true);
    const auto press = buttons(8, 0x378);
    windows_hid_clear_keys();
    if (!(press & 1) || (buttons(8, 0x378) & 1))
        throw std::runtime_error("Keyboard edges did not publish immediately to the Handheld ring");
    const std::array<uint32_t, 2> players{0, 3};
    input.set_ids(players);
    input.set_styles(1);
    const auto player_four_event = input.style_event(3);
    if (!player_four_event || WaitForSingleObject(player_four_event, 0) != WAIT_TIMEOUT)
        throw std::runtime_error("Disconnected Npad style event is signalled");
    constexpr uint64_t pad_two_buttons = (1u << 0) | (1u << 8) | (1u << 10) | (1u << 23);
    connected_controllers = 1u << 2;
    windows_hid_key('A', true);
    input.activate(true);
    const auto combined = buttons(0, 0x28);
    windows_hid_key('A', false);
    if (combined != (pad_two_buttons | (1u << 2)) || !input.has_vibration(0) || input.has_vibration(3))
        throw std::runtime_error("A nonzero XInput index did not feed player one with keyboard input");
    constexpr auto full_key = (0x9a00 + 0x28) / sizeof(uint64_t);
    const auto axes = full_key + 7 + 6 * read(full_key + 2);
    if (read(axes) != 0 || read(axes + 1) != (uint64_t{0xffff8001} << 32))
        throw std::runtime_error("XInput stick dead zone or full scale is incorrect");
    connected_controllers = (1u << 0) | (1u << 2);
    input.activate(true);
    if (buttons(0, 0x28) != pad_two_buttons || buttons(3, 0x28) != 2 || buttons(3, 0x1408) != 2 ||
        WaitForSingleObject(player_four_event, 0) != WAIT_OBJECT_0)
        throw std::runtime_error("Hot-plug changed player one or omitted the requested multiplayer slot");
    uint32_t player_count, selected_id;
    if (input.controller_support(2, 4, false, player_count, selected_id) || player_count != 2 || selected_id != 0 ||
        input.controller_support(1, 4, true, player_count, selected_id) || player_count != 1 ||
        input.controller_support(3, 4, false, player_count, selected_id) != (202u | 3101u << 9) || player_count != 0)
        throw std::runtime_error("Controller support returned the wrong connected players");
    input.vibrate(3, 0, {1, 160, 0.5f, 320});
    if (controller_motors[0] != 0x7fffffff || controller_motors[2])
        throw std::runtime_error("Vibration went to the wrong controller");
    ResetEvent(player_four_event);
    if (!input.swap_assignments(0, 3) || buttons(0, 0x28) != 2 || buttons(3, 0x28) != pad_two_buttons ||
        WaitForSingleObject(player_four_event, 0) != WAIT_OBJECT_0 || input.swap_assignments(0, 10))
        throw std::runtime_error("Npad assignment swap did not move both devices and signal the slot event");
    input.vibrate(0, 0, {0.5f, 160, 1, 320});
    if (controller_motors[0] != 0xffff7fff || controller_motors[2] || !input.swap_assignments(3, 0))
        throw std::runtime_error("Npad assignment swap did not move vibration routing");
    ResetEvent(player_four_event);
    connected_controllers = 1u << 2;
    input.activate(true);
    if (buttons(3, 0x28) || controller_motors[0] || input.has_vibration(3) ||
        WaitForSingleObject(player_four_event, 0) != WAIT_OBJECT_0)
        throw std::runtime_error("Disconnected Npad retained input or vibration");
    if (!input.disconnect(0)) throw std::runtime_error("Valid Npad disconnect failed");
    input.activate(true);
    if (buttons(0, 0x28) || input.has_vibration(0))
        throw std::runtime_error("Held input reconnected the Npad after a guest disconnect");
    connected_controllers = 0;
    input.activate(true);
    connected_controllers = 1u << 2;
    input.set_ids(std::span(&id, 1));
    input.set_styles(2);
    if (buttons(8, 0x378) != pad_two_buttons || !input.has_vibration(id))
        throw std::runtime_error("Controller input did not move to the handheld slot");
    if (!input.disconnect(id) || buttons(8, 0x378) != pad_two_buttons || !input.has_vibration(id))
        throw std::runtime_error("DisconnectNpad detached the handheld controls");
    connected_controllers = 0;
    std::puts("Windows HID routes XInput player slots, hot-plug events, sticks and vibration");
}

thread_local uint32_t fixture_fill;

uint32_t read_thread_fill() noexcept { return fixture_fill; }

void test_guest_to_d3d12()
{
    using Callback = uint32_t (*)() noexcept;
    using Fixture = void (*)(p_clear_buf *, Callback, uint64_t);
    static_assert(offsetof(p_clear_buf, addr) == 0 && offsetof(p_clear_buf, size) == 8 &&
                  offsetof(p_clear_buf, value) == 16 && sizeof(p_clear_buf) == 24);
    const size_t size = reinterpret_cast<uintptr_t>(nx_guest_fixture_end) -
                        reinterpret_cast<uintptr_t>(nx_guest_fixture_begin);
    GuestCode image(nx_guest_fixture_begin, size);
    auto run_fixture = reinterpret_cast<Fixture>(image.entry(0));
    std::array<uint32_t, 4> first{}, second{};
    struct {
        op_hdr first{OP_CLEAR_BUF, sizeof(op_hdr) + sizeof(p_clear_buf)};
        p_clear_buf first_payload{};
        op_hdr second{OP_CLEAR_BUF, sizeof(op_hdr) + sizeof(p_clear_buf)};
        p_clear_buf second_payload{};
        op_hdr end{OP_END, sizeof(op_hdr)};
    } records;
    const auto record = [&](p_clear_buf &payload, std::array<uint32_t, 4> &memory, uint32_t value) {
        fixture_fill = value;
        run_fixture(&payload, read_thread_fill, reinterpret_cast<uint64_t>(memory.data()));
    };
    std::jthread guest(record, std::ref(records.second_payload), std::ref(second), 0x87654321u);
    record(records.first_payload, first, 0x12345678u);
    guest.join();

    if (records.first_payload.value != 0x12345678u || records.second_payload.value != 0x87654321u)
        throw std::runtime_error("ARM64 guest callback did not preserve thread-local state");
    nvn_d3d12::Replay replay;
    replay.add_buffer(std::as_writable_bytes(std::span(first)));
    replay.add_buffer(std::as_writable_bytes(std::span(second)));
    replay.submit(std::as_bytes(std::span(&records, 1)));
    for (size_t i = 0; i < first.size(); ++i)
        if (first[i] != records.first_payload.value || second[i] != records.second_payload.value)
            throw std::runtime_error("ARM64 guest NVN commands did not reach the D3D12 GPU");
    std::puts("ARM64 guest callbacks, thread-local state and end-to-end NVN replay passed");
}

void test_upload_cache()
{
    using Key = std::tuple<uint64_t, uint64_t, uint32_t>;
    nvn_d3d12::UploadCache<Key, int> cache;
    const Key outer{0, 65537, 0}, inner{1, 65536, 0}, converted{1, 65536, 1};
    const Key before{65532, 4, 0}, after{65537, 4, 0};
    cache.emplace(outer, 1);
    cache.emplace(inner, 2);
    cache.emplace(converted, 3);
    cache.emplace(before, 4);
    cache.emplace(after, 5);
    cache.invalidate(65536, 1);
    if (cache.lookup(outer) || cache.lookup(inner) || cache.lookup(converted) ||
        !cache.lookup(before) || !cache.lookup(after))
        throw std::runtime_error("NVN upload cache overlap mismatch");
    cache.emplace(inner, 6);
    cache.invalidate(0, 0);
    if (!cache.lookup(inner) || *cache.lookup(inner) != 6 || cache.emplace(inner, 7) != 6)
        throw std::runtime_error("NVN upload cache replacement mismatch");
    cache.invalidate(1, UINT64_MAX);
    if (cache.lookup(inner) || cache.lookup(after)) throw std::runtime_error("NVN broad write mismatch");
    cache.emplace(outer, 8);
    cache.clear();
    if (cache.lookup(outer)) throw std::runtime_error("NVN stale segment upload");
    const Key page{4096, 256, 0}, bank{4096, 2048, 0};
    cache.emplace(page, 9);
    cache.emplace(bank, 10);
    cache.invalidate(4352, 16);
    if (!cache.lookup(page) || cache.lookup(bank))
        throw std::runtime_error("NVN constant page invalidated by a later row");
    cache.invalidate(4351, 2);
    if (cache.lookup(page)) throw std::runtime_error("NVN stale last constant row");
}

void test_packed_vertices()
{
    // Cover every field value, including both encodings of -1. Deliberately
    // start unaligned, with a non-word stride and an incomplete final group.
    constexpr size_t count = 1027, stride = 7;
    std::array<std::byte, count * stride> input{};
    std::array<float, count * 4> expected{}, output{};
    for (unsigned i = 0; i < count; ++i) {
        const unsigned x = i & 1023, y = (i + 3) & 1023, z = (i + 7) & 1023, w = i & 3;
        const uint32_t word = x | (y << 10) | (z << 20) | (w << 30);
        std::memcpy(input.data() + 1 + i * stride, &word, sizeof(word));
        const auto rgb = [](int v) { return std::max(-1.f, (v >= 512 ? v - 1024 : v) / 511.f); };
        expected[i * 4] = rgb(x);
        expected[i * 4 + 1] = rgb(y);
        expected[i * 4 + 2] = rgb(z);
        expected[i * 4 + 3] = w >= 2 ? -1.f : static_cast<float>(w);
    }
    nvn_d3d12::unpack_rgb10a2_snorm(reinterpret_cast<std::byte *>(output.data()), input.data() + 1, stride, count);
    if (std::memcmp(expected.data(), output.data(), sizeof(output)) != 0)
        throw std::runtime_error("Packed vertex SNORM conversion mismatch");
}

void test_nvn_replay()
{
    {
        using namespace nvn_d3d12;
        const auto sizes = parse_gather_extents("8x64x32,9x128x64");
        GatherMatch match{sizes};
        match.observe(9, 128, 64);
        match.observe(8, 32, 16);
        if (match.complete()) throw std::runtime_error("Mismatched gather extent accepted");
        match.observe(8, 64, 32);
        if (!match.complete() || GatherMatch{sizes}.complete() ||
            !parse_gather_extents("8x1x1,8x1x1").empty() || !parse_gather_extents("8x1x1,").empty())
            throw std::runtime_error("Invalid gather variant selection");
    }
    test_packed_vertices();
    test_upload_cache();
    {
        using namespace nvn_d3d12;
        PositionTransform t{};
        for (int axis = 0; axis < 3; ++axis) {
            t.model[axis][axis] = t.view[axis][axis] = 1;
        }
        t.clip[0][0] = t.clip[1][1] = t.clip[2][3] = 1;
        // At 8x8 the first triangle stays near the integer corner (4,4).
        // The other spans a sample center. Preserve both copies in order.
        ProjectedPositions::Point points[]{{0,0,0}, {.01f,0,0}, {0,.01f,0}, {.3f,0,0}, {0,.3f,0}};
        const uint32_t order[]{0,3,4, 0,1,2, 4,3,0};
        const std::array<uint32_t, 6> expected{0,3,4, 4,3,0};
        ProjectedPositions mesh;
        const uint16_t shorts[]{0,3,4, 0,1,2, 4,3,0, 65535};
        const auto bytes = std::as_bytes(std::span(shorts));
        const auto decoded = ProjectedPositions::decode(bytes.first(18), 2);
        if (!std::ranges::equal(decoded, order) ||
            !std::ranges::equal(ProjectedPositions::decode(std::as_bytes(std::span(order)), 4), order) ||
            !std::ranges::equal(ProjectedPositions::decode(bytes.last(2), 2), std::array<uint32_t, 1>{65535}) ||
            !ProjectedPositions::decode(bytes.first(17), 2).empty() ||
            !mesh.build(points, decoded, t, 8, 8) || !std::ranges::equal(mesh.indices(), expected))
            throw std::runtime_error("Incorrect projected index decoding");
        if (!mesh.build(points, order, t, 8, 8) || !std::ranges::equal(mesh.indices(), expected) ||
            mesh.reusable(t, 8, 9))
            throw std::runtime_error("Incorrect projected triangle subset");
        auto changed = t;
        changed.clip[0][3] = .01f;
        if (!mesh.reusable(changed, 8, 8))
            throw std::runtime_error("Small projection displacement rejected");
        changed.clip[0][3] = .02f;
        if (mesh.reusable(changed, 8, 8))
            throw std::runtime_error("Projection displacement beyond the sample margin");
        changed = t;
        changed.clip[2][3] = 0;
        const uint32_t invalid[]{0,1,2, 0,1,5};
        if (mesh.reusable(changed, 8, 8) || mesh.build(points, invalid, t, 8, 8) ||
            !mesh.indices().empty() || mesh.reusable(t, 8, 8) ||
            mesh.build(points, order, changed, 8, 8) ||
            mesh.build(points, std::span(order).first(8), t, 8, 8))
            throw std::runtime_error("Invalid projection or index range reused");
        points[1][0] = std::numeric_limits<float>::quiet_NaN();
        if (mesh.build(points, order, t, 8, 8))
            throw std::runtime_error("Non-finite projection accepted");
        std::puts("NVN projected triangle order and sample margins passed");
    }
    {
        using nvn_d3d12::PositionBits;
        nvn_d3d12::PositionReuse reuse;
        for (unsigned f = 200; f < 279; ++f)
            if (reuse.observe(f, f != 200) || reuse.observe(f, true))
                throw std::runtime_error("Multiple slices advanced compact geometry reuse");
        if (!reuse.observe(279, true) || reuse.observe(281, true) ||
            reuse.observe(282, false) || reuse.first != 282)
            throw std::runtime_error("Compact geometry did not track sustained reuse");
        nvn_d3d12::CompactPositions mesh;
        const PositionBits source[]{{0, 1, 2}, {0x80000000, 1, 2}, {0, 1, 2}, {0x7fc00001, 1, 2}};
        const uint32_t order[]{2, 0, 3, 1, 3, 2};
        const auto vertices = std::as_bytes(std::span(source));
        const auto elements = std::as_bytes(std::span(order));
        if (!mesh.build(vertices, elements) || mesh.vertices.size() != 3 ||
            mesh.indices.size() != std::size(order))
            throw std::runtime_error("Wrong compact position count");
        for (size_t i = 0; i < std::size(order); ++i)
            if (mesh.vertices.at(mesh.indices[i]) != source[order[i]])
                throw std::runtime_error("Compaction changed vertex bits or primitive order");
        if (mesh.build(vertices.first(vertices.size() - 1), elements) ||
            mesh.build(vertices, elements.first(elements.size() - 1)))
            throw std::runtime_error("Compaction accepted a truncated input");
        std::vector<PositionBits> unique(65537);
        std::vector<uint32_t> ids(unique.size());
        for (uint32_t i = 0; i < unique.size(); ++i) unique[i].x = ids[i] = i;
        const auto all = std::as_bytes(std::span(unique));
        if (!mesh.build(all, std::as_bytes(std::span(ids).first(65536))) || mesh.indices.back() != UINT16_MAX ||
            mesh.build(all, std::as_bytes(std::span(ids))))
            throw std::runtime_error("Incorrect compact index limit");
        std::puts("NVN position compaction preserves order, bits and index bounds");
    }
    nvn_d3d12::Replay replay;
#ifdef NVN_D3D12_ASTC
    // Register before other tests so the worker can stage both arrays while they run.
    tex_t array_image{};
    array_image.magic = MAGIC('T', 'E', 'X', 0);
    array_image.serial = 0xf3;
    array_image.d.target = NVN_TEXTURE_TARGET_2D_ARRAY;
    array_image.d.format = NVN_FORMAT_RGBA_ASTC_4x4;
    // Exercise pre-recording across 128 subresources as well as the
    // synchronous fallback after a write to a nonzero layer and mip.
    array_image.d.width = array_image.d.height = 128;
    array_image.d.depth = 32;
    array_image.d.levels = 4;
    nvn_tex_layout(&array_image.d, &array_image.L);
    const uint8_t black[16] = {0xfc, 0xfd, 255, 255, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 255, 255};
    std::vector<uint8_t> blocks(array_image.L.size);
    for (size_t i = 0; i < blocks.size(); i += sizeof(black))
        std::memcpy(blocks.data() + i, black, sizeof(black));
    const auto second_mip = array_image.L.layer_size + nvn_tex_level_offset(&array_image.d, 1);
    blocks.at(second_mip + 8) = blocks.at(second_mip + 9) = 255;
    array_image.mem = blocks.data();
    auto changed_image = array_image;
    changed_image.serial = 0xf4;
    auto changed_blocks = blocks;
    changed_image.mem = changed_blocks.data();
    replay.set_guest_access({[](uint64_t address, uint64_t size) { return address && size; }});
    replay.prefetch_texture(&array_image);
    replay.prefetch_texture(&changed_image);
    changed_blocks.at(second_mip + 8) = changed_blocks.at(second_mip + 9) = 0;
    auto bc_array = array_image;
    bc_array.serial = 0xf5;
    bc_array.d.format = NVN_FORMAT_RGTC2_UNORM;
    nvn_tex_layout(&bc_array.d, &bc_array.L);
    std::vector<uint8_t> bc_blocks(bc_array.L.size);
    // The zero selector in the first BC5 block chooses red endpoint 0.
    bc_blocks.at(bc_array.L.layer_size + nvn_tex_level_offset(&bc_array.d, 1)) = 127;
    bc_array.mem = bc_blocks.data();
    replay.prefetch_texture(&bc_array);
    auto bc_image = bc_array;
    bc_image.serial = 0xf6;
    bc_image.d.target = NVN_TEXTURE_TARGET_2D;
    bc_image.d.width = bc_image.d.height = 512;
    bc_image.d.depth = bc_image.d.levels = 1;
    nvn_tex_layout(&bc_image.d, &bc_image.L);
    std::vector<uint8_t> bc_source(bc_image.L.size);
    bc_source[0] = 77;
    bc_image.mem = bc_source.data();
    replay.prefetch_texture(&bc_image);
    auto changed_bc = bc_image;
    changed_bc.serial = 0xf7;
    auto bc_write = bc_source;
    changed_bc.mem = bc_write.data();
    replay.prefetch_texture(&changed_bc);
    bc_write[0] = 33;
    auto unused_bc = changed_bc;
    unused_bc.serial = 0xf8;
    replay.prefetch_texture(&unused_bc);
    replay.remove_color_target(unused_bc.serial);
    // Queue an immutable image, then finalize it before the first draw.
    auto retired = array_image;
    retired.serial = 0xf9;
    retired.d.target = NVN_TEXTURE_TARGET_2D;
    retired.d.width = retired.d.height = 1024;
    retired.d.depth = retired.d.levels = 1;
    nvn_tex_layout(&retired.d, &retired.L);
    std::vector<uint8_t> retired_bytes(retired.L.size);
    for (size_t i = 0; i < retired_bytes.size(); i += sizeof(black))
        std::memcpy(retired_bytes.data() + i, black, sizeof(black));
    retired.mem = retired_bytes.data();
    replay.prefetch_texture(&retired);
    std::array<tex_t, 8> burst{};
    std::vector<uint8_t> changed_burst;
    if (std::getenv("DM_D3D12_TEST_ASTC_BURST")) {
        changed_burst = retired_bytes;
        for (size_t i = 0; i < burst.size(); ++i) {
            burst[i] = retired;
            burst[i].serial = 0x601 + i;
            if (std::getenv("DM_D3D12_TEST_SMALL_ASTC")) {
                burst[i].d.width = burst[i].d.height = 64;
                nvn_tex_layout(&burst[i].d, &burst[i].L);
            }
            if (i + 1 == burst.size()) burst[i].mem = changed_burst.data();
            replay.prefetch_texture(&burst[i]);
        }
        changed_burst[8] = changed_burst[9] = 255;
    }
    std::array<tex_t, 6> bc_pressure{};
    std::array<tex_t, 3> medium_pressure{};
    std::vector<uint8_t> pressure_source;
    if (std::getenv("DM_D3D12_TEST_BLOCK_SPARE")) {
        // Six full mip chains exceed 96 MiB including source, GPU allocation
        // and staging. Mode 3 retains staging for ordinary BC images.
        auto image = bc_image;
        image.d.width = image.d.height = 2048;
        image.d.levels = 12;
        nvn_tex_layout(&image.d, &image.L);
        pressure_source.resize(image.L.size);
        pressure_source[0] = 77;
        image.mem = pressure_source.data();
        for (size_t i = 0; i < bc_pressure.size(); ++i) {
            image.serial = 0x701 + i;
            bc_pressure[i] = image;
            replay.prefetch_texture(&bc_pressure[i]);
        }
        image.d.width = image.d.height = 1536;
        image.d.levels = 11;
        nvn_tex_layout(&image.d, &image.L);
        for (size_t i = 0; i < medium_pressure.size(); ++i) {
            image.serial = 0x707 + i;
            medium_pressure[i] = image;
            replay.prefetch_texture(&medium_pressure[i]);
        }
        pressure_source[0] = 33;
    }
    auto large_bc = bc_image;
    std::vector<uint8_t> large_blocks;
    if (std::getenv("DM_D3D12_TEST_RETAIN_BC")) {
        large_bc.serial = 0x501;
        large_bc.d.width = large_bc.d.height = 3072;
        large_bc.d.levels = 2;
        nvn_tex_layout(&large_bc.d, &large_bc.L);
        large_blocks.resize(large_bc.L.size);
        large_blocks[0] = 77;
        large_bc.mem = large_blocks.data();
        replay.prefetch_texture(&large_bc);
    }
#endif
    std::array<uint32_t, 4> source{1, 2, 3, 4}, destination{5, 6, 7, 8};
    const auto src = reinterpret_cast<uint64_t>(source.data());
    const auto dst = reinterpret_cast<uint64_t>(destination.data());
    replay.add_buffer(std::as_writable_bytes(std::span(source)));
    replay.add_buffer(std::as_writable_bytes(std::span(destination)));
    struct {
        op_hdr fill;
        p_clear_buf fill_payload;
        op_hdr copy;
        p_copy_b2b copy_payload;
        op_hdr self_copy;
        p_copy_b2b self_copy_payload;
        op_hdr end;
    } commands{
        {OP_CLEAR_BUF, 32}, {src + 4, 8, 42, 0},
        {OP_COPY_B2B, 32}, {src + 4, dst + 8, 8},
        {OP_COPY_B2B, 32}, {dst + 8, dst, 8},
        {OP_END, 8},
    };
    static_assert(sizeof(commands) == 104);
    auto bytes = std::as_bytes(std::span(&commands, 1));

    // A truncated stream must leave guest memory unchanged and allow a retry.
    bool rejected = false;
    try {
        replay.submit(bytes.first(bytes.size() - sizeof(op_hdr)));
    } catch (const std::runtime_error &e) {
        if (std::string_view(e.what()) != "Missing NVN END record") throw;
        rejected = true;
    }
    if (!rejected || source != std::array<uint32_t, 4>{1, 2, 3, 4} ||
        destination != std::array<uint32_t, 4>{5, 6, 7, 8})
        throw std::runtime_error("Truncated NVN stream changed guest memory");

    replay.submit(bytes);
    if (source != std::array<uint32_t, 4>{1, 42, 42, 4} ||
        destination != std::array<uint32_t, 4>{42, 42, 42, 42})
        throw std::runtime_error("D3D12 readback did not match the NVN commands");

    source[1] = 71;
    commands.fill_payload.addr = src + 8;
    commands.fill_payload.size = 4;
    replay.submit(bytes);
    if (destination != std::array<uint32_t, 4>{71, 42, 71, 42})
        throw std::runtime_error("D3D12 replay did not upload the latest CPU write");
    std::puts("NVN clear, copy and D3D12 GPU readback passed");

    // Each same-buffer copy needs a temporary GPU resource. Exercise two
    // consecutive batches and require guest readback before submit returns.
    struct ScratchCopy {
        op_hdr header;
        p_copy_b2b payload;
    };
    struct {
        std::array<ScratchCopy, 16> copies;
        op_hdr end;
    } batch{};
    static_assert(sizeof(ScratchCopy) == 32);
    for (auto &item : batch.copies) item = {commands.self_copy, commands.self_copy_payload};
    batch.end = commands.end;
    for (uint32_t seed : {81u, 93u}) {
        destination = {0, 0, seed, seed + 1};
        replay.submit(std::as_bytes(std::span(&batch, 1)));
        if (destination != std::array<uint32_t, 4>{seed, seed + 1, seed, seed + 1})
            throw std::runtime_error("D3D12 temporary resource batch readback mismatch");
    }
    std::puts("NVN consecutive temporary resource batches and GPU readback passed");

    std::array<uint32_t, 4> values{5, 6, 7, 8};
    prog_t program{};
    replay.add_buffer(std::as_writable_bytes(std::span(values)));
    replay.add_compute_program(&program, std::as_bytes(std::span(selftest_compute_dxil)));
    const struct {
        op_hdr program;
        p_bind_program program_payload;
        op_hdr storage;
        p_bind_buf storage_payload;
        op_hdr dispatch;
        p_dispatch dispatch_payload;
        op_hdr barrier;
        uint64_t barrier_bits;
        op_hdr second_dispatch;
        p_dispatch second_dispatch_payload;
        op_hdr end;
    } compute{
        {OP_BIND_PROGRAM, 24}, {&program, NVN_SHADER_STAGE_COMPUTE_BIT},
        {OP_BIND_SSBO, 32}, {NVN_SHADER_STAGE_COMPUTE, 0, reinterpret_cast<uint64_t>(values.data()), sizeof(values)},
        {OP_DISPATCH, 40}, {4, 1, 1, 0, 0},
        {OP_BARRIER, 16}, NVN_BARRIER_ORDER_FRAGMENTS_BIT,
        {OP_DISPATCH, 40}, {4, 1, 1, 0, 0},
        {OP_END, 8},
    };
    static_assert(sizeof(compute) == 160);
    replay.submit(std::as_bytes(std::span(&compute, 1)));
    if (values != std::array<uint32_t, 4>{11, 12, 13, 14})
        throw std::runtime_error("D3D12 compute did not return the expected storage values");
    std::puts("NVN compute binding, dispatch, UAV ordering and DXIL readback passed");

    constexpr uint32_t width = 16, height = 16;
    constexpr uint64_t texture_serial = 1;
    std::array<uint8_t, width * height * 4> pixels{};
    replay.add_color_target(texture_serial, width, height, std::as_writable_bytes(std::span(pixels)));
    replay.add_graphics_program(&program, std::as_bytes(std::span(selftest_vertex_dxil)),
                                std::as_bytes(std::span(selftest_fragment_dxil)));
    struct {
        op_hdr set_target;
        p_set_rt attachments;
        tex_t snapshots[2];
        op_hdr clear;
        p_clear_color clear_payload;
        op_hdr program;
        p_bind_program program_payload;
        op_hdr draw;
        std::array<std::byte, offsetof(p_draw, ind)> draw_payload;
        op_hdr end;
    } frame{};
    frame.set_target = {OP_SET_RT, sizeof(op_hdr) + sizeof(p_set_rt) + sizeof(frame.snapshots)};
    frame.attachments.n = 1;
    frame.attachments.color[0] = &frame.snapshots[0];
    frame.snapshots[0].magic = MAGIC('T', 'E', 'X', 0);
    frame.snapshots[0].d.width = width;
    frame.snapshots[0].d.height = height;
    frame.snapshots[0].d.format = NVN_FORMAT_RGBA8;
    frame.snapshots[0].serial = texture_serial;
    frame.clear = {OP_CLEAR_COLOR, sizeof(op_hdr) + sizeof(p_clear_color)};
    frame.clear_payload = {0, 0xF, {0, 0, 1, 1}};
    frame.program = {OP_BIND_PROGRAM, sizeof(op_hdr) + sizeof(p_bind_program)};
    frame.program_payload = {&program, NVN_SHADER_STAGE_VERTEX_BIT | NVN_SHADER_STAGE_FRAGMENT_BIT};
    const p_draw triangle{NVN_DRAW_PRIMITIVE_TRIANGLES, 0, 3, 1, 0, 0, 0, 0, 0, 0};
    frame.draw = {OP_DRAW, sizeof(op_hdr) + sizeof(frame.draw_payload)};
    std::memcpy(frame.draw_payload.data(), &triangle, frame.draw_payload.size());
    frame.end = {OP_END, sizeof(op_hdr)};
    replay.submit(std::as_bytes(std::span(&frame, 1)));

    const auto pixel = [&](size_t x, size_t y) {
        const auto *rgba = pixels.data() + (y * width + x) * 4;
        return std::array<uint8_t, 4>{rgba[0], rgba[1], rgba[2], rgba[3]};
    };
    if (pixel(0, 0) != std::array<uint8_t, 4>{0, 0, 255, 255} ||
        pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255})
        throw std::runtime_error("D3D12 draw did not produce the expected triangle and clear color");
    std::puts("NVN RGBA8 target, DXIL graphics pipeline, triangle and pixel readback passed");

    if (std::getenv("DM_D3D12_TEST_PRESENT")) {
        struct TestWindow {
            // Keep pumping messages during consecutive flips and detach,
            // as the launcher's window thread does.
            std::promise<HWND> ready;
            std::thread owner{[this] {
                HWND window = CreateWindowExW(0, L"STATIC", L"DXGI self-test", WS_POPUP, 0, 0, 64, 64,
                                              nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
                ready.set_value(window);
                if (!window) return;
                MSG message{};
                while (GetMessageW(&message, nullptr, 0, 0) > 0)
                    DispatchMessageW(&message);
                DestroyWindow(window);
            }};
            HWND handle = ready.get_future().get();
            ~TestWindow()
            {
                if (handle) PostThreadMessageW(GetWindowThreadProcessId(handle, nullptr), WM_QUIT, 0, 0);
                owner.join();
            }
        } window;
        if (!window.handle) throw std::runtime_error("Cannot create hidden DXGI test window");
        nvn_d3d12::GuestAccess access{};
        access.history_shader = [](std::string_view key, std::string_view stage) -> nvn_d3d12::GraphicsShader {
            if (key == "0123456789abcdef" && stage == "cs") {
                static const auto binding = [] {
                    dmsh_vk_bind buffer{};
                    buffer.kind = DMSH_VK_KIND_SBUF;
                    buffer.count = 1;
                    buffer.flags = DMSH_VK_BF_RW;
                    return buffer;
                }();
                return {std::as_bytes(std::span(selftest_compute_dxil)), std::span(&binding, 1), {}, 0, {}, key};
            }
            if (key == "0123456789abcdef" && stage == "vs")
                return {std::as_bytes(std::span(selftest_vertex_dxil)), {}, {}, 0, {}, key};
            if (key == "fedcba9876543210" && stage == "ps")
                return {std::as_bytes(std::span(selftest_fragment_dxil)), {}, {}, 0, {}, key};
            throw std::runtime_error("Unknown self-test history shader");
        };
        replay.set_guest_access(access);
        replay.attach_window(window.handle, width, height);
        // Exercise both the direct copy and the shader-visible blit descriptor.
        // Consecutive flips must also work without an intervening game submit.
        for (bool green : {true, false, true, false}) {
            replay.present(texture_serial, 0);
            replay.present(texture_serial, 0, true, {1, 1, 14, 14});
            frame.clear_payload = {0, 0xF, {0, float(green), float(!green), 1}};
            replay.submit(std::as_bytes(std::span(&frame, 1)));
            if (pixel(0, 0) != std::array<uint8_t, 4>{0, uint8_t(green * 255), uint8_t(!green * 255), 255} ||
                pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255})
                throw std::runtime_error("Game readback changed after DXGI presentation");
        }
        // Exercise a full-window blit on both back buffers, then detach
        // with the last repeated copy still owned by the worker.
        for (unsigned i = 0; i < 4; ++i) replay.present(texture_serial, 0, true);
        replay.detach_window();
        std::puts("DXGI copy, cropped blit, consecutive flips, game readback and detach passed");

        if (std::getenv("DM_D3D12_ASYNC_GAME")) {
            constexpr uintptr_t queue = 0x402;
            nvn_d3d12::Replay deferred;
            access.writable = [](uint64_t address, uint64_t size) { return address && size; };
            deferred.set_guest_access(access);
            deferred.add_color_target(texture_serial, width, height);
            deferred.add_graphics_program(&program, std::as_bytes(std::span(selftest_vertex_dxil)),
                                          std::as_bytes(std::span(selftest_fragment_dxil)));
            deferred.attach_window(window.handle, width, height);
            NVNcounterData report{UINT64_MAX, 0};
            const struct {
                op_hdr header;
                std::array<uint64_t, 2> payload;
                op_hdr end;
            } timestamp{{OP_REPORT_COUNTER, 24},
                        {NVN_COUNTER_TYPE_TIMESTAMP_TOP, reinterpret_cast<uint64_t>(&report)}, {OP_END, 8}};
            const std::array lists{std::as_bytes(std::span(&timestamp, 1)).subspan(0),
                                   std::as_bytes(std::span(&frame, 1)).subspan(0)};
            size_t index = 0;
            deferred.submit_batch(lists, true, queue, index);
            const uint64_t fence = deferred.pending_fence(queue);
            if (!fence || deferred.pending_fence(queue + 1) || report.counter != UINT64_MAX)
                throw std::runtime_error("Deferred D3D12 submission did not keep its timestamp pending");
            deferred.present(texture_serial, 0, true);
            if (report.counter != UINT64_MAX)
                throw std::runtime_error("DXGI presentation unexpectedly published the deferred timestamp");
            deferred.wait_fence(fence, UINT64_MAX);
            const auto color = deferred.read_color_target(texture_serial);
            if (report.counter || !report.timestamp || deferred.pending_fence(queue) ||
                color[(8 * width + 8) * 4] != std::byte{255})
                throw std::runtime_error("Deferred D3D12 fence lost the timestamp or rendered pixel");
            report = {UINT64_MAX, 0};
            deferred.submit_batch(lists, true, queue, index);
            deferred.detach_window();
            if (report.counter || !report.timestamp)
                throw std::runtime_error("DXGI destruction left an unpublished timestamp");
            std::puts("Deferred NVN render, DXGI blit, fence readback and detach passed");
        }
    }

    // Cross both early-submit thresholds at target changes. Only the first
    // list clears. Alternate the background to detect stale readback.
    {
        constexpr uintptr_t queue = 0x401;
        auto next = frame;
        next.attachments.color[0] = &next.snapshots[0];
        next.clear_payload.mask = 0;
        std::array<std::span<const std::byte>, 605> lists;
        lists.fill(std::as_bytes(std::span(&next, 1)));
        lists.front() = std::as_bytes(std::span(&frame, 1));
        for (size_t count : {605u, 505u, 405u, 300u}) {
            const bool green = count == 605 || count == 405;
            frame.clear_payload = {0, 0xF, {0, float(green), float(!green), 1}};
            size_t index = 0;
            replay.submit_batch(std::span(lists).first(count), false, queue, index);
            if (pixel(0, 0) != std::array<uint8_t, 4>{0, uint8_t(green * 255), uint8_t(!green * 255), 255} ||
                pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255})
                throw std::runtime_error("D3D12 queue batch lost the initial clear or triangle");
        }
        replay.forget_queue(queue);
        std::puts("NVN variable-length queue batches and final pixel readback passed");
    }

    struct {
        op_hdr header;
        p_clear_tex clear;
        tex_t snapshot;
        op_hdr end;
    } region{};
    static_assert(offsetof(decltype(region), snapshot) ==
                  sizeof(op_hdr) + ((sizeof(p_clear_tex) + 7) & ~size_t{7}));
    region.header = {OP_CLEAR_TEX, offsetof(decltype(region), end)};
    region.clear.tex = &region.snapshot;
    region.clear.r = {7, 7, 0, 2, 2, 1};
    region.clear.mask = 15;
    region.clear.c.f[1] = region.clear.c.f[3] = 1;
    region.snapshot = frame.snapshots[0];
    region.end = {OP_END, sizeof(op_hdr)};
    replay.submit(std::as_bytes(std::span(&region, 1)));
    if (pixel(8, 8) != std::array<uint8_t, 4>{0, 255, 0, 255} ||
        pixel(0, 0) != std::array<uint8_t, 4>{0, 0, 255, 255})
        throw std::runtime_error("D3D12 texture clear changed pixels outside its region or missed the region");
    std::puts("NVN texture region clear and D3D12 pixel readback passed");

    auto packed_region = region;
    packed_region.snapshot.serial = 0x3f01;
    packed_region.snapshot.d.target = NVN_TEXTURE_TARGET_2D;
    packed_region.snapshot.d.format = NVN_FORMAT_R11G11B10F;
    packed_region.snapshot.d.levels = 1;
    packed_region.clear.tex = &packed_region.snapshot;
    packed_region.clear.r = {0, 0, 0, width, height, 1};
    packed_region.clear.c.f[1] = 0.5f;
    replay.submit(std::as_bytes(std::span(&packed_region, 1)));
    const auto packed_clear = replay.read_color_target(packed_region.snapshot.serial);
    if (packed_clear.size() < sizeof(uint32_t))
        throw std::runtime_error("Missing packed float texture readback");
    uint32_t first_pixel;
    std::memcpy(&first_pixel, packed_clear.data(), sizeof(first_pixel));
    if (first_pixel != (0x380u << 11))
        throw std::runtime_error("First-use packed float texture clear did not reach the GPU");
    std::puts("NVN first-use packed float texture clear passed");

    std::array<uint8_t, 16> linear{0, 0, 0, 0, 255, 255, 0, 255};
    struct {
        op_hdr header;
        p_copy_t2t copy;
        tex_t snapshots[2];
        op_hdr end;
    } transfer{};
    static_assert(offsetof(decltype(transfer), snapshots) ==
                  sizeof(op_hdr) + ((sizeof(p_copy_t2t) + 7) & ~size_t{7}));
    transfer.header = {OP_COPY_T2T, offsetof(decltype(transfer), end)};
    transfer.copy.src = &transfer.snapshots[0];
    transfer.copy.dst = &transfer.snapshots[1];
    transfer.copy.sr = {1, 0, 0, 1, 1, 1};
    transfer.copy.dr = {0, 0, 0, 1, 1, 1};
    auto &image = transfer.snapshots[0];
    image.magic = MAGIC('T', 'E', 'X', 0);
    image.serial = 2;
    image.d.target = NVN_TEXTURE_TARGET_2D;
    image.d.format = NVN_FORMAT_RGBA8;
    image.d.flags = NVN_TEXTURE_FLAGS_LINEAR;
    image.d.width = image.d.height = 2;
    image.d.levels = image.d.depth = 1;
    image.d.stride = 8;
    image.mem = linear.data();
    image.L.size = linear.size();
    transfer.snapshots[1] = frame.snapshots[0];
    transfer.snapshots[1].d.target = NVN_TEXTURE_TARGET_2D;
    transfer.snapshots[1].d.levels = transfer.snapshots[1].d.depth = 1;
    transfer.end = {OP_END, sizeof(op_hdr)};
    replay.submit(std::as_bytes(std::span(&transfer, 1)));
    if (pixel(0, 0) != std::array<uint8_t, 4>{255, 255, 0, 255} ||
        pixel(1, 0) != std::array<uint8_t, 4>{0, 0, 255, 255})
        throw std::runtime_error("D3D12 texture copy produced incorrect pixels");
    std::puts("NVN linear texture upload, region copy and D3D12 pixel readback passed");

    transfer.copy.dr = {1, 1, 0, 2, 3, 1};
    replay.submit(std::as_bytes(std::span(&transfer, 1)));
    if (pixel(1, 1) != std::array<uint8_t, 4>{255, 255, 0, 255} ||
        pixel(2, 3) != std::array<uint8_t, 4>{255, 255, 0, 255} ||
        pixel(3, 3) != std::array<uint8_t, 4>{0, 0, 255, 255})
        throw std::runtime_error("D3D12 scaled NVN copy did not preserve its destination rectangle");
    std::puts("NVN scaled texture copy and D3D12 pixel readback passed");

    auto mirrored = transfer;
    mirrored.copy.src = &mirrored.snapshots[0];
    mirrored.copy.dst = &mirrored.snapshots[1];
    mirrored.copy.sr = {0, 0, 0, 2, 2, 1};
    mirrored.copy.dr = {3, 3, 0, 2, 2, 1};
    mirrored.copy.flags = NVN_COPY_FLAGS_MIRROR_X_BIT | NVN_COPY_FLAGS_MIRROR_Y_BIT;
    replay.submit(std::as_bytes(std::span(&mirrored, 1)));
    if (pixel(3, 4) != std::array<uint8_t, 4>{255, 255, 0, 255} ||
        pixel(3, 3) != std::array<uint8_t, 4>{0, 0, 0, 0})
        throw std::runtime_error("D3D12 NVN copy did not mirror both axes");
    std::puts("NVN mirrored texture copy and D3D12 pixel readback passed");

    auto conversion = transfer;
    conversion.snapshots[0] = packed_region.snapshot;
    conversion.snapshots[1].serial = 0x3f02;
    conversion.snapshots[1].d.format = NVN_FORMAT_RGBA8_SRGB;
    replay.add_color_target(conversion.snapshots[1].serial, width, height);
    conversion.copy.src = &conversion.snapshots[0];
    conversion.copy.dst = &conversion.snapshots[1];
    conversion.copy.sr = conversion.copy.dr = {0, 0, 0, 1, 1, 1};
    conversion.copy.flags = NVN_COPY_FLAGS_LINEAR_FILTER_BIT;
    replay.submit(std::as_bytes(std::span(&conversion, 1)));
    const auto converted = replay.read_color_target(conversion.snapshots[1].serial);
    if (converted.size() < 4 || converted[0] != std::byte{0} ||
        std::abs(std::to_integer<int>(converted[1]) - 188) > 1 ||
        converted[2] != std::byte{0} || converted[3] != std::byte{255})
        throw std::runtime_error("NVN texture copy did not convert packed float to sRGB");

    {
        // A single-channel float target must drop green from the yellow texel.
        auto single = transfer;
        single.copy.src = &single.snapshots[0];
        single.copy.dst = &single.snapshots[1];
        single.snapshots[1].serial = 0x3f32;
        single.snapshots[1].d.format = NVN_FORMAT_R32F;
        single.snapshots[1].d.width = single.snapshots[1].d.height = 2;
        single.copy.dr = {0, 0, 0, 2, 2, 1};
        replay.submit(std::as_bytes(std::span(&single, 1)));
        auto sample = conversion;
        sample.snapshots[0] = single.snapshots[1];
        sample.copy.src = &sample.snapshots[0];
        sample.copy.dst = &sample.snapshots[1];
        sample.copy.sr = {0, 0, 0, 2, 2, 1};
        replay.submit(std::as_bytes(std::span(&sample, 1)));
        const auto red = replay.read_color_target(sample.snapshots[1].serial);
        if (red.size() < 4 || red[0] != std::byte{255} || red[1] != std::byte{0} ||
            red[2] != std::byte{0} || red[3] != std::byte{255})
            throw std::runtime_error("NVN R32F blit returned incorrect channels");
        std::puts("NVN R32F render target and sampled blit passed");
    }

    prog_t guest_program{};
    guest_program.serial = 7;
    const auto mapped = [](uint64_t address, uint64_t bytes) { return address != 0 && bytes != 0; };
    {
        constexpr size_t bytes = 512 * 512 * 4;
        const auto release = [](uint8_t *p) { VirtualFree(p, 0, MEM_RELEASE); };
        std::unique_ptr<uint8_t, decltype(release)> memory(static_cast<uint8_t *>(VirtualAlloc(
            nullptr, bytes, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE)), release);
        if (!memory) throw std::runtime_error("Cannot allocate watched texture");
        // Fault in every demand-zero page before establishing the first baseline.
        std::memset(memory.get(), 0, bytes);
        auto watched = transfer;
        auto &source = watched.snapshots[0];
        watched.copy.src = &source;
        watched.copy.dst = &watched.snapshots[1];
        watched.copy.sr = {511, 511, 0, 1, 1, 1};
        watched.copy.dr = {0, 0, 0, 1, 1, 1};
        pool_t pool{};
        source.serial = 0xf1;
        source.d.width = source.d.height = 512;
        source.d.stride = 512 * 4;
        source.L.size = bytes;
        source.pool = &pool;
        source.mem = memory.get();
        static unsigned hits;
        hits = 0;
        nvn_d3d12::GuestAccess access{mapped, nullptr, nullptr, mapped};
        access.linear_unchanged = [](uint64_t address, uint64_t size, uint64_t &ticket) {
            static LinearWriteWatch watch;
            const bool clean = watch.unchanged(address, size, ticket);
            if (clean) ++hits;
            return clean;
        };
        replay.set_guest_access(access);
        const auto check_pixel = [&](uint8_t red) {
            replay.submit(std::as_bytes(std::span(&watched, 1)));
            if (pixel(0, 0) != std::array<uint8_t, 4>{red, 255, 0, 255})
                throw std::runtime_error("Incorrect watched texture readback");
        };
        source.mem[bytes - 3] = source.mem[bytes - 1] = 255;
        check_pixel(0);
        check_pixel(0);
        source.mem[bytes - 4] = 255;
        check_pixel(255);
        check_pixel(255);
        if (hits != 2) throw std::runtime_error("Unexpected clean texture count");
        replay.remove_color_target(source.serial);
        std::puts("NVN watched linear texture refresh and D3D12 pixel readback passed");
    }
    replay.set_guest_access({mapped, nullptr, nullptr, mapped});
    {
        std::array<uint32_t, 4> pool{1, 2, 3, 4};
        const auto base = reinterpret_cast<uint64_t>(pool.data());
        const struct {
            op_hdr clear;
            p_clear_buf fill;
            op_hdr copy;
            p_copy_b2b move;
            op_hdr end;
        } commands{{OP_CLEAR_BUF, 32}, {base + 4, 8, 42, 0},
                   {OP_COPY_B2B, 32}, {base, base + 4, 12}, {OP_END, 8}};
        nvn_d3d12::Replay pooled;
        pooled.set_guest_access({mapped, nullptr, nullptr, mapped});
        pooled.submit(std::as_bytes(std::span(&commands, 1)));
        if (pool != std::array<uint32_t, 4>{1, 1, 42, 42})
            throw std::runtime_error("NVN guest pool clear or overlapping copy failed");
        std::puts("NVN guest pool clear and overlapping copy passed");
    }
    prog_t guest_compute{};
    guest_compute.serial = 9;
    dmsh_vk_bind storage{};
    storage.kind = DMSH_VK_KIND_SBUF;
    storage.count = 1;
    storage.flags = DMSH_VK_BF_RW;
    if (std::getenv("DM_D3D12_TEST_COMPUTE_PREFETCH")) {
        // Register the same unused variant twice and finalize both before
        // dispatch. Its signature must never reach the learned history.
        nvn_d3d12::GraphicsShader unused{std::as_bytes(std::span(selftest_compute_dxil)),
                                        std::span(&storage, 1), {}, 0, {}, "aaaaaaaaaaaaaaaa"};
        unused.nvn2 = true;
        for (uint64_t serial : {901u, 902u}) {
            replay.add_guest_graphics(serial, {}, {}, unused);
            replay.remove_guest_graphics(serial);
        }
    }
    replay.add_guest_graphics(guest_compute.serial, {}, {},
                              {std::as_bytes(std::span(selftest_compute_dxil)), std::span(&storage, 1), {},
                               0, {}, "0123456789abcdef"});
    std::array<uint32_t, 4> guest_values{3, 6, 9, 12};
    auto guest_dispatch = compute;
    guest_dispatch.program_payload.prog = &guest_compute;
    guest_dispatch.storage_payload.addr = reinterpret_cast<uint64_t>(guest_values.data());
    replay.submit(std::as_bytes(std::span(&guest_dispatch, 1)));
    if (guest_values != std::array<uint32_t, 4>{9, 12, 15, 18})
        throw std::runtime_error("Reflected NVN compute did not preserve ordered storage writes");
    // Reuse the same physical readback buffer with different input.
    guest_values = {41, 37, 23, 11};
    replay.submit(std::as_bytes(std::span(&guest_dispatch, 1)));
    if (guest_values != std::array<uint32_t, 4>{47, 43, 29, 17})
        throw std::runtime_error("Reused shader storage returned stale data");
    guest_values = {9, 12, 15, 18};
    std::puts("Reflected NVN compute and guest storage readback passed");

    if (const auto *watch = std::getenv("DM_D3D12_WATCH_INPUTS"); watch && std::string_view(watch) == "1") {
        constexpr size_t bytes = 1u << 20;
        const auto release = [](uint32_t *p) { VirtualFree(p, 0, MEM_RELEASE); };
        std::unique_ptr<uint32_t, decltype(release)> memory(static_cast<uint32_t *>(VirtualAlloc(
            nullptr, 2 * bytes, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE)), release);
        if (!memory) throw std::runtime_error("Cannot allocate watched storage");
        std::memset(memory.get(), 0, 2 * bytes);
        auto *a = memory.get();
        auto *b = a + bytes / sizeof(uint32_t);
        constexpr size_t last = bytes / sizeof(uint32_t) - 1;
        a[0] = 11;
        a[last] = 13;
        b[0] = 19;
        b[last] = 31;
        static LinearWriteWatch writes;
        static unsigned hits;
        hits = 0;
        nvn_d3d12::GuestAccess access{mapped, nullptr, nullptr, mapped};
        access.linear_unchanged = [](uint64_t address, uint64_t size, uint64_t &ticket) {
            const bool clean = writes.unchanged(address, size, ticket);
            if (clean) ++hits;
            return clean;
        };
        auto input = storage;
        input.flags = 0;
        input.reg = input.binding = 1;
        const std::array slots{storage, input};
        prog_t reader{};
        reader.serial = 10;
        nvn_d3d12::Replay watched;
        watched.set_guest_access(access);
        watched.add_guest_graphics(reader.serial, {}, {},
            {std::as_bytes(std::span(selftest_read_storage_dxil)), slots, {}});
        watched.add_guest_graphics(guest_compute.serial, {}, {},
            {std::as_bytes(std::span(selftest_compute_dxil)), std::span(&storage, 1), {}});
        std::array<uint32_t, 2> result{};
        struct {
            op_hdr program;
            p_bind_program bind;
            op_hdr out;
            p_bind_buf dst;
            op_hdr in;
            p_bind_buf src;
            op_hdr dispatch;
            p_dispatch groups;
            op_hdr end;
        } read{{OP_BIND_PROGRAM, 24}, {&reader, NVN_SHADER_STAGE_COMPUTE_BIT},
               {OP_BIND_SSBO, 32}, {NVN_SHADER_STAGE_COMPUTE, 0, reinterpret_cast<uint64_t>(result.data()), sizeof(result)},
               {OP_BIND_SSBO, 32}, {NVN_SHADER_STAGE_COMPUTE, 1, 0, bytes},
               {OP_DISPATCH, 40}, {1, 1, 1, 0, 0}, {OP_END, 8}};
        const auto check_storage = [&](uint32_t *src, unsigned expected_hits) {
            result = {};
            read.src.addr = reinterpret_cast<uint64_t>(src);
            watched.submit(std::as_bytes(std::span(&read, 1)));
            if (result[0] != src[0] || result[1] != src[last] || hits != expected_hits)
                throw std::runtime_error("Incorrect watched storage contents or reuse count");
        };
        check_storage(a, 0);
        check_storage(a, 1);
        a[last] = 17;
        check_storage(a, 1);
        check_storage(b, 1);
        check_storage(a, 1);
        auto writer = guest_dispatch;
        writer.storage_payload.addr = reinterpret_cast<uint64_t>(a);
        writer.storage_payload.size = bytes;
        watched.submit(std::as_bytes(std::span(&writer, 1)));
        if (a[0] != 17) throw std::runtime_error("Incorrect watched storage writeback");
        check_storage(a, 2);
        std::puts("NVN watched storage reuse passed");
    }

    {
        // The destination must see the first pair of dispatches even though
        // a second pair updates the same source before the submission ends.
        nvn_d3d12::Replay pooled;
        pooled.set_guest_access({mapped, nullptr, nullptr, mapped});
        // This independent replay tests storage snapshots. Only the main
        // replay should append the shared compute recipe to the history.
        pooled.add_guest_graphics(guest_compute.serial, {}, {},
                                  {std::as_bytes(std::span(selftest_compute_dxil)), std::span(&storage, 1), {}});
        auto source = guest_values;
        std::array<uint32_t, 4> snapshot{};
        auto dispatch = guest_dispatch;
        dispatch.storage_payload.addr = reinterpret_cast<uint64_t>(source.data());
        const struct {
            op_hdr copy;
            p_copy_b2b payload;
            op_hdr end;
        } copy{{OP_COPY_B2B, 32}, {dispatch.storage_payload.addr, reinterpret_cast<uint64_t>(snapshot.data()),
                                   sizeof(snapshot)}, {OP_END, 8}};
        const auto run = std::as_bytes(std::span(&dispatch, 1));
        const std::array batch{run, std::as_bytes(std::span(&copy, 1)), run};
        size_t index = 0;
        pooled.submit_batch(batch, false, 0, index);
        if (snapshot != std::array<uint32_t, 4>{15, 18, 21, 24} ||
            source != std::array<uint32_t, 4>{21, 24, 27, 30})
            throw std::runtime_error("NVN shader storage copy lost command ordering");
        std::puts("NVN shader storage copy before source overwrite passed");
    }

    {
        // Two adjacent ranges share one 64-byte alignment unit. Each
        // dispatch adds three to the words starting at descriptor offset 0.
        alignas(64) std::array<uint32_t, 12> words{};
        prog_t aligned{};
        aligned.serial = 0x4100;
        nvn_d3d12::GraphicsShader shader{std::as_bytes(std::span(selftest_compute_dxil)),
                                        std::span(&storage, 1), {}};
        shader.ssbo_align = 64;
        replay.add_guest_graphics(aligned.serial, {}, {}, shader);
        auto first = guest_dispatch;
        first.program_payload.prog = &aligned;
        first.storage_payload.addr = reinterpret_cast<uint64_t>(words.data());
        first.storage_payload.size = 32;
        auto second = first;
        second.storage_payload.addr += 32;
        second.storage_payload.size = 16;
        // Only the second dispatch reaches the payload beyond the padding.
        second.second_dispatch_payload.x = 12;
        const std::array batch{std::as_bytes(std::span(&first, 1)), std::as_bytes(std::span(&second, 1))};
        size_t index = 0;
        replay.submit_batch(batch, false, 0, index);
        if (words != std::array<uint32_t, 12>{6, 6, 6, 6, 0, 0, 0, 0, 3, 3, 3, 3})
            throw std::runtime_error("NVN aligned storage lost its offset or overwrote adjacent data");
        replay.remove_guest_graphics(aligned.serial);
        std::puts("NVN aligned storage offsets and adjacent range readback passed");
    }

    {
        // Exercise multiple disjoint readback slices, a full shared page,
        // a dedicated buffer, and capacity reuse in both size directions.
        // Cross a full batch of storage barriers and check its partial tail.
        constexpr size_t count = 67;
        std::array<decltype(guest_dispatch), count> copies;
        copies.fill(guest_dispatch);
        std::array<std::span<const std::byte>, count> records;
        std::array<std::vector<uint32_t>, count> words;
        constexpr size_t sizes[][5]{{8, 16384, 16385, 7, 12}, {16384, 5, 16385, 19, 4}, {8, 16384, 16385, 7, 12}};
        constexpr uintptr_t queue = 0x402;
        for (unsigned round = 0; round < std::size(sizes); ++round) {
            const auto initial = [round](unsigned i) { return 100 * round + 20 * i + 1; };
            for (size_t i = 0; i < copies.size(); ++i) {
                const auto size = i < std::size(sizes[round]) ? sizes[round][i] : 4;
                words[i].assign(size + 1, initial(i));
                copies[i].storage_payload.addr = reinterpret_cast<uint64_t>(words[i].data());
                copies[i].storage_payload.size = size * sizeof(uint32_t);
                records[i] = std::as_bytes(std::span(&copies[i], 1));
            }
            size_t index = 0;
            replay.submit_batch(records, false, queue, index);
            for (size_t i = 0; i < words.size(); ++i)
                for (size_t j = 0; j < words[i].size(); ++j)
                    if (words[i][j] != initial(i) + (j < 4 ? 6 : 0))
                        throw std::runtime_error("NVN storage upload offset or reuse mismatch");
        }
        replay.forget_queue(queue);
        std::puts("NVN shared and dedicated storage uploads and reuse passed");
    }

    prog_t bounded_constants{};
    bounded_constants.serial = 10;
    dmsh_vk_bind constant{};
    constant.kind = DMSH_VK_KIND_CBUF;
    constant.count = 1;
    auto neighbor = constant;
    neighbor.binding = neighbor.reg = 1;
    dmsh_vk_bind sampled_view{};
    sampled_view.kind = DMSH_VK_KIND_TEX;
    sampled_view.count = 1;
    sampled_view.dim = 1 | DMSH_VK_DIM_ARRAY;
    const std::array bindings{constant, neighbor, storage, sampled_view};
    replay.add_guest_graphics(bounded_constants.serial, {}, {},
        {std::as_bytes(std::span(selftest_bounded_constants_dxil)), bindings, {}});
    std::array<uint32_t, 64> source_constants{17};
    const std::array<uint32_t, 4> neighbor_constants{99};
    struct TestTextureView { tex_t texture; view_t view; };
    TestTextureView descriptor{frame.snapshots[0], {}};
    descriptor.texture.d.target = NVN_TEXTURE_TARGET_2D;
    descriptor.texture.d.levels = descriptor.texture.d.depth = 1;
    descriptor.view.set_target = 1;
    descriptor.view.target = NVN_TEXTURE_TARGET_2D_ARRAY;
    descriptor.view.set_levels = descriptor.view.set_layers = 1;
    pool_t descriptors{};
    descriptors.mem = reinterpret_cast<uint8_t *>(&descriptor);
    const dpool_t texture_pool{&descriptors, 0, 1};
    const nvn_d3d12::GuestAccess texture_access{mapped, [](uintptr_t address, void *texture, void *view) {
        const auto *entry = reinterpret_cast<const TestTextureView *>(address);
        *static_cast<tex_t *>(texture) = entry->texture;
        *static_cast<view_t *>(view) = entry->view;
        return true;
    }, nullptr, mapped};
    replay.set_guest_access(texture_access);
    {
        std::array<uint8_t, 16> readback;
        readback.fill(0x7f);
        struct {
            op_hdr stride;
            p_copy_stride layout;
            op_hdr header;
            p_copy_b2t copy;
            tex_t snapshot;
            op_hdr end;
        } read{};
        static_assert(offsetof(decltype(read), snapshot) ==
                      offsetof(decltype(read), copy) + ((sizeof(p_copy_b2t) + 7) & ~size_t{7}));
        read.stride = {OP_COPY_STRIDE, offsetof(decltype(read), header)};
        read.layout = {8, 0};
        read.header = {OP_COPY_T2B, offsetof(decltype(read), end) - offsetof(decltype(read), header)};
        read.copy.src = reinterpret_cast<uint64_t>(readback.data());
        read.copy.tex = &read.snapshot;
        read.copy.r = {1, 0, 0, 1, 2, 1};
        read.snapshot = transfer.snapshots[0];
        read.end = {OP_END, sizeof(op_hdr)};
        replay.submit(std::as_bytes(std::span(&read, 1)));
        constexpr std::array<uint8_t, 16> expected{
            255, 255, 0, 255, 0x7f, 0x7f, 0x7f, 0x7f,
            0, 0, 0, 0, 0x7f, 0x7f, 0x7f, 0x7f};
        if (readback != expected)
            throw std::runtime_error("NVN texture-to-buffer copy lost pixels or overwrote row padding");
        std::puts("NVN texture-to-buffer subrectangle and row stride passed");
    }
    const struct {
        op_hdr program;
        p_bind_program shader;
        op_hdr bind_source;
        p_bind_buf source;
        op_hdr bind_neighbor;
        p_bind_buf neighbor;
        op_hdr bind_storage;
        p_bind_buf storage;
        op_hdr set_pool;
        p_set_pool pool;
        op_hdr bind_texture;
        p_bind_tex1 texture;
        op_hdr dispatch;
        p_dispatch groups;
        op_hdr end;
    } constant_test{
        {OP_BIND_PROGRAM, 24}, {&bounded_constants, NVN_SHADER_STAGE_COMPUTE_BIT},
        {OP_BIND_UBO, 32}, {NVN_SHADER_STAGE_COMPUTE, 0, reinterpret_cast<uint64_t>(source_constants.data()),
                            sizeof(source_constants)},
        {OP_BIND_UBO, 32}, {NVN_SHADER_STAGE_COMPUTE, 1, reinterpret_cast<uint64_t>(neighbor_constants.data()),
                            sizeof(neighbor_constants)},
        {OP_BIND_SSBO, 32}, guest_dispatch.storage_payload,
        {OP_SET_TEX_POOL, 16}, {&texture_pool},
        {OP_BIND_TEX1, 32}, {NVN_SHADER_STAGE_COMPUTE, 0, 0, 0, 0},
        {OP_DISPATCH, 40}, {2, 1, 1, 0, 0},
        {OP_END, 8},
    };
    const auto dispatch_bytes = std::as_bytes(std::span(&constant_test, 1));
    bool incomplete_dispatch_rejected = false;
    try {
        replay.submit(dispatch_bytes.first(dispatch_bytes.size() - sizeof(op_hdr)));
    } catch (const std::runtime_error &error) {
        incomplete_dispatch_rejected = std::string_view(error.what()) == "Missing NVN END record";
    }
    if (!incomplete_dispatch_rejected || guest_values[0] != 9)
        throw std::runtime_error("An incomplete dispatch reached the GPU");
    replay.submit(dispatch_bytes);
    if (guest_values[0] < 255 || guest_values[1] < 255)
        throw std::runtime_error("D3D12 failed to read a 2D render target through a one-layer array view");
    if (guest_values[0] != 371 || guest_values[1] != 354)
        throw std::runtime_error("D3D12 constant buffer read crossed into a neighboring upload");
    // Both source sizes share the same 256-byte CBV class. A shorter
    // replacement must zero the old high bytes and leave its neighbor intact.
    source_constants[0] = 0x1234562d;
    replay.submit(dispatch_bytes);
    if (guest_values[0] != 0x1234562d + 354 || guest_values[1] != 354)
        throw std::runtime_error("D3D12 reused stale constant data");
    auto short_constants = constant_test;
    short_constants.source.size = 1;
    replay.submit(std::as_bytes(std::span(&short_constants, 1)));
    if (guest_values[0] != 0x2d + 354 || guest_values[1] != 354)
        throw std::runtime_error("D3D12 reused stale constant padding");
    source_constants[0] = 17;
    replay.submit(dispatch_bytes);
    std::puts("Dynamically indexed NVN constants and one-layer array views passed");

    {
        const auto saved = descriptor;
        std::array<uint16_t, 4> rgb565{0x001f, 0xf800, 0, 0};
        descriptor.texture = transfer.snapshots[0];
        descriptor.texture.serial = 0x3f08;
        descriptor.texture.d.format = NVN_FORMAT_RGB565;
        descriptor.texture.d.stride = 2 * sizeof(uint16_t);
        descriptor.texture.mem = reinterpret_cast<uint8_t *>(rgb565.data());
        descriptor.texture.L.size = sizeof(rgb565);
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 371 || guest_values[1] != 354)
            throw std::runtime_error("NVN RGB565 sampled the low red bits as blue");
        descriptor = saved;
        std::puts("NVN RGB565 sampled channel order passed");
    }

    {
        const auto saved = descriptor;
        std::array<uint8_t, 8> rg{0x81, 0x7f};
        descriptor.texture = transfer.snapshots[0];
        descriptor.texture.serial = 0x3f09;
        descriptor.texture.d.format = NVN_FORMAT_RG8SN;
        descriptor.texture.d.stride = 4;
        descriptor.texture.mem = rg.data();
        descriptor.texture.L.size = rg.size();
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 17u + 99u - 255u || guest_values[1] != 99u - 255u)
            throw std::runtime_error("NVN RG8SN lost the negative red channel");
        descriptor.view.set_swizzle = 1;
        descriptor.view.swz[0] = NVN_TEXTURE_SWIZZLE_G;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 371 || guest_values[1] != 354)
            throw std::runtime_error("NVN RG8SN lost the positive green channel");
        descriptor = saved;
        std::puts("NVN RG8SN signed texture sampling passed");
    }

    {
        // Exercise actual resource creation, including the integer aliases,
        // packed formats and both BC6H encodings. Combined depth/stencil
        // attachments have their own resource and plane views.
        for (int f = NVN_FORMAT_R8; f <= NVN_FORMAT_BGRA8_SRGB; ++f) {
            if (f == NVN_FORMAT_DEPTH24 || f == NVN_FORMAT_DEPTH24_STENCIL8 ||
                f == NVN_FORMAT_DEPTH32F_STENCIL8 || f == NVN_FORMAT_BGR5 || f == NVN_FORMAT_A1BGR5 ||
                (f >= NVN_FORMAT_RGBA_ASTC_4x4 && f <= NVN_FORMAT_RGBA_ASTC_12x12_SRGB)) continue;
            try {
                replay.add_texture(0x40000 + f, 0, f, 8, 8);
            } catch (const std::exception &error) {
                throw std::runtime_error("NVN sampled format " + std::to_string(f) + ": " + error.what());
            }
        }
        const auto saved = descriptor;
        std::array<uint32_t, 16> pixels{};
        auto sample = [&](int format, uint32_t bits, int component, int expected) {
            pixels[0] = bits;
            descriptor.texture = transfer.snapshots[0];
            descriptor.texture.serial = 0x50000 + format;
            descriptor.texture.d.format = format;
            descriptor.texture.d.stride = 32;
            descriptor.texture.mem = reinterpret_cast<uint8_t *>(pixels.data());
            descriptor.texture.L.size = sizeof(pixels);
            descriptor.view.set_swizzle = component != NVN_TEXTURE_SWIZZLE_R;
            descriptor.view.swz[0] = component;
            replay.submit(dispatch_bytes);
            if (guest_values[0] != uint32_t(116 + expected))
                throw std::runtime_error("Incorrect sampled NVN format " + std::to_string(format) +
                                         " value " + std::to_string(guest_values[0]));
        };
        sample(NVN_FORMAT_RGB10A2SN, 0x201, NVN_TEXTURE_SWIZZLE_R, -255);
        sample(NVN_FORMAT_RGB32F, 0x3f800000, NVN_TEXTURE_SWIZZLE_R, 255);
        sample(NVN_FORMAT_RGB8, 0xff, NVN_TEXTURE_SWIZZLE_R, 255);
        sample(NVN_FORMAT_RGBA4, 0x000f, NVN_TEXTURE_SWIZZLE_R, 255);
        sample(NVN_FORMAT_RGB5A1, 0x001f, NVN_TEXTURE_SWIZZLE_R, 255);
        sample(NVN_FORMAT_BGRA8, 0xff0000, NVN_TEXTURE_SWIZZLE_R, 255);
        sample(NVN_FORMAT_RGBA16SN, 0x8001, NVN_TEXTURE_SWIZZLE_R, -255);
        sample(NVN_FORMAT_RG32F, 0xbf800000, NVN_TEXTURE_SWIZZLE_R, -255);
        descriptor = saved;
        std::puts("NVN sampled format registration and packed texture channels passed");
    }

    {
        const auto saved = descriptor;
        constexpr uint64_t serial = 0x3f03;
        descriptor.texture.serial = serial;
        descriptor.view = {};
        replay.add_color_target(serial, width, height);
        dmsh_vk_bind image_binding{};
        image_binding.kind = DMSH_VK_KIND_IMG;
        image_binding.binding = 4;
        image_binding.count = 1;
        image_binding.flags = DMSH_VK_BF_RW;
        image_binding.dim = 1;
        prog_t image_program{};
        image_program.serial = 0x3f04;
        replay.add_guest_graphics(image_program.serial, {}, {},
            {std::as_bytes(std::span(selftest_write_image_dxil)), std::span(&image_binding, 1), {}});
        struct ImageBinding { int32_t stage, first, count, defer; uint64_t source, handle; };
        static_assert(offsetof(ImageBinding, handle) == offsetof(p_bind_handles, h));
        const struct {
            op_hdr program;
            p_bind_program shader;
            op_hdr set_pool;
            p_set_pool pool;
            op_hdr bind_image;
            ImageBinding image;
            op_hdr dispatch;
            p_dispatch groups;
            op_hdr repeat_dispatch;
            p_dispatch repeat_groups;
            op_hdr end;
        } image_test{
            {OP_BIND_PROGRAM, 24}, {&image_program, NVN_SHADER_STAGE_COMPUTE_BIT},
            {OP_SET_TEX_POOL, 16}, {&texture_pool},
            {OP_BIND_IMG, sizeof(op_hdr) + sizeof(ImageBinding)}, {NVN_SHADER_STAGE_COMPUTE, 0, 1, 0, 0, 0},
            {OP_DISPATCH, 40}, {1, 1, 1, 0, 0},
            {OP_DISPATCH, 40}, {1, 1, 1, 0, 0},
            {OP_END, 8},
        };
        replay.submit(std::as_bytes(std::span(&image_test, 1)));
        const auto pixels = replay.read_color_target(serial);
        if (pixels.size() < 8 || pixels[1] != std::byte{0} || pixels[5] != std::byte{255})
            throw std::runtime_error("NVN image UAV did not write back the selected pixel");
        replay.remove_color_target(serial);
        descriptor = saved;
        std::puts("NVN writable image compute and pixel readback passed");
    }

#ifdef NVN_D3D12_ASTC
    {
        const auto saved = descriptor;
        descriptor.view.min_layer = descriptor.view.base_level = 1;
        descriptor.view.nlayers = descriptor.view.nlevels = 1;
        descriptor.texture = array_image;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 371 || guest_values[1] != 354)
            throw std::runtime_error("Wrong ASTC array layer or mip in D3D12 upload");
        descriptor.texture = changed_image;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 116 || guest_values[1] != 99)
            throw std::runtime_error("Stale ASTC array data after guest write");
        descriptor.texture = bc_array;
        // A private copy can reach the queue before a malformed guest
        // stream is rejected. A retry must sample the new CPU bytes.
        bool array_rejected = false;
        try {
            replay.submit(dispatch_bytes.first(dispatch_bytes.size() - sizeof(op_hdr)));
        } catch (const std::runtime_error &error) {
            array_rejected = std::string_view(error.what()) == "Missing NVN END record";
        }
        if (!array_rejected || guest_values[0] != 116 || guest_values[1] != 99)
            throw std::runtime_error("Incomplete array dispatch changed guest storage");
        bc_blocks.at(bc_array.L.layer_size + nvn_tex_level_offset(&bc_array.d, 1)) = 83;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 199 || guest_values[1] != 182)
            throw std::runtime_error("Wrong BC5 array layer or mip in D3D12 upload");
        descriptor.view.min_layer = descriptor.view.base_level = 0;
        descriptor.texture = bc_image;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 193 || guest_values[1] != 176)
            throw std::runtime_error("Wrong learned BC5 source");
        descriptor.texture = changed_bc;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 149 || guest_values[1] != 132)
            throw std::runtime_error("Stale BC5 snapshot after guest write");
        replay.remove_color_target(bc_image.serial);
        if (std::getenv("DM_D3D12_TEST_SAMPLED_REUSE")) {
            auto replacement = bc_image;
            replacement.serial = 0x801;
            bc_source[0] = 61;
            descriptor.texture = replacement;
            replay.submit(dispatch_bytes);
            if (guest_values[0] != 177 || guest_values[1] != 160)
                throw std::runtime_error("Sampled texture range retained the previous pixels");
            descriptor.texture = changed_bc;
            replay.submit(dispatch_bytes);
            if (guest_values[0] != 149 || guest_values[1] != 132)
                throw std::runtime_error("Sampled texture placement overwrote a live neighbor");
            replay.remove_color_target(replacement.serial);
            std::puts("NVN sampled texture replacement and neighbor passed");
        }
        replay.remove_color_target(changed_bc.serial);
        std::puts("NVN small BC5 sampling and post-registration mutation passed");
        if (!changed_burst.empty()) {
            for (const auto &image : burst) {
                descriptor.texture = image;
                replay.submit(dispatch_bytes);
                const unsigned red = image.serial == burst.back().serial ? 255 : 0;
                if (guest_values[0] != 116 + red || guest_values[1] != 99 + red)
                    throw std::runtime_error("Incorrect ASTC burst pixel after guest write");
                replay.remove_color_target(image.serial);
            }
            std::puts("NVN ASTC burst and last-image mutation passed");
        }
        if (!pressure_source.empty()) {
            descriptor.texture = bc_pressure.back();
            replay.submit(dispatch_bytes);
            if (guest_values[0] != 149 || guest_values[1] != 132)
                throw std::runtime_error("Stale BC5 image after prefetch budget exhaustion");
            descriptor.texture = medium_pressure.back();
            replay.submit(dispatch_bytes);
            if (guest_values[0] != 149 || guest_values[1] != 132)
                throw std::runtime_error("Stale BC5 image in rolling prefetch window");
            for (const auto &image : medium_pressure) replay.remove_color_target(image.serial);
            for (const auto &image : bc_pressure) replay.remove_color_target(image.serial);
            std::puts("NVN BC5 pressure mutation passed");
        }
        if (!large_blocks.empty()) {
            for (unsigned i = 0; i < 3; ++i) {
                if (i) {
                    ++large_bc.serial;
                    replay.prefetch_texture(&large_bc);
                }
                if (i == 2) large_blocks[0] = 33;
                descriptor.texture = large_bc;
                replay.submit(dispatch_bytes);
                const unsigned red = i == 2 ? 33 : 77;
                if (guest_values[0] != 116 + red || guest_values[1] != 99 + red)
                    throw std::runtime_error("Stale large BC5 image after replacement");
                replay.remove_color_target(large_bc.serial);
            }
            std::puts("NVN retired BC5 sampling and mutation passed");
        }
        replay.remove_color_target(retired.serial);
        retired_bytes[8] = retired_bytes[9] = 255;
        descriptor.texture = retired;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 371 || guest_values[1] != 354)
            throw std::runtime_error("Retired ASTC prefetch survived texture replacement");
        replay.remove_color_target(retired.serial);
        std::puts("NVN replacement after unused ASTC prefetch passed");
        descriptor = saved;
        replay.remove_color_target(array_image.serial);
        replay.remove_color_target(changed_image.serial);
        replay.remove_color_target(bc_array.serial);
        std::puts("NVN ASTC array mip, layer and post-registration mutation passed");
        std::puts("NVN BC5 array mip and layer passed");
    }
#endif

    const struct {
        op_hdr update;
        uint64_t address, size;
        uint32_t value, padding;
        op_hdr end;
    } uniform_update{{OP_UPDATE_UB, 32}, reinterpret_cast<uint64_t>(source_constants.data()),
                     sizeof(uint32_t), 23, 0, {OP_END, 8}};
    const auto update_bytes = std::as_bytes(std::span(&uniform_update, 1));
    const std::array updated_uniforms{dispatch_bytes, dispatch_bytes, update_bytes, dispatch_bytes, dispatch_bytes};
    size_t update_index = 0;
    replay.submit_batch(updated_uniforms, false, 0, update_index);
    if (guest_values[0] != 377 || guest_values[1] != 354)
        throw std::runtime_error("D3D12 uniform view still points to a snapshot from before the update");
    source_constants[0] = 17;
    std::puts("NVN uniform updates refresh views at the same address within one submission");

    {
        // Both views begin at the same guest address. Only the larger
        // view contains source[16], and only that view overlaps the write.
        std::array<uint32_t, 68> words{17};
        words[64] = 11;
        std::array<std::array<uint32_t, 4>, 6> results{};
        std::array draws{constant_test, constant_test, constant_test,
                         constant_test, constant_test, constant_test};
        std::array<std::span<const std::byte>, 7> records{};
        auto patch = uniform_update;
        patch.address = reinterpret_cast<uint64_t>(&words[64]);
        records[3] = std::as_bytes(std::span(&patch, 1));
        for (size_t i = 0; i < draws.size(); ++i) {
            auto &draw = draws[i];
            draw.source.addr = reinterpret_cast<uint64_t>(words.data());
            if (i == 1 || i == 5) draw.source.size = sizeof(words);
            if (i == 2 || i == 4) draw.source.addr = draw.source.size = 0;
            draw.storage.addr = reinterpret_cast<uint64_t>(results[i].data());
            records[i + (i >= 3)] = std::as_bytes(std::span(&draw, 1));
        }
        size_t index = 0;
        replay.submit_batch(records, false, 0, index);
        constexpr uint32_t first[]{371, 371, 354, 371, 354, 371};
        constexpr uint32_t second[]{354, 365, 354, 354, 354, 377};
        for (size_t i = 0; i < results.size(); ++i)
            if (results[i][0] != first[i] || results[i][1] != second[i])
                throw std::runtime_error("Incorrect nested or null NVN constant buffer view");
        std::puts("NVN nested and null constant buffer views passed");
    }

    {
        // Read once to populate the cache, then update the first 16 bytes
        // through storage and consume them before the submission fence.
        auto writer = guest_dispatch;
        writer.storage_payload.addr = constant_test.source.addr;
        const std::span<const std::byte> write = std::as_bytes(std::span(&writer, 1));
        const std::array records{dispatch_bytes, write, dispatch_bytes};
        size_t index = 0;
        replay.submit_batch(records, false, 0, index);
        if (source_constants[0] != 23 || guest_values[0] != 377 || guest_values[1] != 354)
            throw std::runtime_error("NVN uniform missed a prior shader storage write");
        const std::array overwrite{write, update_bytes, dispatch_bytes};
        index = 0;
        replay.submit_batch(overwrite, false, 0, index);
        if (source_constants[0] != 23 || guest_values[0] != 377 || guest_values[1] != 354)
            throw std::runtime_error("NVN storage lost a subsequent uniform update");
        source_constants = {17};
        std::puts("NVN compute storage writes visible to subsequent uniform reads passed");
        // Registered test buffers select a different copy path. Use the
        // guest address space here, as in the Windows graphics bridge.
        nvn_d3d12::Replay copies;
        copies.set_guest_access(texture_access);
        copies.add_color_target(texture_serial, width, height);
        copies.add_graphics_program(&program, std::as_bytes(std::span(selftest_vertex_dxil)),
                                    std::as_bytes(std::span(selftest_fragment_dxil)));
        auto red = frame;
        red.attachments.color[0] = &red.snapshots[0];
        red.clear_payload = {0, 0xF, {1, 0, 0, 1}};
        copies.submit(std::as_bytes(std::span(&red, 1)));
        copies.add_guest_graphics(guest_compute.serial, {}, {},
            {std::as_bytes(std::span(selftest_compute_dxil)), std::span(&storage, 1), {}});
        copies.add_guest_graphics(bounded_constants.serial, {}, {},
            {std::as_bytes(std::span(selftest_bounded_constants_dxil)), bindings, {}});
        std::array<uint32_t, 4> producer{0, 17, 0, 0};
        writer.storage_payload.addr = reinterpret_cast<uint64_t>(producer.data());
        const struct {
            op_hdr copy;
            p_copy_b2b payload;
            op_hdr end;
        } patch{{OP_COPY_B2B, 32}, {writer.storage_payload.addr + 4, constant_test.source.addr, 4}, {OP_END, 8}};
        const auto patch_bytes = std::as_bytes(std::span(&patch, 1));
        const std::array copied{dispatch_bytes, write, patch_bytes, write, dispatch_bytes};
        index = 0;
        copies.submit_batch(copied, false, 0, index);
        if (producer[1] != 29 || source_constants[0] != 23 || source_constants[1] ||
            guest_values[0] != 377 || guest_values[1] != 354)
            throw std::runtime_error("NVN storage copy mismatch: " + std::to_string(producer[1]) + " " +
                std::to_string(source_constants[0]) + " " + std::to_string(source_constants[1]) + " " +
                std::to_string(guest_values[0]) + " " + std::to_string(guest_values[1]));
        // Feed a different GPU result through the same snapshot after the
        // previous fence. A stale allocation would still expose 23.
        producer[1] = 31;
        source_constants = {17};
        index = 0;
        copies.submit_batch(copied, false, 0, index);
        if (producer[1] != 43 || source_constants[0] != 37 ||
            guest_values[0] != 391 || guest_values[1] != 354)
            throw std::runtime_error("NVN reused uniform snapshot missed new storage contents");
        source_constants = {17};
        std::puts("NVN partial storage copy into cached uniform passed");
    }

    {
        prog_t feedback{};
        feedback.serial = 0xf2;
        // Query the same attachment before the pixel stage reads its contents.
        auto size_view = sampled_view;
        size_view.binding = 1;
        nvn_d3d12::GraphicsShader vertex{std::as_bytes(std::span(selftest_dimensions_dxil)),
                                         std::span(&size_view, 1), {}, 0};
        vertex.dimensions_only = true;
        replay.add_guest_graphics(feedback.serial, vertex,
            {std::as_bytes(std::span(selftest_feedback_dxil)), std::span(&sampled_view, 1), {}, 0});
        const struct {
            op_hdr set_pool;
            p_set_pool pool;
            op_hdr bind_dimensions;
            p_bind_tex1 dimensions;
            op_hdr bind_texture;
            p_bind_tex1 texture;
            op_hdr end;
        } inputs{{OP_SET_TEX_POOL, 16}, {&texture_pool},
                 {OP_BIND_TEX1, 32}, {NVN_SHADER_STAGE_VERTEX, 0, 0, 0, 0},
                 {OP_BIND_TEX1, 32}, {NVN_SHADER_STAGE_FRAGMENT, 0, 0, 0, 0}, {OP_END, 8}};
        auto first = frame;
        first.attachments.color[0] = &first.snapshots[0];
        first.clear_payload = {0, 15, {0, 0, 1, 1}};
        first.program_payload.prog = &feedback;
        auto second = first;
        second.attachments.color[0] = &second.snapshots[0];
        second.clear_payload.mask = 0;
        const std::array lists{std::as_bytes(std::span(&inputs, 1)), std::as_bytes(std::span(&first, 1)),
                               std::as_bytes(std::span(&second, 1))};
        size_t index = 0;
        for (unsigned round = 0; round < 2; ++round) {
            replay.submit_batch(lists, false, 0, index);
            // Both draws sample the current attachment. Blue becomes red, then green.
            if (pixel(8, 8) != std::array<uint8_t, 4>{0, 255, 0, 255} ||
                pixel(0, 0) != std::array<uint8_t, 4>{0, 0, 255, 255})
                throw std::runtime_error("Stale D3D12 render feedback snapshot");
        }
        if (std::getenv("DM_D3D12_TEST_FEEDBACK_PREDICATE")) {
            const struct {
                op_hdr reset;
                uint64_t type;
                op_hdr end;
            } reset{{OP_RESET_COUNTER, 16}, NVN_COUNTER_TYPE_SAMPLES_PASSED, {OP_END, 8}};
            struct Clip {
                op_hdr set{OP_SCISSOR, 8 + sizeof(p_scissor)};
                p_scissor rect;
                op_hdr end{OP_END, 8};
            };
            const Clip corner{{OP_SCISSOR, 8 + sizeof(p_scissor)}, {0, 0, 1, 1}};
            const Clip full{{OP_SCISSOR, 8 + sizeof(p_scissor)}, {0, 0, width, height}};
            NVNcounterData coverage{};
            const struct {
                op_hdr report;
                std::array<uint64_t, 2> payload;
                op_hdr end;
            } report{{OP_REPORT_COUNTER, 24}, {NVN_COUNTER_TYPE_SAMPLES_PASSED, reinterpret_cast<uint64_t>(&coverage)},
                     {OP_END, 8}};
            const auto start = std::as_bytes(std::span(&reset, 1)).subspan(0);
            const auto finish = std::as_bytes(std::span(&report, 1)).subspan(0);
            const std::array single{start, lists[0], lists[1], finish};
            replay.submit_batch(single, false, 0, index);
            const auto visible_samples = coverage.counter;
            // Visible blue-to-red draw, then an empty draw, then red-to-green.
            // A clear after the empty draw must replace the cached pixels.
            auto last = second;
            last.attachments.color[0] = &last.snapshots[0];
            const std::array batch{start, lists[0], lists[1],
                                   std::as_bytes(std::span(&corner, 1)).subspan(0), lists[2],
                                   std::as_bytes(std::span(&full, 1)).subspan(0),
                                   std::as_bytes(std::span(&last, 1)).subspan(0), finish};
            replay.submit_batch(batch, false, 0, index);
            if (!visible_samples || coverage.counter != 2 * visible_samples)
                throw std::runtime_error("Feedback predicate changed the guest samples-passed total");
            if (pixel(8, 8) != std::array<uint8_t, 4>{0, 255, 0, 255})
                throw std::runtime_error("Incorrect feedback after an occluded draw");
            last.clear_payload.mask = 15;
            replay.submit_batch(batch, false, 0, index);
            if (pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255})
                throw std::runtime_error("Feedback predicate skipped a clear");
            std::puts("NVN feedback predicate visible, occluded and clear checks passed");
        }
        // Skip a segment and change the source. A retained snapshot from
        // the blue clear must be overwritten before the first draw.
        replay.submit(std::as_bytes(std::span(&first.end, 1)));
        first.clear_payload = {0, 15, {0, 1, 0, 1}};
        replay.submit_batch(lists, false, 0, index);
        if (pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255} ||
            pixel(0, 0) != std::array<uint8_t, 4>{0, 255, 0, 255})
            throw std::runtime_error("Stale D3D12 feedback after skipped submission");
        std::puts("NVN feedback resets after a skipped submission");
        first.clear_payload = {0, 15, {0, 0, 1, 1}};
        {
            // Rebind the first attachment as a sampled, unwritten second
            // slot. Only SV_Target0 is in this pixel shader's signature.
            std::array<uint8_t, width * height * 4> output{};
            auto mixed = first;
            mixed.attachments.n = 2;
            mixed.attachments.color[0] = &mixed.snapshots[0];
            mixed.attachments.color[1] = &mixed.snapshots[1];
            mixed.snapshots[1] = first.snapshots[0];
            mixed.snapshots[0].serial = 0xf203;
            replay.add_color_target(mixed.snapshots[0].serial, width, height,
                                    std::as_writable_bytes(std::span(output)));
            const std::array draws{lists[0], lists[1], std::as_bytes(std::span(&mixed, 1))};
            index = 0;
            replay.submit_batch(draws, false, 0, index);
            const auto center = (8 * width + 8) * 4;
            if (pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255} ||
                std::memcmp(output.data() + center, "\x00\xff\x00\xff", 4))
                throw std::runtime_error("Incorrect D3D12 sampled color attachment with no pixel output");
            replay.remove_color_target(mixed.snapshots[0].serial);
            std::puts("NVN sampled attachment outside the pixel output signature passed");
        }
        {
            auto depth_frame = first;
            depth_frame.attachments.color[0] = &depth_frame.snapshots[0];
            auto &depth_attachment = depth_frame.snapshots[1];
            depth_frame.attachments.depth = &depth_attachment;
            depth_attachment = depth_frame.snapshots[0];
            depth_attachment.d.target = NVN_TEXTURE_TARGET_2D;
            depth_attachment.d.depth = depth_attachment.d.levels = 1;
            depth_attachment.d.format = NVN_FORMAT_DEPTH24_STENCIL8;
            depth_attachment.serial = 0xf202;
            nvn_tex_layout(&depth_attachment.d, &depth_attachment.L);
            const auto color_descriptor = descriptor;
            descriptor.texture = depth_attachment;
            const struct {
                op_hdr clear;
                p_clear_ds value;
                op_hdr end;
            } clear{{OP_CLEAR_DS, sizeof(op_hdr) + sizeof(p_clear_ds)}, {0.5f, 1, 0, 0}, {OP_END, 8}};
            ds_st depth_test{};
            depth_test.dt = 1;
            depth_test.df = NVN_DEPTH_FUNC_LESS;
            const struct {
                op_hdr set_state;
                int32_t kind;
                std::array<uint32_t, 2> data;
                uint32_t padding;
                op_hdr end;
            } read_only{{OP_BIND_STATE, 24}, 5, std::bit_cast<std::array<uint32_t, 2>>(depth_test), 0, {OP_END, 8}};
            const auto frame_bytes = std::as_bytes(std::span(&depth_frame, 1));
            const auto draw = frame_bytes.subspan(offsetof(decltype(depth_frame), draw));
            const std::array depth_lists{lists[0], frame_bytes, std::as_bytes(std::span(&clear, 1)),
                                         std::as_bytes(std::span(&read_only, 1)), draw, draw};
            replay.submit_batch(depth_lists, false, 0, index);
            const auto sampled = pixel(8, 8);
            if (sampled[0] != 0 || sampled[1] < 127 || sampled[1] > 128 || sampled[2] != 0 || sampled[3] != 255 ||
                pixel(0, 0) != std::array<uint8_t, 4>{0, 0, 255, 255})
                throw std::runtime_error("D3D12 read-only depth test and sampling produced incorrect pixels");
            descriptor = color_descriptor;
            replay.remove_color_target(depth_attachment.serial);
            std::puts("NVN simultaneous depth test and read-only depth sampling passed");
        }
        // Sample slice 5 twice. The first draw changes blue to red there,
        // and the second must see red when writing green to slice 0.
        const auto saved_descriptor = descriptor;
        auto &array = first.snapshots[0];
        array.serial = 0xf201;
        array.d.target = NVN_TEXTURE_TARGET_2D_ARRAY;
        array.d.depth = array.L.layers = 6;
        array.d.levels = 2;
        second.snapshots[0] = array;
        descriptor.texture = array;
        descriptor.view.min_layer = 5;
        descriptor.view.nlayers = descriptor.view.nlevels = 1;
        first.attachments.has_cview[0] = second.attachments.has_cview[0] = 1;
        auto &face = first.attachments.cview[0];
        face.set_layers = face.nlayers = face.set_levels = face.nlevels = 1;
        face.min_layer = 5;
        second.attachments.cview[0] = face;
        second.attachments.cview[0].min_layer = 0;
        for (const auto mask : {0u, 15u}) {
            // A clear of slice 0 before the second draw adds another write.
            second.clear_payload.mask = mask;
            replay.submit_batch(lists, false, 0, index);
            const auto result = replay.read_color_target(array.serial);
            const auto center = (8 * width + 8) * 4;
            if (result[center] != std::byte{} || result[center + 1] != std::byte{255} ||
                result[center + 2] != std::byte{})
                throw std::runtime_error("Stale D3D12 feedback across array slices");
        }
        replay.remove_color_target(array.serial);
        descriptor = saved_descriptor;
        std::puts("NVN array feedback refreshes the written slice");
        replay.remove_guest_graphics(feedback.serial);
        std::puts("NVN consecutive feedback draws and D3D12 pixel readback passed");
    }

    descriptor.texture = transfer.snapshots[0];
    auto promotion = frame;
    promotion.snapshots[0] = descriptor.texture;
    promotion.attachments.color[0] = &promotion.snapshots[0];
    promotion.clear_payload = {0, 15, {1, 0, 0, 1}};
    promotion.program = promotion.end;
    const auto promote_and_clear = std::as_bytes(std::span(&promotion, 1))
        .first(offsetof(decltype(promotion), program_payload));
    const std::array promotion_lists{dispatch_bytes, dispatch_bytes, promote_and_clear,
                                     dispatch_bytes, dispatch_bytes};
    size_t promotion_index = 0;
    replay.submit_batch(promotion_lists, false, 0, promotion_index);
    if (guest_values[0] != 371 || guest_values[1] != 354)
        throw std::runtime_error("D3D12 sampled view did not follow the texture's promotion to an attachment");
    std::puts("NVN sampled view follows a promoted attachment within one submission");

    // A matching target can skip one submission before being reused.
    auto &mip = promotion.snapshots[0];
    mip = frame.snapshots[0];
    mip.d.target = NVN_TEXTURE_TARGET_2D;
    mip.d.depth = 1;
    mip.d.levels = 2;
    mip.serial = 112;
    promotion.attachments.has_cview[0] = 1;
    auto &view = promotion.attachments.cview[0];
    view.set_levels = 1;
    view.base_level = view.nlevels = 1;
    descriptor.texture = mip;
    descriptor.view.base_level = descriptor.view.nlevels = 1;
    replay.submit(promote_and_clear);
    replay.submit(dispatch_bytes);
    if (guest_values[0] != 371 || guest_values[1] != 354)
        throw std::runtime_error("D3D12 color clear did not reach mip 1");
    replay.remove_color_target(mip.serial);
    replay.submit(std::as_bytes(std::span(&frame, 1)));
    ++mip.serial;
    view.base_level = 0;
    descriptor.texture = mip;
    replay.submit(promote_and_clear);
    replay.submit(dispatch_bytes);
    if (guest_values[0] != 116 || guest_values[1] != 99)
        throw std::runtime_error("D3D12 replacement color target kept retired mip pixels");
    std::puts("NVN color target replacement resets the untouched mip");

    {
        // Keep one live neighbor while cycling another allocation through
        // retirement, expiration and a new layout at the same base extent.
        auto transient = promotion;
        auto &image = transient.snapshots[0];
        image.serial = 0xace0;
        transient.attachments.color[0] = &image;
        transient.clear_payload = {0, 15, {0, 1, 0, 1}};
        const auto commands = std::as_bytes(std::span(&transient, 1)).first(promote_and_clear.size());
        replay.submit(commands);
        if (replay.read_color_target(image.serial)[1] != std::byte{255})
            throw std::runtime_error("D3D12 transient attachment lost its initial clear");
        replay.remove_color_target(image.serial);
        for (unsigned i = 0; i < 2; ++i)
            replay.submit(std::as_bytes(std::span(&transient.end, 1)));
        ++image.serial;
        image.d.levels = 3;
        transient.attachments.cview[0].base_level = 2;
        replay.submit(commands);
        const auto fresh = replay.read_color_target(image.serial);
        const auto neighbor = replay.read_color_target(mip.serial);
        if (fresh[0] != std::byte{} || fresh[1] != std::byte{} ||
            neighbor[0] != std::byte{255} || neighbor[1] != std::byte{})
            throw std::runtime_error("D3D12 replacement leaked pixels or corrupted its neighbor");
        replay.remove_color_target(image.serial);
        std::puts("NVN attachment replacement preserves the live neighbor");
    }

    {
        auto layers = promotion;
        auto &array = layers.snapshots[0];
        array.serial = 0xaba0;
        array.d.target = NVN_TEXTURE_TARGET_2D_ARRAY;
        array.d.depth = array.L.layers = 6;
        layers.attachments.color[0] = &array;
        auto &face = layers.attachments.cview[0];
        face.set_layers = face.nlayers = 1;
        face.min_layer = face.base_level = 0;
        const auto draw_face = std::as_bytes(std::span(&layers, 1)).first(promote_and_clear.size());
        replay.submit(draw_face);
        face.min_layer = 5;
        face.base_level = 1;
        replay.submit(draw_face);
        descriptor.texture = array;
        descriptor.view.min_layer = 5;
        descriptor.view.nlayers = 1;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 371 || guest_values[1] != 354 ||
            replay.read_color_target(array.serial)[0] != std::byte{255})
            throw std::runtime_error("D3D12 array clear did not reach both slices");
        replay.remove_color_target(array.serial);
        ++array.serial;
        face.min_layer = 2;
        face.base_level = 0;
        replay.submit(draw_face);
        descriptor.texture = array;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 116 || guest_values[1] != 99 ||
            replay.read_color_target(array.serial)[0] != std::byte{})
            throw std::runtime_error("D3D12 array replacement kept retired slice pixels");
        descriptor.view.min_layer = descriptor.view.nlayers = 0;
        replay.remove_color_target(array.serial);
        std::puts("NVN array replacement resets untouched slices across mips");
    }

    // Read mip 1 through the compute shader before and after retiring the DSV.
    struct {
        op_hdr header;
        p_set_rt targets;
        tex_t snapshot;
        op_hdr clear;
        p_clear_ds value;
        op_hdr end;
    } depth{};
    depth.header = {OP_SET_RT, offsetof(decltype(depth), clear)};
    depth.targets.depth = &depth.snapshot;
    depth.targets.has_dview = 1;
    depth.targets.dview.set_levels = 1;
    depth.targets.dview.base_level = depth.targets.dview.nlevels = 1;
    depth.snapshot = frame.snapshots[0];
    depth.snapshot.d.target = NVN_TEXTURE_TARGET_2D;
    depth.snapshot.d.depth = 1;
    depth.snapshot.d.levels = 2;
    depth.snapshot.d.format = NVN_FORMAT_DEPTH24_STENCIL8;
    depth.snapshot.serial = 110;
    nvn_tex_layout(&depth.snapshot.d, &depth.snapshot.L);
    std::vector<uint8_t> depth_storage(depth.snapshot.L.size * 2);
    depth.snapshot.mem = depth_storage.data();
    depth.clear = {OP_CLEAR_DS, sizeof(op_hdr) + sizeof(p_clear_ds)};
    depth.value = {1, 1, 37, 255};
    depth.end = {OP_END, sizeof(op_hdr)};
    descriptor.view.base_level = descriptor.view.nlevels = 1;
    descriptor.texture = depth.snapshot;
    const auto depth_bytes = std::as_bytes(std::span(&depth, 1));
    replay.submit(depth_bytes);
    replay.submit(dispatch_bytes);
    if (guest_values[0] != 371 || guest_values[1] != 354)
        throw std::runtime_error("D3D12 depth clear did not reach mip 1");
    // A second NVN object over the same storage must see the first clear.
    // A disjoint range must stay independent. Retire the original first.
    const auto original_depth = depth.snapshot;
    depth.clear = depth.end;
    const auto select_only = depth_bytes.first(offsetof(decltype(depth), value));
    depth.snapshot.serial = 911;
    replay.submit(select_only);
    descriptor.texture = depth.snapshot;
    replay.submit(dispatch_bytes);
    if (guest_values[0] != 371 || guest_values[1] != 354)
        throw std::runtime_error("D3D12 live depth alias lost the cleared mip");
    depth.snapshot.serial = 912;
    depth.snapshot.mem += depth.snapshot.L.size;
    depth.clear = {OP_CLEAR_DS, sizeof(op_hdr) + sizeof(p_clear_ds)};
    depth.value.depth = 0;
    replay.submit(depth_bytes);
    replay.remove_color_target(original_depth.serial);
    replay.submit(dispatch_bytes);
    if (guest_values[0] != 371 || guest_values[1] != 354)
        throw std::runtime_error("D3D12 depth alias changed after disjoint clear or retirement");
    replay.remove_color_target(912);
    depth.snapshot = descriptor.texture;
    std::puts("NVN live depth aliases preserve mip data across independent lifetimes");
    replay.remove_color_target(depth.snapshot.serial);
    depth.snapshot.serial = 111;
    descriptor.texture = depth.snapshot;
    depth.clear = depth.end;
    replay.submit(depth_bytes.first(offsetof(decltype(depth), value)));
    replay.submit(dispatch_bytes);
    if (guest_values[0] != 116 || guest_values[1] != 99)
        throw std::runtime_error("D3D12 replacement depth target kept retired pixels");
    std::puts("NVN depth target replacement resets the sampled mip");

    {
        const auto saved = descriptor;
        const auto prior = depth;
        depth.snapshot.serial = 0x3f07;
        depth.snapshot.mem = nullptr;
        depth.snapshot.d.target = NVN_TEXTURE_TARGET_2D_ARRAY;
        depth.snapshot.d.depth = 2;
        depth.snapshot.d.format = NVN_FORMAT_DEPTH16;
        nvn_tex_layout(&depth.snapshot.d, &depth.snapshot.L);
        depth.clear = {OP_CLEAR_DS, sizeof(op_hdr) + sizeof(p_clear_ds)};
        auto &view = depth.targets.dview;
        view.set_layers = view.nlayers = 1;
        for (unsigned layer : {1u, 0u}) {
            view.min_layer = layer;
            depth.value = {float(layer), 1, 0, 0};
            replay.submit(depth_bytes);
        }
        descriptor.texture = depth.snapshot;
        descriptor.view = view;
        descriptor.view.set_target = 1;
        descriptor.view.target = NVN_TEXTURE_TARGET_2D;
        for (unsigned layer : {0u, 1u}) {
            descriptor.view.min_layer = layer;
            replay.submit(dispatch_bytes);
            if (guest_values[0] != 116 + 255 * layer || guest_values[1] != 99 + 255 * layer)
                throw std::runtime_error("D3D12 depth array layer clear or sampling failed");
        }
        // The DXIL binding alone can request Texture2D. A whole array
        // starts at layer zero, while an implicit count starts at min_layer.
        descriptor.view.set_target = 0;
        descriptor.view.nlayers = 0;
        for (unsigned layer : {0u, 1u}) {
            descriptor.view.set_layers = layer != 0;
            descriptor.view.min_layer = layer;
            replay.submit(dispatch_bytes);
            if (guest_values[0] != 116 + 255 * layer || guest_values[1] != 99 + 255 * layer)
                throw std::runtime_error("D3D12 implicit 2D array slice selected the wrong layer");
        }
        replay.remove_color_target(depth.snapshot.serial);
        descriptor = saved;
        depth = prior;
        std::puts("NVN independent depth array mip clears and sampling passed");
        std::puts("NVN reflected 2D sampling of array ranges passed");
    }

    {
        const auto saved = descriptor;
        depth.targets.has_dview = 0;
        depth.snapshot.serial = 0x3f05;
        depth.snapshot.mem = nullptr;
        depth.snapshot.d.levels = 1;
        depth.snapshot.d.format = NVN_FORMAT_DEPTH16;
        depth.clear = {OP_CLEAR_DS, sizeof(op_hdr) + sizeof(p_clear_ds)};
        depth.value = {1, 1, 0, 0};
        replay.submit(depth_bytes);

        auto scaled_depth = transfer;
        scaled_depth.snapshots[0] = scaled_depth.snapshots[1] = depth.snapshot;
        auto &small = scaled_depth.snapshots[1];
        small.serial = 0x3f06;
        small.d.width = width / 2;
        small.d.height = height / 2;
        scaled_depth.copy.src = &scaled_depth.snapshots[0];
        scaled_depth.copy.dst = &small;
        scaled_depth.copy.sr = {0, 0, 0, width, height, 1};
        scaled_depth.copy.dr = {0, 0, 0, width / 2, height / 2, 1};
        replay.submit(std::as_bytes(std::span(&scaled_depth, 1)));
        descriptor.texture = small;
        descriptor.view.base_level = 0;
        replay.submit(dispatch_bytes);
        if (guest_values[0] != 371 || guest_values[1] != 354)
            throw std::runtime_error("D3D12 scaled NVN depth copy lost depth data");
        replay.remove_color_target(small.serial);
        replay.remove_color_target(depth.snapshot.serial);
        descriptor = saved;
        std::puts("NVN scaled depth copy and shader readback passed");
    }

    NVNcounterData timestamp{UINT64_MAX, 0};
    const struct {
        op_hdr report;
        std::array<uint64_t, 2> payload;
        op_hdr end;
    } marker{{OP_REPORT_COUNTER, 24}, {NVN_COUNTER_TYPE_TIMESTAMP_TOP, reinterpret_cast<uint64_t>(&timestamp)},
             {OP_END, 8}};
    replay.submit(std::as_bytes(std::span(&marker, 1)));
    if (timestamp.counter || !timestamp.timestamp)
        throw std::runtime_error("D3D12 timestamp did not reach the NVN counter report");
    const auto first_timestamp = timestamp.timestamp;
    timestamp = {UINT64_MAX, 0};
    replay.submit(std::as_bytes(std::span(&marker, 1)));
    if (timestamp.counter || !timestamp.timestamp || timestamp.timestamp == first_timestamp)
        throw std::runtime_error("Reused timestamp page returned stale data");
    std::puts("NVN timestamp query and D3D12 readback passed");

    uint32_t event_word = 99;
    const struct {
        op_hdr write;
        p_wait_event set;
        op_hdr add;
        p_wait_event increment;
        op_hdr end;
    } signals{{OP_SIGNAL_EVENT, 24}, {&event_word, NVN_EVENT_SIGNAL_MODE_WRITE, UINT32_MAX},
              {OP_SIGNAL_EVENT, 24}, {&event_word, NVN_EVENT_SIGNAL_MODE_ADD, 3}, {OP_END, 8}};
    replay.submit(std::as_bytes(std::span(&signals, 1)));
    if (event_word != 2) throw std::runtime_error("NVN event write and wrapping add lost command order");
    std::puts("NVN event write and wrapping add passed");

    // Combined programs exercise the same pipeline key on a new NVN object.
    for (uint64_t serial : {101u, 102u}) {
        prog_t combined{};
        combined.serial = serial;
        replay.add_guest_graphics(serial,
            {std::as_bytes(std::span(selftest_vertex_dxil)), {}, {}, 0, {}, "0123456789abcdef"},
            {std::as_bytes(std::span(selftest_fragment_dxil)), {}, {}, 0, {}, "fedcba9876543210"});
        frame.program_payload.prog = &combined;
        const auto bytes = std::as_bytes(std::span(&frame, 1));
        if (serial == 101 && std::getenv("DM_D3D12_TEST_SCAN")) {
            // Follow inherited state, a duplicate draw and a pass whose
            // color and depth attachments have never had GPU storage.
            const struct {
                op_hdr clamp;
                p_depth_clamp value;
                uint32_t padding;
                op_hdr end;
            } clamp{{OP_DEPTH_CLAMP, 16}, {1}, 0, {OP_END, 8}};
            const struct {
                op_hdr mask;
                int32_t kind;
                chmask_st value;
                op_hdr end;
            } mask{{OP_BIND_STATE, 16}, 2, {7}, {OP_END, 8}};
            const auto draw = bytes.subspan(offsetof(decltype(frame), draw));
            auto next = frame;
            next.attachments.color[0] = &next.snapshots[0];
            next.snapshots[0].d.target = NVN_TEXTURE_TARGET_2D;
            next.snapshots[0].serial = 0x410;
            next.attachments.depth = &next.snapshots[1];
            next.snapshots[1] = next.snapshots[0];
            next.snapshots[1].serial = 0x411;
            next.snapshots[1].d.format = NVN_FORMAT_DEPTH24_STENCIL8;
            const std::array batch{bytes, std::as_bytes(std::span(&clamp, 1)), draw,
                                   std::as_bytes(std::span(&mask, 1)), draw, draw,
                                   std::as_bytes(std::span(&next, 1))};
            size_t index = 0;
            replay.submit_batch(batch, false, 0, index);
            replay.remove_color_target(next.snapshots[0].serial);
            replay.remove_color_target(next.snapshots[1].serial);
        } else {
            replay.submit(bytes);
        }
        if (pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255} ||
            pixel(0, 0) != std::array<uint8_t, 4>{0, 0, 255, 255})
            throw std::runtime_error("Combined NVN shader stages produced incorrect pixels");
        if (serial == 102) {
            const struct {
                op_hdr reset;
                uint64_t type;
                op_hdr end;
            } reset{{OP_RESET_COUNTER, 16}, NVN_COUNTER_TYPE_SAMPLES_PASSED, {OP_END, 8}};
            auto report = marker;
            report.payload[0] = NVN_COUNTER_TYPE_SAMPLES_PASSED;
            const auto read = std::as_bytes(std::span(&report, 1)).subspan(0);
            const auto clear = std::as_bytes(std::span(&reset, 1)).subspan(0);
            const std::array batch{clear, bytes.subspan(0), read};
            size_t index = 0;
            replay.submit_batch(batch, false, 0, index);
            if (!timestamp.counter) throw std::runtime_error("NVN samples-passed report missed a visible draw");
            if (std::getenv("DM_D3D12_TEST_DISPATCH_RUN")) {
                constexpr uintptr_t queue = 0x407;
                const auto samples = timestamp.counter;
                std::array<std::span<const std::byte>, 605> warm;
                warm.fill(bytes);
                replay.submit_batch(warm, false, queue, index);
                std::array<uint32_t, 4> values{};
                auto dispatch = guest_dispatch;
                dispatch.storage_payload.addr = reinterpret_cast<uint64_t>(values.data());
                std::vector<std::span<const std::byte>> work{clear};
                work.insert(work.end(), 56, bytes);
                work.insert(work.end(), 7, std::as_bytes(std::span(&dispatch, 1)));
                work.push_back(bytes);
                work.push_back(read);
                replay.submit_batch(work, false, queue, index);
                replay.forget_queue(queue);
                if (timestamp.counter != 57 * samples || values != std::array<uint32_t, 4>{42, 42, 42, 42})
                    throw std::runtime_error("NVN dispatch split lost samples or storage writes");

                // Start fresh so the first long segment supplies the full draw estimate.
                work.assign(3000, bytes);
                replay.submit_batch(work, false, queue, index);
                values.fill(0);
                work.insert(work.begin(), clear);
                work.insert(work.begin() + 1751, 7, std::as_bytes(std::span(&dispatch, 1)));
                work.push_back(read);
                replay.submit_batch(work, false, queue, index);
                replay.forget_queue(queue);
                if (timestamp.counter != 3000 * samples || values != std::array<uint32_t, 4>{42, 42, 42, 42})
                    throw std::runtime_error("NVN long segment lost samples or storage writes");
                if (pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255} ||
                    pixel(0, 0) != std::array<uint8_t, 4>{0, 0, 255, 255})
                    throw std::runtime_error("NVN long segment produced incorrect pixels");
            }
            const std::array empty{clear, read};
            replay.submit_batch(empty, false, 0, index);
            if (timestamp.counter) throw std::runtime_error("NVN counter reset retained an earlier draw");
            std::puts("NVN samples-passed query and reset passed");
            std::array<NVNcounterData, 2> counters{};
            auto visible = report;
            visible.payload[1] = reinterpret_cast<uint64_t>(counters.data());
            struct {
                op_hdr condition;
                p_render_cond compare;
                op_hdr draw;
                decltype(frame.draw_payload) arguments;
                op_hdr enable;
                p_render_cond always;
                op_hdr end;
            } conditional{{OP_RENDER_COND, 24}, {0, 0, visible.payload[1]}, frame.draw, frame.draw_payload,
                          {OP_RENDER_COND, 24}, {2, 0, 0}, {OP_END, 8}};
            const std::array test{clear, bytes.subspan(0), std::as_bytes(std::span(&visible, 1)).subspan(0),
                                  clear, std::as_bytes(std::span(&conditional, 1)).subspan(0), read};
            for (int mode : {0, 1}) {
                conditional.compare.mode = mode;
                replay.submit_batch(test, false, 0, index);
                if (!counters[0].counter || (timestamp.counter != 0) != (mode == 1))
                    throw std::runtime_error("NVN conditional draw used the wrong visibility result");
            }
            std::puts("NVN equal and unequal visibility predicates passed");
            if (std::getenv("DM_D3D12_TEST_FEEDBACK_PREDICATE")) {
                auto probe = frame;
                probe.attachments.color[0] = &probe.snapshots[0];
                auto &z = probe.snapshots[1];
                probe.attachments.depth = &z;
                z = probe.snapshots[0];
                z.d.target = NVN_TEXTURE_TARGET_2D;
                z.d.depth = z.d.levels = 1;
                z.d.format = NVN_FORMAT_DEPTH24_STENCIL8;
                z.serial = 0xf204;
                nvn_tex_layout(&z.d, &z.L);
                const struct {
                    op_hdr mask;
                    int32_t kind;
                    chmask_st value;
                    op_hdr end;
                } masked{{OP_BIND_STATE, 16}, 2, {0}, {OP_END, 8}};
                struct {
                    op_hdr state;
                    int32_t kind;
                    std::array<uint32_t, 2> data;
                    uint32_t padding;
                    op_hdr end;
                } test_depth{{OP_BIND_STATE, 24}, 5, {}, 0, {OP_END, 8}};
                ds_st depth_state{};
                depth_state.dt = 1;
                const std::array visibility{clear, std::as_bytes(std::span(&masked, 1)).subspan(0),
                    std::as_bytes(std::span(&test_depth, 1)).subspan(0),
                    std::as_bytes(std::span(&probe, 1)).subspan(0), read};
                // The first two tests can share geometry across counter
                // boundaries. The scissor must end reuse before the third.
                const uint16_t indices[]{0, 1, 2};
                const p_draw_idx triangle{NVN_DRAW_PRIMITIVE_TRIANGLES, NVN_INDEX_TYPE_UNSIGNED_SHORT, 3,
                    0, 0, 1, reinterpret_cast<uint64_t>(indices), 0, 0, 0, 0, 0};
                std::array<NVNcounterData, 3> results{};
                std::vector<std::byte> sequence;
                const auto append = [&](const auto &record, size_t size) {
                    const auto data = std::as_bytes(std::span(&record, 1)).first(size);
                    sequence.insert(sequence.end(), data.begin(), data.end());
                };
                for (unsigned i = 0; i < results.size(); ++i) {
                    append(reset, reset.reset.size);
                    if (i == 2) {
                        append(op_hdr{OP_SCISSOR, 8 + sizeof(p_scissor)}, sizeof(op_hdr));
                        append(p_scissor{0, 0, 1, 1}, sizeof(p_scissor));
                    }
                    constexpr auto size = offsetof(p_draw_idx, ind);
                    append(op_hdr{OP_DRAW_IDX, sizeof(op_hdr) + size}, sizeof(op_hdr));
                    append(triangle, size);
                    auto sample = report;
                    sample.payload[1] = reinterpret_cast<uint64_t>(&results[i]);
                    append(sample, sizeof(sample) - sizeof(op_hdr));
                }
                append(op_hdr{OP_END, 8}, sizeof(op_hdr));
                const std::array repeated{visibility[1], visibility[2], visibility[3],
                                          std::span<const std::byte>(sequence)};
                for (const auto func : {NVN_DEPTH_FUNC_ALWAYS, NVN_DEPTH_FUNC_NEVER}) {
                    depth_state.df = func;
                    test_depth.data = std::bit_cast<std::array<uint32_t, 2>>(depth_state);
                    replay.submit_batch(visibility, false, 0, index);
                    if (timestamp.counter != (func == NVN_DEPTH_FUNC_ALWAYS ? counters[0].counter : 0) ||
                        pixel(8, 8) != std::array<uint8_t, 4>{0, 0, 255, 255})
                        throw std::runtime_error("Masked depth test changed color or sample count");
                    for (auto &result : results) result.counter = UINT64_MAX;
                    replay.submit_batch(repeated, false, 0, index);
                    if (results[0].counter != timestamp.counter || results[1].counter != timestamp.counter ||
                        results[2].counter != 0)
                        throw std::runtime_error("Repeated depth queries lost a counter or scissor boundary");
                }
                replay.remove_color_target(z.serial);
                std::puts("NVN masked depth visibility and color preservation passed");
            }
        }
        replay.remove_guest_graphics(serial);
    }
    frame.program_payload.prog = &program;
    std::puts("NVN combined graphics pipeline and program replacement passed");
    {
        prog_t color{};
        color.serial = 103;
        replay.add_guest_graphics(color.serial,
            {std::as_bytes(std::span(selftest_color_dxil)), {}, {}, 1},
            {std::as_bytes(std::span(selftest_fragment_dxil)), {}, {}, 0});
        frame.program_payload.prog = &color;
        for (unsigned offset : {16u, 14u}) {
            std::array<uint8_t, 60> data{};
            for (unsigned i = 0; i < 3; ++i) {
                const uint8_t rgba[]{uint8_t(50 + i), 80, 123, 255};
                std::memcpy(data.data() + 20 * i + offset, rgba, sizeof(rgba));
            }
            struct {
                op_hdr attribute;
                p_bind_vattr attributes;
                op_hdr stream;
                p_bind_vstream streams;
                op_hdr buffer;
                p_bind_vbuf1 binding;
                op_hdr end;
            } inputs{};
            inputs.attribute = {OP_BIND_VATTR, sizeof(op_hdr) + sizeof(p_bind_vattr)};
            inputs.attributes.n = 1;
            const va_st format{NVN_FORMAT_RGBA8, offset, 0};
            std::memcpy(&inputs.attributes.st[0], &format, sizeof(format));
            inputs.stream = {OP_BIND_VSTREAM, sizeof(op_hdr) + sizeof(p_bind_vstream)};
            inputs.streams.n = 1;
            inputs.streams.st[0] = {20, 0};
            inputs.buffer = {OP_BIND_VBUF1, sizeof(op_hdr) + sizeof(p_bind_vbuf1)};
            inputs.binding = {0, 40 + offset + 4, reinterpret_cast<uint64_t>(data.data())};
            inputs.end = {OP_END, sizeof(op_hdr)};
            const std::array batch{std::as_bytes(std::span(&inputs, 1)), std::as_bytes(std::span(&frame, 1))};
            size_t index = 0;
            replay.submit_batch(batch, false, 0, index);
            if (pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255})
                throw std::runtime_error("Incorrect RGBA8 vertex attribute");
            std::printf("NVN RGBA8 vertex offset %u passed\n", offset);

            if (offset != 14) continue;
            // Exactly 256 decoded float4 values reach the retention threshold.
            std::array<uint32_t, 256> words{};
            const va_st packed{NVN_FORMAT_RGB10A2SN, 0, 0};
            std::memcpy(&inputs.attributes.st[0], &packed, sizeof(packed));
            inputs.streams.st[0] = {4, 0};
            inputs.binding = {0, sizeof(words), reinterpret_cast<uint64_t>(words.data())};
            const auto saved_clear = frame.clear_payload;
            frame.clear_payload = {0, 15, {0, 0, 1, 1}};
            for (bool match : {true, true, false, true}) {
                for (unsigned i = 0; i < 3; ++i)
                    words[i] = match ? (100u + 2 * i) | (160u << 10) | (246u << 20) | (1u << 30) : 0;
                index = 0;
                replay.submit_batch(batch, false, 0, index);
                const std::array<uint8_t, 4> expected{uint8_t(match ? 255 : 0), 0, uint8_t(match ? 0 : 255), 255};
                if (pixel(8, 8) != expected)
                    throw std::runtime_error("Incorrect signed packed vertex after guest update");
            }
            // Same binding and bytes, different interpretation. A retained
            // signed decode must not be used for an unsigned attribute.
            std::array<uint32_t, 256> scaled{};
            inputs.binding = {0, sizeof(scaled), reinterpret_cast<uint64_t>(scaled.data())};
            for (unsigned alpha : {255u, 254u, 255u}) {
                for (unsigned i = 0; i < 3; ++i)
                    scaled[i] = (alpha << 24) | 0x007f8000u | (50 + i);
                for (auto type : {NVN_FORMAT_RGBA8_I2F, NVN_FORMAT_RGBA8_UI2F}) {
                    const va_st attr{static_cast<unsigned>(type), 0, 0};
                    std::memcpy(&inputs.attributes.st[0], &attr, sizeof(attr));
                    index = 0;
                    replay.submit_batch(batch, false, 0, index);
                    const bool match = (type == NVN_FORMAT_RGBA8_I2F) == (alpha == 255);
                    const std::array<uint8_t, 4> expected{uint8_t(match ? 255 : 0), 0, uint8_t(match ? 0 : 255), 255};
                    if (pixel(8, 8) != expected)
                        throw std::runtime_error("Incorrect RGBA8 integer-to-float vertex");
                }
            }
            std::puts("NVN RGBA8 I2F and UI2F vertex conversion passed");
            frame.clear_payload = saved_clear;
            std::puts("NVN signed packed vertex mutation and restoration passed");
            constexpr unsigned input_size = 65536;
            const auto release = [](uint32_t *p) { VirtualFree(p, 0, MEM_RELEASE); };
            std::unique_ptr<uint32_t, decltype(release)> geometry(static_cast<uint32_t *>(VirtualAlloc(
                nullptr, input_size, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE)), release);
            if (!geometry) throw std::runtime_error("Cannot allocate watched geometry");
            nvn_d3d12::GuestAccess access{mapped, nullptr, nullptr, mapped};
            static unsigned clean_inputs;
            clean_inputs = 0;
            access.linear_unchanged = [](uint64_t address, uint64_t size, uint64_t &ticket) {
                static LinearWriteWatch watch;
                const bool clean = watch.unchanged(address, size, ticket);
                if (clean) ++clean_inputs;
                return clean;
            };
            replay.set_guest_access(access);
            inputs.binding = {0, input_size, reinterpret_cast<uint64_t>(geometry.get())};
            frame.clear_payload = {0, 15, {0, 0, 1, 1}};
            for (bool compressed : {false, true}) {
                const va_st attr{compressed ? NVN_FORMAT_RGB10A2SN : NVN_FORMAT_RGBA8, 0, 0};
                std::memcpy(&inputs.attributes.st[0], &attr, sizeof(attr));
                bool initialized = false, previous = false;
                for (bool match : {true, true, true, false, false, true}) {
                    if (!initialized || match != previous) {
                        for (unsigned i = 0; i < 3; ++i)
                            geometry.get()[i] = !match ? 0 : compressed ? words[i] : (0xff7b5032u + i);
                    }
                    initialized = true;
                    previous = match;
                    index = 0;
                    replay.submit_batch(batch, false, 0, index);
                    const std::array<uint8_t, 4> expected{uint8_t(match ? 255 : 0), 0, uint8_t(match ? 0 : 255), 255};
                    if (pixel(8, 8) != expected) throw std::runtime_error("Stale watched vertex data");
                }
            }
            frame.clear_payload = saved_clear;
            const auto *watch = std::getenv("DM_D3D12_WATCH_INPUTS");
            if (watch && std::string_view(watch) == "1" && !clean_inputs)
                throw std::runtime_error("No watched vertex data reused");
            std::printf("NVN geometry updates and restoration passed (%u clean observations)\n", clean_inputs);
        }
        frame.program_payload.prog = &program;
        replay.remove_guest_graphics(color.serial);
    }

    prog_t fragment_program{};
    fragment_program.serial = 8;
    replay.add_guest_graphics(guest_program.serial, {std::as_bytes(std::span(selftest_vertex_dxil)), {}, {}, 0}, {});
    replay.add_guest_graphics(fragment_program.serial, {}, {std::as_bytes(std::span(selftest_fragment_dxil)), {}, {}, 0});
    constexpr uint64_t second_color_serial = 3;
    std::array<uint8_t, width * height * 4> second_color{};
    replay.add_color_target(second_color_serial, width, height, std::as_writable_bytes(std::span(second_color)));
    frame.snapshots[1] = frame.snapshots[0];
    frame.snapshots[1].serial = second_color_serial;
    frame.program_payload.prog = &guest_program;
    frame.clear_payload.rgba[2] = 0.25f;
    constexpr uintptr_t guest_queue = 1;
    const auto state_bytes = std::as_bytes(std::span(&frame, 1)).first(offsetof(decltype(frame), draw));
    const auto end_bytes = std::as_bytes(std::span(&frame.end, 1));
    std::vector<std::byte> setup(state_bytes.begin(), state_bytes.end());
    const struct {
        op_hdr header;
        p_bind_program value;
    } bind_pixel{{OP_BIND_PROGRAM, sizeof(op_hdr) + sizeof(p_bind_program)},
                 {&fragment_program, NVN_SHADER_STAGE_ALL_GRAPHICS_BITS}};
    const auto pixel_binding = std::as_bytes(std::span(&bind_pixel, 1));
    setup.insert(setup.end(), pixel_binding.begin(), pixel_binding.end());
    struct {
        op_hdr header;
        int32_t kind;
        std::array<std::byte, 12> payload;
    } blend_other{{OP_BIND_STATE, 24}, 0, {}};
    blend_st other_blend{};
    other_blend.target = 7;
    std::memcpy(blend_other.payload.data(), &other_blend, sizeof(other_blend));
    const auto blend_binding = std::as_bytes(std::span(&blend_other, 1));
    setup.insert(setup.end(), blend_binding.begin(), blend_binding.end());
    const struct {
        op_hdr header;
        p_clear_color value;
    } clear_second{{OP_CLEAR_COLOR, sizeof(op_hdr) + sizeof(p_clear_color)}, {1, 15, {0, 1, 0, 1}}};
    const auto clear_binding = std::as_bytes(std::span(&clear_second, 1));
    std::vector<std::byte> continuation(clear_binding.begin(), clear_binding.end());
    continuation.insert(continuation.end(), end_bytes.begin(), end_bytes.end());
    const struct {
        op_hdr header;
        uint64_t next;
    } jump{{OP_JUMP, sizeof(op_hdr) + sizeof(uint64_t)}, reinterpret_cast<uint64_t>(&continuation)};
    const auto jump_bytes = std::as_bytes(std::span(&jump, 1));
    setup.insert(setup.end(), jump_bytes.begin(), jump_bytes.end());
    // Keep the recorded texture snapshot internal to the copied command list.
    const auto *snapshot = reinterpret_cast<const tex_t *>(setup.data() + offsetof(decltype(frame), snapshots));
    auto attachments = frame.attachments;
    attachments.n = 2;
    attachments.color[0] = snapshot;
    attachments.color[1] = snapshot + 1;
    attachments.has_cview[0] = 1;
    attachments.cview[0].set_format = true;
    attachments.cview[0].format = NVN_FORMAT_RGBA8_SRGB;
    std::memcpy(setup.data() + offsetof(decltype(frame), attachments), &attachments, sizeof(attachments));
    replay.set_guest_access({mapped, nullptr, nullptr, mapped, [](uint64_t handle) -> std::span<const std::byte> {
        return *reinterpret_cast<const std::vector<std::byte> *>(handle);
    }, nullptr, [](uint64_t, uint64_t next) -> std::span<const std::byte> {
        return *reinterpret_cast<const std::vector<std::byte> *>(next);
    }});
    const struct {
        op_hdr call;
        uint64_t handle;
        op_hdr end;
    } nested{{OP_CALL, 16}, reinterpret_cast<uint64_t>(&setup), {OP_END, 8}};
    replay.submit(std::as_bytes(std::span(&nested, 1)), false, guest_queue);
    const uint8_t narrow_indices[]{0, 1, 2};
    const struct {
        op_hdr draw;
        p_draw_idx indexed;
        op_hdr end;
    } indexed{{OP_DRAW_IDX, sizeof(op_hdr) + sizeof(p_draw_idx)},
              {NVN_DRAW_PRIMITIVE_TRIANGLES, NVN_INDEX_TYPE_UNSIGNED_BYTE, 3, 0, 0, 1,
               reinterpret_cast<uint64_t>(narrow_indices), 0, 0, 0, 0, 0}, {OP_END, 8}};
    {
        struct {
            op_hdr header;
            int32_t kind;
            poly_st polygon;
            op_hdr end;
        } polygon{{OP_BIND_STATE, 16}, 4, {NVN_FACE_FRONT_AND_BACK, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0},
                  {OP_END, 8}};
        const auto before = pixel(8, 8);
        replay.submit(std::as_bytes(std::span(&polygon, 1)), false, guest_queue);
        replay.submit(std::as_bytes(std::span(&indexed, 1)), false, guest_queue);
        if (pixel(8, 8) != before || before[0] != 0)
            throw std::runtime_error("NVN front-and-back culling changed the cleared target");
        polygon.polygon.cull = NVN_FACE_NONE;
        replay.submit(std::as_bytes(std::span(&polygon, 1)), false, guest_queue);
        std::puts("NVN front-and-back triangle culling preserved the clear");
    }
    replay.submit(std::as_bytes(std::span(&indexed, 1)), false, guest_queue);
    if (pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255})
        throw std::runtime_error("D3D12 guest draw did not retain the previous list's NVN state");
    const auto corner = pixel(0, 0);
    if (corner[0] || corner[1] || corner[2] < 136 || corner[2] > 138 || corner[3] != 255)
        throw std::runtime_error("D3D12 nested sRGB clear did not produce the expected encoded color");
    if (second_color[0] || second_color[1] != 255 || second_color[2] || second_color[3] != 255)
        throw std::runtime_error("D3D12 clear did not reach the second color attachment");
    {
        const uint16_t indices[]{1, 1, 1, 2, 3};
        std::array<uint32_t, 5> args{3, 0, 2, UINT32_MAX, 0};
        auto indirect = indexed;
        indirect.indexed = {NVN_DRAW_PRIMITIVE_TRIANGLES, NVN_INDEX_TYPE_UNSIGNED_SHORT, 0, 0, 0, 1,
                            reinterpret_cast<uint64_t>(indices), reinterpret_cast<uint64_t>(args.data()), 0, 0, 0, 0};
        const auto draw = std::as_bytes(std::span(&indirect, 1));
        const auto reset = std::as_bytes(std::span(&nested, 1));
        replay.submit(reset, false, guest_queue);
        replay.submit(draw, false, guest_queue);
        if (pixel(8, 8) != corner) throw std::runtime_error("Zero-instance indirect draw was not culled");
        args[1] = 1;
        replay.submit(draw, false, guest_queue);
        if (pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255})
            throw std::runtime_error("Indirect first index or signed base vertex was lost");

        // Two dispatches add six to each of the first four words. The
        // fifth word stays in guest memory outside the writable binding.
        for (unsigned i = 0; i < 4; ++i) args[i] -= 6;
        auto writer = guest_dispatch;
        writer.storage_payload.addr = indirect.indexed.ind;
        const std::span<const std::byte> write = std::as_bytes(std::span(&writer, 1));
        const std::array batch{write, reset, draw};
        size_t index = 0;
        replay.submit_batch(batch, false, guest_queue, index);
        if (args[0] != 3 || pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255})
            throw std::runtime_error("Indirect draw missed compute-generated arguments");
        std::puts("NVN indexed indirect draw, culling and GPU argument updates passed");
    }
    {
        blend_st blend{};
        blend.src_rgb = NVN_BLEND_FUNC_CONSTANT_ALPHA;
        blend.dst_rgb = NVN_BLEND_FUNC_ZERO;
        blend.src_a = NVN_BLEND_FUNC_ONE;
        blend.dst_a = NVN_BLEND_FUNC_ZERO;
        blend.eq_rgb = blend.eq_a = NVN_BLEND_EQUATION_ADD;
        auto binding = blend_other;
        std::memcpy(binding.payload.data(), &blend, sizeof(blend));
        const struct {
            decltype(binding) factors;
            op_hdr bind;
            int32_t kind;
            color_st color;
            op_hdr constant;
            p_blend_color value;
            decltype(indexed) commands;
        } draw{binding, {OP_BIND_STATE, 16}, 1, {1, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS},
               {OP_BLEND_COLOR, 24}, {{0, 0, 0, 0.25f}}, indexed};
        replay.submit(std::as_bytes(std::span(&draw, 1)), false, guest_queue);
        const auto result = pixel(8, 8);
        if (result[0] < 136 || result[0] > 138 || result[1] || result[2] || result[3] != 255)
            throw std::runtime_error("D3D12 constant alpha did not modulate RGB");
        std::puts("NVN constant alpha RGB blending passed");
    }
    replay.forget_queue(guest_queue);

    // Give the replacement the same shape but a new texture lifetime.
    constexpr uint64_t retired_serial = 101, replacement_serial = 102;
    auto &transient = frame.snapshots[0];
    transient.d.target = NVN_TEXTURE_TARGET_2D;
    transient.d.levels = transient.d.depth = 1;
    transient.serial = retired_serial;
    frame.program_payload.prog = &program;
    const auto full_frame = std::as_bytes(std::span(&frame, 1));

    auto boundary = frame;
    boundary.snapshots[0].serial = replacement_serial + 1;
    boundary.attachments.color[0] = &boundary.snapshots[0];
    boundary.clear = boundary.end;
    transfer.snapshots[0] = transient;
    transfer.snapshots[1] = boundary.snapshots[0];
    transfer.copy.sr = transfer.copy.dr = {0, 0, 0, width, height, 1};
    constexpr size_t draws_per_pass = 256;
    std::array<std::span<const std::byte>, 2 * draws_per_pass + 4> passes;
    passes.fill(full_frame.subspan(offsetof(decltype(frame), draw)));
    timestamp = {UINT64_MAX, 0};
    passes.front() = std::as_bytes(std::span(&marker, 1));
    passes[1] = full_frame;
    const auto target_binding = std::as_bytes(std::span(&boundary, 1)).first(offsetof(decltype(frame), clear_payload));
    passes[draws_per_pass + 1] = target_binding;
    passes[passes.size() - 2] = target_binding;
    passes.back() = std::as_bytes(std::span(&transfer, 1));
    size_t pass_index = 0;
    replay.submit_batch(passes, false, guest_queue, pass_index);
    const auto copied = replay.read_color_target(boundary.snapshots[0].serial);
    if (copied[2] != std::byte{64} || copied[(8 * width + 8) * 4] != std::byte{255} ||
        timestamp.counter || !timestamp.timestamp)
        throw std::runtime_error("D3D12 submission lost its earlier render target or timestamp");
    replay.forget_queue(guest_queue);
    std::puts("NVN multi-pass attachment copy and timestamp passed");

    replay.remove_color_target(retired_serial);
    transient.serial = replacement_serial;
    frame.clear = frame.end;
    replay.submit(std::as_bytes(std::span(&frame, 1)).first(offsetof(decltype(frame), clear_payload)));
    region.snapshot = transient;
    replay.submit(std::as_bytes(std::span(&region, 1)));
    const auto replacement = replay.read_color_target(replacement_serial);
    if (!std::all_of(replacement.begin(), replacement.begin() + 4, [](std::byte b) { return b == std::byte{}; }) ||
        replacement[(8 * width + 8) * 4 + 1] != std::byte{255})
        throw std::runtime_error("D3D12 color target replacement kept retired pixels or lost the region clear");
    std::puts("NVN color target replacement and partial clear passed");

    // The Windows bridge also registers compressible RGBA8 targets outside
    // replay. A discarded command list must not consume their initial clear.
    replay.remove_color_target(replacement_serial);
    constexpr uint64_t registered = replacement_serial + 2;
    replay.add_color_target(registered, width, height);
    region.snapshot.serial = registered;
    const auto partial = std::as_bytes(std::span(&region, 1));
    bool incomplete_clear = false;
    try {
        replay.submit(partial.first(partial.size() - sizeof(op_hdr)));
    } catch (const std::runtime_error &error) {
        incomplete_clear = std::string_view(error.what()) == "Missing NVN END record";
    }
    if (!incomplete_clear || !replay.has_color_target(registered))
        throw std::runtime_error("Aborted replay lost a registered target");
    region.clear.r = {0, 0, 0, 2, 2, 1};
    replay.submit(partial);
    const auto fresh = replay.read_color_target(registered);
    if (fresh[(8 * width + 8) * 4 + 1] != std::byte{} || fresh[1] != std::byte{255})
        throw std::runtime_error("Registered target lost the partial clear");
    std::puts("NVN registered color target survived aborted replay");

    // A dynamic-resolution pass may return to this extent after several
    // unrelated submissions. All retention policies must start clean.
    replay.remove_color_target(registered);
    const auto *retention = std::getenv("DM_D3D12_RETAIN_TARGETS");
    const unsigned gap = retention && std::string_view(retention) == "2" ? 601 : 3;
    for (unsigned i = 0; i < gap; ++i)
        replay.submit(std::as_bytes(std::span(&region.end, 1)));
    const auto revisited = registered + 1;
    replay.add_color_target(revisited, width, height);
    region.snapshot.serial = revisited;
    region.clear.r = {7, 7, 0, 2, 2, 1};
    replay.submit(partial);
    const auto after_gap = replay.read_color_target(revisited);
    if (after_gap[1] != std::byte{} || after_gap[(8 * width + 8) * 4 + 1] != std::byte{255})
        throw std::runtime_error("Revisited color target exposed retired pixels");
    std::puts("NVN color target reset after skipped submissions passed");

    // A recycled color attachment may be read by a raw image copy before
    // it is bound or explicitly cleared. The copy must see zeroes.
    replay.remove_color_target(revisited);
    const auto copy_first = revisited + 1;
    replay.add_color_target(copy_first, width, height);
    transfer.snapshots[0].serial = copy_first;
    replay.submit(std::as_bytes(std::span(&transfer, 1)));
    const auto initial_copy = replay.read_color_target(boundary.snapshots[0].serial);
    if (initial_copy.size() != width * height * 4 ||
        !std::all_of(initial_copy.begin(), initial_copy.end(), [](std::byte b) { return b == std::byte{}; }))
        throw std::runtime_error("First image copy exposed retired color data");
    replay.remove_color_target(copy_first);
    std::puts("NVN first copy from recycled color target passed");

    // Retire a new external registration before it ever has a command
    // list. Its successor must still initialize the range after an abort.
    constexpr unsigned new_width = width + 3, new_height = height + 5;
    replay.add_color_target(0xdec0, new_width, new_height);
    replay.remove_color_target(0xdec0);
    replay.add_color_target(0xdec1, new_width, new_height);
    region.snapshot.serial = 0xdec1;
    region.snapshot.d.width = new_width;
    region.snapshot.d.height = new_height;
    bool aborted = false;
    try {
        replay.submit(partial.first(partial.size() - sizeof(op_hdr)));
    } catch (const std::runtime_error &error) {
        aborted = std::string_view(error.what()) == "Missing NVN END record";
    }
    if (!aborted || !replay.has_color_target(0xdec1))
        throw std::runtime_error("Lost an unused registration on abort");
    region.clear.r = {0, 0, 0, 2, 2, 1};
    replay.submit(partial);
    const auto activated = replay.read_color_target(0xdec1);
    if (activated[1] != std::byte{255} || activated[(8 * new_width + 8) * 4 + 1] != std::byte{})
        throw std::runtime_error("Reassigned registration missed its first clear");
    replay.remove_color_target(0xdec1);
    std::puts("NVN unused registration survives reassignment and abort");

    replay.remove_guest_graphics(guest_program.serial);
    replay.remove_guest_graphics(fragment_program.serial);
    std::puts("NVN nested and segmented lists, separate shader stages, 8-bit indices and multiple targets passed");
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    try {
        const std::wstring_view mode = argc > 1 ? argv[1] : L"";
        if (argc == 1 || (argc == 2 && mode == L"--preview")) {
            run_sprite_preview(PreviewMode::interactive);
        } else if (argc == 2 && mode == L"--self-test") {
            test_linear_watch();
            test_windows_alias_access();
            test_guest_code();
            test_hid_ring();
            test_service_ipc(false, false);
            test_service_ipc(true, false);
            test_service_ipc(true, true);
            test_windows_amiibo();
            if (std::getenv("DM_WINDOWS_TEST_AUDIO")) test_windows_audio_out();
            test_windows_graphics_locks();
            test_guest_to_d3d12();
            test_nvn_replay();
            run_sprite_preview(PreviewMode::offscreen);
        } else if (argc == 2 && mode == L"--test-present") {
            run_sprite_preview(PreviewMode::test_present);
        } else if (argc == 2 && mode == L"--fsr3-capability") {
            nvn_d3d12::Replay replay;
            const auto *missing = replay.fsr3_unavailable();
            std::puts(missing ? missing : "FSR 3.1 supported");
            if (!missing) {
                std::puts("FSR 3.1 scene camera supported");
                std::puts("SGSR 2 scene camera supported");
            }
            return missing ? 1 : 0;
        } else if (argc == 2 && mode == L"--test-fsr3") {
            test_windows_fsr3();
        } else if (argc == 3 && mode == L"--launcher-input") {
            return windows_launcher_input(std::stoul(argv[2]));
        } else if (argc == 4 && mode == L"--test-dxil") {
            test_sprite_dxil(argv[2], argv[3]);
        } else if (argc >= 5 && (mode == L"--run-module" || mode == L"--run-game")) {
            const auto number = [](const wchar_t *s) {
                size_t end;
                auto value = std::stoull(s, &end, 0);
                if (!s[0] || s[0] == L'-' || s[end]) throw std::invalid_argument("Invalid Horizon numeric argument");
                return value;
            };
            std::vector<std::filesystem::path> modules{argv[2]};
            for (int i = 5; i < argc; ++i) modules.emplace_back(argv[i]);
            const auto heap = number(argv[3]), ticks = number(argv[4]);
            if (mode == L"--run-game") boot_nso_game(modules, heap, ticks);
            else {
                const auto result = run_nso(modules, heap, ticks);
                std::printf("Windows NSO returned %llu\n", static_cast<unsigned long long>(result));
            }
        } else {
            throw std::invalid_argument("Use --preview, --self-test, --test-present, --fsr3-capability, --test-dxil <vertex> <fragment>, or --run-game/--run-module <prefix> <heap-bytes> <tick-hz> [dependency-prefix ...]");
        }
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "[RED] %s\n", e.what());
        return 1;
    }
}
