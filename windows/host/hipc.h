#pragma once

#include "hid_input.h"
#include "nso_module.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <set>
#include <map>
#include <memory>

class HorizonIpc {
public:
    struct GuestMemory {
        const void *context;
        bool (*writable)(const void *, uint64_t, uint64_t) noexcept;
        bool (*readable)(const void *, uint64_t, uint64_t) noexcept;
    };
    HorizonIpc();
    ~HorizonIpc();
    HorizonIpc(const HorizonIpc &) = delete;
    HorizonIpc &operator=(const HorizonIpc &) = delete;
    uint32_t connect_sm(uint64_t &handle) noexcept;
    uint32_t close(uint32_t handle) noexcept;
    uint32_t send(uint32_t handle, std::span<uint32_t, 64> message, GuestMemory memory) noexcept;
    uint64_t shared_memory_size(uint32_t handle) noexcept;
    void *wait_handle(uint32_t handle) noexcept;
    uint32_t copy_vsync_event() noexcept;
    uint32_t create_event() noexcept;
    uint32_t copy_event(HANDLE event) noexcept;
    HidInput &input() noexcept { return input_; }

private:
    enum class Service { unused, manager, settings, log_service, logger, error_writer, error_registrar,
                         time_service, system_clock, time_zone, time_memory, file_system, random,
                         applet_manager, application_proxy, application_functions, common_state_getter,
                         self_controller, window_controller, audio_controller, display_controller,
                         library_applet_creator, applet_debug, kernel_event, romfs_storage, account_service,
                         launch_parameter, launch_parameter_accessor, add_on_content, account_manager,
                         account_save, device_save, hid, hid_resource, hid_memory, audio_renderer_manager, audio_device,
                         vibration_list, save_file, account_save_readonly, device_save_readonly, save_directory,
                         apm_manager, apm_session, pctl_factory, pctl_service_uninitialized, pctl_service,
                         cache_reader, cache_storage };
    struct SaveTransaction;
    struct SaveFile {
        void *handle = nullptr;
        uint32_t mode = 0;
        SaveTransaction *transaction = nullptr;
        std::array<uint32_t, 6> recovered_date{};
    };
    struct SaveDirectory;
    struct Storage {
        const void *view = nullptr;
        HANDLE file_reader = nullptr;
        uint64_t size = 0;
        ~Storage();
        void open(const wchar_t *path);
        void read(uint64_t offset, std::span<std::byte> output) const noexcept;
    };
    struct Domain {
        unsigned references = 0;
        bool initialized = false;
        std::array<Service, 24> objects{};
        std::array<SaveFile, 24> files{};
        std::array<const Storage *, 24> storage{};
        std::array<std::shared_ptr<SaveDirectory>, 24> directories{};
    };
    struct Session {
        uint32_t handle = 0;
        Service service = Service::unused;
        bool initialized = false;
        Domain *domain = nullptr;
        bool closed = false;
        void *event = nullptr;
        SaveFile file;
        const Storage *storage = nullptr;
        std::shared_ptr<SaveDirectory> directory;
    };
    Session *find(uint32_t handle) noexcept;
    uint32_t allocate(Service service) noexcept;
    uint32_t copy_applet_event(size_t index) noexcept;
    static DWORD WINAPI vsync_main(void *context) noexcept;

    std::array<Session, 32> sessions_{};
    std::array<Domain, 32> domains_{};
    uint32_t next_ = 0x10000;
    uint64_t language_;
    std::array<char, 16> display_version_{};
    bool docked_ = false;
    HidInput input_;
    uint8_t applet_notifications_ = 0;
    uint32_t focus_policy_ = 0;
    uint32_t idle_time_detection_extension_ = 0;
    uint32_t termination_result_ = 0;
    uint32_t exit_locks_ = 0;
    std::set<uint32_t> vibration_handles_;
    uint32_t audio_volume_ = 0x3f800000;
    bool exit_to_library_applet_ = false;
    bool suspend_out_of_focus_ = false;
    bool application_running_ = false;
    bool foreground_message_pending_ = true;
    bool preselected_user_pending_ = true;
    std::array<void *, 7> applet_events_{};
    HANDLE vsync_event_ = nullptr, vsync_stop_ = nullptr, vsync_thread_ = nullptr, vsync_timer_ = nullptr;
    Storage romfs_;
    std::map<uint64_t, Storage> addons_;
    uint64_t addon_base_ = 0;
    std::shared_ptr<SaveTransaction> account_save_, device_save_;
    std::wstring cache_prefix_;
    std::map<uint16_t, std::unique_ptr<SaveTransaction>> caches_;
};

std::span<const HostImport> windows_account_imports() noexcept;
std::span<const HostImport> windows_settings_imports() noexcept;
void windows_apm_set_configuration(uint32_t mode, uint32_t configuration) noexcept;
uint32_t windows_apm_get_configuration(uint32_t mode) noexcept;
