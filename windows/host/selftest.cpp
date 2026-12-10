#include "guest_code.h"
#include "hid_input.h"
#include "horizon.h"
#include "nvn_d3d12.h"
#include "nvn_obj.h"
#include "sprite_preview.h"
#include "selftest_compute_dxil.h"
#include "selftest_fragment_dxil.h"
#include "selftest_vertex_dxil.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

extern "C" {
extern const unsigned char nx_guest_fixture_begin[];
extern const unsigned char nx_guest_fixture_end[];
}

int windows_launcher_input(DWORD launcher_pid);

namespace {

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
    input.vibrate(3, 0, {1, 160, 0.5f, 320});
    if (controller_motors[0] != 0x7fffffff || controller_motors[2])
        throw std::runtime_error("Vibration went to the wrong controller");
    ResetEvent(player_four_event);
    connected_controllers = 1u << 2;
    input.activate(true);
    if (buttons(3, 0x28) || controller_motors[0] || input.has_vibration(3) ||
        WaitForSingleObject(player_four_event, 0) != WAIT_OBJECT_0)
        throw std::runtime_error("Disconnected Npad retained input or vibration");
    input.set_ids(std::span(&id, 1));
    input.set_styles(2);
    if (buttons(8, 0x378) != pad_two_buttons || !input.has_vibration(id))
        throw std::runtime_error("Controller input did not move to the handheld slot");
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

void test_nvn_replay()
{
    nvn_d3d12::Replay replay;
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

    prog_t guest_program{};
    guest_program.serial = 7;
    replay.set_guest_access({[](uint64_t address, uint64_t bytes) { return address != 0 && bytes != 0; }});
    replay.add_guest_graphics(guest_program.serial, {std::as_bytes(std::span(selftest_vertex_dxil)), {}, {}, 0},
                              {std::as_bytes(std::span(selftest_fragment_dxil)), {}, {}, 0});
    frame.program_payload.prog = &guest_program;
    constexpr uintptr_t guest_queue = 1;
    const auto state_bytes = std::as_bytes(std::span(&frame, 1)).first(offsetof(decltype(frame), draw));
    const auto end_bytes = std::as_bytes(std::span(&frame.end, 1));
    std::vector<std::byte> setup(state_bytes.begin(), state_bytes.end());
    setup.insert(setup.end(), end_bytes.begin(), end_bytes.end());
    // Keep the recorded texture snapshot internal to the copied command list.
    const auto *snapshot = reinterpret_cast<const tex_t *>(setup.data() + offsetof(decltype(frame), snapshots));
    auto attachments = frame.attachments;
    attachments.color[0] = snapshot;
    std::memcpy(setup.data() + offsetof(decltype(frame), attachments), &attachments, sizeof(attachments));
    replay.submit(setup, false, guest_queue);
    replay.submit(std::as_bytes(std::span(&frame, 1)).subspan(offsetof(decltype(frame), draw)), false, guest_queue);
    if (pixel(8, 8) != std::array<uint8_t, 4>{255, 0, 0, 255})
        throw std::runtime_error("D3D12 guest draw did not retain the previous list's NVN state");
    replay.forget_queue(guest_queue);
    replay.remove_guest_graphics(guest_program.serial);
    std::puts("NVN queue state and guest DXIL pipeline across command lists passed");
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    try {
        const std::wstring_view mode = argc > 1 ? argv[1] : L"";
        if (argc == 1 || (argc == 2 && mode == L"--preview")) {
            run_sprite_preview(PreviewMode::interactive);
        } else if (argc == 2 && mode == L"--self-test") {
            test_guest_code();
            test_hid_ring();
            test_guest_to_d3d12();
            test_nvn_replay();
            run_sprite_preview(PreviewMode::offscreen);
        } else if (argc == 2 && mode == L"--test-present") {
            run_sprite_preview(PreviewMode::test_present);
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
            throw std::invalid_argument("Use --preview, --self-test, --test-present, --test-dxil <vertex> <fragment>, or --run-game/--run-module <prefix> <heap-bytes> <tick-hz> [dependency-prefix ...]");
        }
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "[RED] %s\n", e.what());
        return 1;
    }
}
