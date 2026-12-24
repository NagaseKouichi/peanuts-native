#include "hipc.h"
#include "horizon.h"
#include "../../dm/host/language_code.h"

#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr uint32_t invalid_handle = 0xe401, no_sessions = 0xce01, peer_closed = 0xf601;
constexpr uint32_t not_registered = 0xe15, not_initialized = 0x415, unsupported = 0xf001;
constexpr uint32_t sfci = 0x49434653, sfco = 0x4f434653, special = 1u << 31;
// Match the default local user in dm/host/hle_account.c.
constexpr std::array<uint64_t, 2> local_user{0x78626c0000000001, 0x53574e4154495645};
constexpr char utc_location[0x24] = "Etc/UTC";

// Profile-selected calendar cells in a save header. Recover only the exact
// Unix epoch written by older hosts, without changing the transaction files.
struct SaveCalendar {
    std::string name;
    uint32_t size{};
    std::array<uint32_t, 6> offsets{};

    std::array<uint32_t, 6> recover(HANDLE file, std::string_view path) const
    {
        if (!size || path.substr(path.find_last_of('/') + 1) != name) return {};
        LARGE_INTEGER length;
        FILETIME modified;
        if (!GetFileSizeEx(file, &length) || length.QuadPart != size ||
            !GetFileTime(file, nullptr, nullptr, &modified)) return {};
        uint32_t header[1024];
        DWORD count;
        const DWORD bytes = *std::max_element(offsets.begin(), offsets.end()) + 4;
        // Guest reads and writes always seek to their explicit offset.
        if (!ReadFile(file, header, bytes, &count, nullptr) || count != bytes) return {};
        constexpr uint32_t epoch[] = {1970, 1, 1, 0, 0, 0};
        for (size_t i = 0; i < offsets.size(); ++i)
            if (header[offsets[i] / 4] != epoch[i]) return {};
        const uint64_t ticks = uint64_t(modified.dwHighDateTime) << 32 | modified.dwLowDateTime;
        const std::time_t seconds = int64_t(ticks / 10000000) - 11644473600LL;
        std::tm local{};
        if (seconds <= 0 || localtime_s(&local, &seconds)) return {};
        return {uint32_t(local.tm_year + 1900), uint32_t(local.tm_mon + 1), uint32_t(local.tm_mday),
                uint32_t(local.tm_hour), uint32_t(local.tm_min), uint32_t(local.tm_sec)};
    }

    void overlay(uint8_t *buffer, uint64_t start, DWORD count, const std::array<uint32_t, 6> &date) const
    {
        for (size_t i = 0; i < offsets.size(); ++i) {
            const auto first = std::max<uint64_t>(start, offsets[i]);
            const auto limit = std::min<uint64_t>(start + count, offsets[i] + 4);
            if (first < limit)
                std::memcpy(buffer + (first - start), reinterpret_cast<const uint8_t *>(&date[i]) +
                            (first - offsets[i]), limit - first);
        }
    }
};

const SaveCalendar &save_calendar()
{
    static const SaveCalendar calendar = [] {
        SaveCalendar rule{};
        const char *value = std::getenv("DM_WINDOWS_SAVE_CALENDAR");
        if (!value) return rule;
        std::istringstream fields(value);
        if (!(fields >> rule.name >> rule.size) || rule.size < 4) return SaveCalendar{};
        for (auto &offset : rule.offsets)
            if (!(fields >> offset) || offset % 4 || offset > 4092 || offset > rule.size - 4)
                return SaveCalendar{};
        return rule;
    }();
    return calendar;
}
std::array<std::atomic<uint32_t>, 2> performance_configurations{0x10000u, 0x10001u};
struct UtcCalendar {
    uint16_t year;
    uint8_t month, day, hour, minute, second, padding;
    uint32_t weekday, year_day;
    char abbreviation[8];
    uint32_t daylight_saving;
    int32_t utc_offset;
};
static_assert(sizeof(UtcCalendar) == 0x20);
struct LaunchUser {
    uint32_t magic = 0xc79497ca;
    uint32_t has_user = 1;
    std::array<uint64_t, 2> uid = local_user;
    std::array<std::byte, 0x70> reserved{};
};
static_assert(sizeof(LaunchUser) == 0x88);
constexpr LaunchUser launch_user;

struct FindHandle {
    HANDLE value;
    ~FindHandle() { if (value != INVALID_HANDLE_VALUE) FindClose(value); }
};

struct FileHandle {
    HANDLE value;
    ~FileHandle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

uint32_t list_local_users(int32_t *count, void *users, int capacity) noexcept
{
    if (!windows_guest_writable(reinterpret_cast<uint64_t>(count), sizeof(*count)) || capacity < 0 ||
        (capacity && !windows_guest_writable(reinterpret_cast<uint64_t>(users), sizeof(local_user))))
        return 0xcc01;
    if (capacity) std::memcpy(users, local_user.data(), sizeof(local_user));
    *count = capacity ? 1 : 0;
    return 0;
}

uint32_t local_nickname(char *name, const void *user) noexcept
{
    if (!windows_guest_writable(reinterpret_cast<uint64_t>(name), 33) ||
        !windows_guest_readable(reinterpret_cast<uint64_t>(user), sizeof(local_user)))
        return 0xcc01;
    if (std::memcmp(local_user.data(), user, sizeof(local_user))) return 0xd07c;
    std::memset(name, 0, 33);
    std::memcpy(name, "Player", 6);
    return 0;
}

uint64_t system_language()
{
    constexpr std::array supported{"ja", "en-US", "en-GB", "fr", "fr-CA", "de", "it", "es", "es-419",
                                   "nl", "pt", "pt-BR", "ru", "ko", "zh-Hans", "zh-Hant", "pl", "th"};
    char explicit_code[8]{};
    const auto size = GetEnvironmentVariableA("DM_LANG", explicit_code, sizeof(explicit_code));
    if (size && size < sizeof(explicit_code)) {
        const std::string_view requested(explicit_code, size);
        if (std::ranges::find(supported, requested) != supported.end()) {
            uint64_t packed = 0;
            std::memcpy(&packed, requested.data(), requested.size());
            return packed;
        }
    }
    wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
    GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH);
    const std::wstring_view code(locale);
    struct Locale { std::wstring_view windows; std::string_view horizon; };
    constexpr Locale languages[] = {
        {L"en-GB", "en-GB"}, {L"fr-CA", "fr-CA"}, {L"es-419", "es-419"},
        {L"es-MX", "es-419"}, {L"pt-BR", "pt-BR"}, {L"zh-TW", "zh-Hant"},
        {L"zh-HK", "zh-Hant"}, {L"zh", "zh-Hans"}, {L"ja", "ja"}, {L"fr", "fr"},
        {L"de", "de"}, {L"it", "it"}, {L"es", "es"}, {L"ko", "ko"},
        {L"nl", "nl"}, {L"pt", "pt"}, {L"ru", "ru"},
    };
    std::string_view result = "en-US";
    for (const auto &language : languages) {
        const auto length = language.windows.size();
        if (code.starts_with(language.windows) && (code.size() == length || code[length] == L'-')) {
            result = language.horizon;
            break;
        }
    }
    uint64_t packed = 0;
    std::memcpy(&packed, result.data(), result.size());
    return packed;
}

std::wstring environment_path(const wchar_t *name)
{
    const DWORD length = GetEnvironmentVariableW(name, nullptr, 0);
    if (!length) return {};
    std::wstring path(length, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, path.data(), length);
    if (!written || written >= length) throw std::runtime_error("Cannot read the configured Horizon path");
    path.resize(written);
    return path;
}

bool directory_is_local(const std::wstring &path)
{
    const auto flags = GetFileAttributesW(path.c_str());
    return flags != INVALID_FILE_ATTRIBUTES && (flags & FILE_ATTRIBUTE_DIRECTORY) && !(flags & FILE_ATTRIBUTE_REPARSE_POINT);
}

uint32_t save_error(DWORD error) noexcept
{
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return 0x202;
    if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS) return 0x402;
    if (error == ERROR_DISK_FULL || error == ERROR_HANDLE_DISK_FULL) return 0x7d002;
    return 0x2ee02;
}

uint32_t save_path(const std::wstring &root, std::string_view path, std::wstring &file, DWORD &flags)
{
    if (path.empty() || path.front() != '/' || !directory_is_local(root)) return 0x2ee02;
    file = root;
    flags = FILE_ATTRIBUTE_DIRECTORY;
    size_t start = 1;
    while (start < path.size()) {
        const auto end = path.find('/', start);
        const auto part = path.substr(start, end == path.npos ? path.npos : end - start);
        if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ' ||
            part.find_first_of("\\:<>\"|?*") != part.npos) return 0x2ee02;
        wchar_t name[0x301];
        const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, part.data(), static_cast<int>(part.size()), name, 0x300);
        if (!length) return 0x2ee02;
        file.push_back(L'\\');
        file.append(name, length);
        flags = GetFileAttributesW(file.c_str());
        if (flags == INVALID_FILE_ATTRIBUTES) {
            const auto error = GetLastError();
            if (end == path.npos && error == ERROR_FILE_NOT_FOUND) return 0;
            return save_error(error);
        }
        if (flags & FILE_ATTRIBUTE_REPARSE_POINT) return 0x2ee02;
        if (end == path.npos) return 0;
        if (!(flags & FILE_ATTRIBUTE_DIRECTORY)) return 0x202;
        start = end + 1;
    }
    return 0;
}

enum class DirectoryRemoval { contents, tree, child };

uint32_t remove_save_directory(const std::wstring &path, DirectoryRemoval mode)
{
    // Hold each directory open without delete sharing during traversal. Open
    // reparse points themselves so a junction can never redirect the walk.
    const bool remove_entry = mode != DirectoryRemoval::contents;
    FileHandle entry{CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | (remove_entry ? DELETE : 0),
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    if (entry.value == INVALID_HANDLE_VALUE) return save_error(GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(entry.value, &info)) return save_error(GetLastError());
    const bool directory = info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
    const bool reparse = info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT;
    if (mode != DirectoryRemoval::child && (!directory || reparse)) return 0x202;
    if (directory && !reparse) {
        WIN32_FIND_DATAW child{};
        FindHandle search{FindFirstFileW((path + L"\\*").c_str(), &child)};
        if (search.value == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_NOT_FOUND)
            return save_error(GetLastError());
        if (search.value != INVALID_HANDLE_VALUE) {
            do {
                const std::wstring_view name(child.cFileName);
                if (name == L"." || name == L"..") continue;
                if (const auto result = remove_save_directory(path + L"\\" + child.cFileName, DirectoryRemoval::child))
                    return result;
            } while (FindNextFileW(search.value, &child));
            if (GetLastError() != ERROR_NO_MORE_FILES) return save_error(GetLastError());
        }
    }
    if (!remove_entry) return 0;
    FILE_DISPOSITION_INFO disposition{TRUE};
    return SetFileInformationByHandle(entry.value, FileDispositionInfo, &disposition, sizeof(disposition))
        ? 0 : save_error(GetLastError());
}

uint32_t copy_save_tree(const std::wstring &from, const std::wstring &to, std::span<std::byte> buffer)
{
    FileHandle source{CreateFileW(from.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr)};
    if (source.value == INVALID_HANDLE_VALUE) return save_error(GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(source.value, &info)) return save_error(GetLastError());
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) return 0x2ee02;
    if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        if (!CreateDirectoryW(to.c_str(), nullptr)) return save_error(GetLastError());
        WIN32_FIND_DATAW child{};
        FindHandle search{FindFirstFileW((from + L"\\*").c_str(), &child)};
        if (search.value == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND ? 0 : save_error(error);
        }
        do {
            const std::wstring_view name(child.cFileName);
            if (name == L"." || name == L"..") continue;
            const auto suffix = std::wstring(L"\\") + child.cFileName;
            if (const auto result = copy_save_tree(from + suffix, to + suffix, buffer)) return result;
        } while (FindNextFileW(search.value, &child));
        const auto error = GetLastError();
        return error == ERROR_NO_MORE_FILES ? 0 : save_error(error);
    }

    FileHandle destination{CreateFileW(to.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                       FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (destination.value == INVALID_HANDLE_VALUE) return save_error(GetLastError());
    for (;;) {
        DWORD bytes = 0, written = 0;
        if (!ReadFile(source.value, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes, nullptr))
            return save_error(GetLastError());
        if (!bytes) break;
        if (!WriteFile(destination.value, buffer.data(), bytes, &written, nullptr)) return save_error(GetLastError());
        if (written != bytes) return 0x2ee02;
    }
    if (!SetFileTime(destination.value, &info.ftCreationTime, &info.ftLastAccessTime, &info.ftLastWriteTime) ||
        !FlushFileBuffers(destination.value)) return save_error(GetLastError());
    return 0;
}

} // namespace

void windows_apm_set_configuration(uint32_t mode, uint32_t configuration) noexcept
{
    if (mode < performance_configurations.size()) performance_configurations[mode].store(configuration);
}

uint32_t windows_apm_get_configuration(uint32_t mode) noexcept
{
    return mode < performance_configurations.size() ? performance_configurations[mode].load() : 0;
}

struct HorizonIpc::SaveDirectory {
    struct Entry {
        char name[0x301]{};
        uint8_t attributes = 0;
        uint8_t reserved[2]{};
        uint32_t type = 0;
        uint64_t size = 0;
    };
    static_assert(offsetof(Entry, type) == 0x304 && sizeof(Entry) == 0x310);
    static constexpr uint32_t directories = 1, files = 2, omit_size = 1u << 31;
    std::vector<Entry> entries;
    size_t position = 0;

    uint32_t open(const std::wstring &path, uint32_t mode)
    {
        WIN32_FIND_DATAW data{};
        FindHandle search{FindFirstFileW((path + L"\\*").c_str(), &data)};
        if (search.value == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND ? 0 : save_error(error);
        }
        do {
            const std::wstring_view name(data.cFileName);
            if (name == L"." || name == L".." || (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            const bool directory = data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
            if (!(mode & (directory ? directories : files))) continue;
            Entry entry;
            if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data.cFileName, -1,
                                     entry.name, sizeof(entry.name), nullptr, nullptr)) return 0x2ee02;
            entry.type = directory ? 0 : 1;
            if (!directory && !(mode & omit_size))
                entry.size = (uint64_t{data.nFileSizeHigh} << 32) | data.nFileSizeLow;
            entries.push_back(entry);
        } while (FindNextFileW(search.value, &data));
        const auto error = GetLastError();
        return error == ERROR_NO_MORE_FILES ? 0 : save_error(error);
    }
};

struct HorizonIpc::SaveTransaction {
    const std::wstring committed, work, staged, backup;
    FileHandle lock{INVALID_HANDLE_VALUE};
    bool mounted = false;
    uint32_t write_error = 0;

    explicit SaveTransaction(const std::wstring &path)
        : committed(path), work(path + L".nx-work"), staged(path + L".nx-new"), backup(path + L".nx-old") {}

    static uint32_t inspect(const std::wstring &path, bool &exists)
    {
        const auto attributes = GetFileAttributesW(path.c_str());
        exists = attributes != INVALID_FILE_ATTRIBUTES;
        if (!exists) {
            const auto error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : save_error(error);
        }
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return 0x2ee02;
        return 0;
    }

    static uint32_t discard(const std::wstring &path)
    {
        bool exists;
        if (const auto result = inspect(path, exists)) return result;
        return exists ? remove_save_directory(path, DirectoryRemoval::tree) : 0;
    }

    uint32_t recover()
    {
        bool current, previous, staging;
        if (const auto result = inspect(committed, current)) return result;
        if (const auto result = inspect(backup, previous)) return result;
        if (const auto result = inspect(staged, staging)) return result;
        if (previous && staging && current) {
            // Older launchers may create the missing mount directory before
            // the host starts. While staging still exists it was never
            // published. Remove only the empty placeholder.
            if (!RemoveDirectoryW(committed.c_str())) return save_error(GetLastError());
            current = false;
        }
        // A stopped publication always has one complete committed version.
        // If the original name is absent, put the preceding commit back.
        if (previous && !current &&
            !MoveFileExW(backup.c_str(), committed.c_str(), MOVEFILE_WRITE_THROUGH)) return save_error(GetLastError());
        if (previous && current) {
            if (const auto result = discard(backup)) return result;
        }
        return staging ? discard(staged) : 0;
    }

    uint32_t acquire()
    {
        if (lock.value == INVALID_HANDLE_VALUE) {
            FileHandle handle{CreateFileW((committed + L".nx-lock").c_str(), GENERIC_READ | GENERIC_WRITE,
                                          0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN |
                                          FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
            if (handle.value == INVALID_HANDLE_VALUE) return save_error(GetLastError());
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(handle.value, &info) ||
                (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return 0x2ee02;
            std::swap(lock.value, handle.value);
        }
        return recover();
    }

    uint32_t ensure()
    {
        if (const auto result = acquire()) return result;
        if (directory_is_local(committed)) return 0;
        return CreateDirectoryW(committed.c_str(), nullptr) ? 0 : save_error(GetLastError());
    }

    uint32_t mount()
    {
        if (mounted) return 0;
        if (const auto result = acquire()) return result;
        if (const auto result = discard(work)) return result;
        if (const auto result = clone(committed, work)) return result;
        mounted = true;
        return 0;
    }

    static uint32_t clone(const std::wstring &from, const std::wstring &to)
    {
        const auto buffer = std::make_unique<std::array<std::byte, 65536>>();
        return copy_save_tree(from, to, *buffer);
    }

    uint32_t commit()
    {
        if (write_error) return write_error;
        if (const auto result = recover()) return result;
        if (const auto result = clone(work, staged)) return result;
        if (!MoveFileExW(committed.c_str(), backup.c_str(), MOVEFILE_WRITE_THROUGH)) return save_error(GetLastError());
        if (!MoveFileExW(staged.c_str(), committed.c_str(), MOVEFILE_WRITE_THROUGH)) {
            const auto error = GetLastError();
            MoveFileExW(backup.c_str(), committed.c_str(), MOVEFILE_WRITE_THROUGH);
            return save_error(error);
        }
        // Publication is complete. Recovery can remove the previous version if
        // its directory is temporarily in use.
        discard(backup);
        return 0;
    }
};

std::span<const HostImport> windows_account_imports() noexcept
{
    static const std::array imports{
        HostImport{"_ZN2nn7account12ListAllUsersEPiPNS0_3UidEi", reinterpret_cast<uint64_t>(list_local_users)},
        HostImport{"_ZN2nn7account13ListOpenUsersEPiPNS0_3UidEi", reinterpret_cast<uint64_t>(list_local_users)},
        HostImport{"_ZN2nn7account18ListQualifiedUsersEPiPNS0_3UidEi", reinterpret_cast<uint64_t>(list_local_users)},
        HostImport{"_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE", reinterpret_cast<uint64_t>(local_nickname)},
    };
    return imports;
}

std::span<const HostImport> windows_settings_imports() noexcept
{
    const auto language_equal = +[](const int32_t *lang, const char *code) -> unsigned {
        return language_code_matches(*lang, code);
    };
    const auto code_equal = +[](const char *code, const int32_t *lang) -> unsigned {
        return language_code_matches(*lang, code);
    };
    const auto make_code = +[](int lang) -> uint64_t {
        uint64_t code = 0;
        if (static_cast<unsigned>(lang) < std::size(k_lang_code))
            std::memcpy(&code, k_lang_code[lang], sizeof(code));
        return code;
    };
    static const std::array imports{
        HostImport{"_ZN2nn8settingseqERKNS0_8LanguageERKNS0_12LanguageCodeE", reinterpret_cast<uint64_t>(language_equal)},
        HostImport{"_ZN2nn8settingseqERKNS0_12LanguageCodeERKNS0_8LanguageE", reinterpret_cast<uint64_t>(code_equal)},
        HostImport{"_ZN2nn8settings12LanguageCode4MakeENS0_8LanguageE", reinterpret_cast<uint64_t>(make_code)},
    };
    return imports;
}

HorizonIpc::HorizonIpc() : language_(system_language())
{
    if (const char *version = std::getenv("DM_HORIZON_DISPLAY_VERSION"); version && *version) {
        std::copy_n(version, std::min(std::strlen(version), display_version_.size() - 1), display_version_.begin());
    }
    docked_ = environment_path(L"DM_OPMODE") == L"1";
    input_.set_docked(docked_);
    auto save_root = environment_path(L"DM_HORIZON_SAVE");
    if (!save_root.empty()) {
        if (!directory_is_local(save_root)) throw std::runtime_error("DM_HORIZON_SAVE must name a local directory");
        // Cache storage stays in the work directory. Android keeps a device-only
        // save at the main path, and a second mount beside it for dual-save games.
        const auto main = environment_path(L"DM_HORIZON_SAVE_MAIN");
        if (main.empty()) {
            account_save_ = std::make_shared<SaveTransaction>(save_root + L"\\account");
            device_save_ = std::make_shared<SaveTransaction>(save_root + L"\\device");
        } else {
            const std::filesystem::path path(main);
            if (!path.is_absolute() || !path.has_filename() || path.filename() == L"." ||
                path.filename() == L".." || !directory_is_local(path.parent_path().wstring()))
                throw std::runtime_error("Invalid game save directory");
            account_save_ = std::make_shared<SaveTransaction>(main);
            device_save_ = environment_path(L"DM_HORIZON_DEVICE_ONLY") == L"1"
                ? account_save_ : std::make_shared<SaveTransaction>(main + L"_device");
        }
        cache_prefix_ = save_root + L"\\cache-";
        for (const auto &entry : std::filesystem::directory_iterator(save_root)) {
            const auto name = entry.path().filename().wstring();
            if (!name.starts_with(L"cache-") || name.size() <= 6 || name.size() > 11 ||
                name.find_first_not_of(L"0123456789", 6) != std::wstring::npos) continue;
            const auto index = std::stoul(name.substr(6));
            if (index <= UINT16_MAX && name == L"cache-" + std::to_wstring(index) &&
                directory_is_local(entry.path().wstring()))
                caches_.emplace(index, std::make_unique<SaveTransaction>(entry.path().wstring()));
        }
    }
    if (const auto path = environment_path(L"DM_HORIZON_ROMFS"); !path.empty()) romfs_.open(path.c_str());
    if (const auto title = environment_path(L"DM_GAME"); title.size() == 16 &&
        title.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos)
        addon_base_ = (std::stoull(title, nullptr, 16) & ~uint64_t{0xff}) + 0x1000;
    const auto dir = environment_path(L"DM_HORIZON_DLC");
    if (dir.empty()) return;
    if (!addon_base_) throw std::runtime_error("DM_GAME is required for DLC storage");
    for (const auto &entry : std::filesystem::directory_iterator(dir)) {
        const auto name = entry.path().stem().wstring();
        if (entry.path().extension() != L".bin" || name.size() != 16 ||
            name.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) continue;
        const auto id = std::stoull(name, nullptr, 16);
        if (id <= addon_base_ || id - addon_base_ > 2000) continue;
        auto [slot, inserted] = addons_.try_emplace(id);
        if (inserted) slot->second.open(entry.path().c_str());
    }
}

void HorizonIpc::Storage::open(const wchar_t *path)
{
    FileHandle file{CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open a Horizon RomFS image");
    LARGE_INTEGER bytes{};
    HANDLE mapping = nullptr;
    if (GetFileSizeEx(file.value, &bytes) && bytes.QuadPart >= 0x50)
        mapping = CreateFileMappingW(file.value, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!mapping) throw std::runtime_error("Cannot map a Horizon RomFS image");
    view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(mapping);
    if (!view) throw std::runtime_error("Cannot read a mapped Horizon RomFS image");
    size = static_cast<uint64_t>(bytes.QuadPart);
    file_reader = file.value;
    file.value = INVALID_HANDLE_VALUE;
}

HorizonIpc::Storage::~Storage()
{
    if (view) UnmapViewOfFile(view);
    if (file_reader) CloseHandle(file_reader);
}

void HorizonIpc::Storage::read(uint64_t offset, std::span<std::byte> output) const noexcept
{
    constexpr size_t bulk_read_minimum = 256 * 1024;
    if (output.size() >= bulk_read_minimum && output.size() <= MAXDWORD) {
        // The service lock serializes seek and read on this storage handle.
        LARGE_INTEGER position;
        position.QuadPart = static_cast<int64_t>(offset);
        const auto requested = static_cast<DWORD>(output.size());
        DWORD transferred = 0;
        if (SetFilePointerEx(file_reader, position, nullptr, FILE_BEGIN) &&
            ReadFile(file_reader, output.data(), requested, &transferred, nullptr) && transferred == requested)
            return;
    }
    std::memcpy(output.data(), static_cast<const std::byte *>(view) + offset, output.size());
}

HorizonIpc::~HorizonIpc()
{
    for (const auto &session : sessions_) {
        if (session.event) CloseHandle(session.event);
        if (session.file.handle) CloseHandle(session.file.handle);
    }
    for (const auto &domain : domains_)
        for (const auto &file : domain.files) if (file.handle) CloseHandle(file.handle);
    if (vsync_thread_) {
        SetEvent(vsync_stop_);
        WaitForSingleObject(vsync_thread_, INFINITE);
        CloseHandle(vsync_thread_);
    }
    if (vsync_timer_) CloseHandle(vsync_timer_);
    if (vsync_stop_) CloseHandle(vsync_stop_);
    if (vsync_event_) CloseHandle(vsync_event_);
    for (const auto event : applet_events_) if (event) CloseHandle(event);
}

HorizonIpc::Session *HorizonIpc::find(uint32_t handle) noexcept
{
    if (!handle) return nullptr;
    for (auto &session : sessions_)
        if (session.handle == handle) return &session;
    return nullptr;
}

uint32_t HorizonIpc::allocate(Service service) noexcept
{
    for (auto &session : sessions_) {
        if (session.handle) continue;
        if (next_ >= 0x40000000) return 0;
        session = {};
        session.handle = next_++;
        session.service = service;
        return session.handle;
    }
    return 0;
}

uint32_t HorizonIpc::connect_sm(uint64_t &handle) noexcept
{
    const auto session = allocate(Service::manager);
    if (!session) return no_sessions;
    handle = session;
    return 0;
}

uint32_t HorizonIpc::close(uint32_t handle) noexcept
{
    auto *session = find(handle);
    if (!session) return invalid_handle;
    if (session->domain && --session->domain->references == 0) {
        for (const auto &file : session->domain->files) if (file.handle) CloseHandle(file.handle);
        *session->domain = {};
    }
    if (session->event) CloseHandle(session->event);
    if (session->file.handle) CloseHandle(session->file.handle);
    *session = {};
    return 0;
}

uint64_t HorizonIpc::shared_memory_size(uint32_t handle) noexcept
{
    auto *session = find(handle);
    if (!session) return 0;
    if (session->service == Service::time_memory) return 0x1000;
    if (session->service == Service::hid_memory) return HidInput::shared_size;
    return 0;
}

void *HorizonIpc::wait_handle(uint32_t handle) noexcept
{
    const auto *session = find(handle);
    return session ? session->event : nullptr;
}

uint32_t HorizonIpc::copy_applet_event(size_t index) noexcept
{
    auto &event = applet_events_[index];
    if (!event) event = CreateEventW(nullptr, TRUE, index == 2 || (index == 5 && docked_) ||
                                   (index == 0 && foreground_message_pending_), nullptr);
    return copy_event(event);
}

DWORD WINAPI HorizonIpc::vsync_main(void *context) noexcept
{
    const auto &ipc = *static_cast<const HorizonIpc *>(context);
    const HANDLE wait[] = {ipc.vsync_stop_, ipc.vsync_timer_};
    LARGE_INTEGER frequency, now;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    const auto period = frequency.QuadPart / 60;
    auto next = now.QuadPart + period;
    for (;;) {
        const auto delay = std::max<LONGLONG>(1, (next - now.QuadPart) * 10000000 / frequency.QuadPart);
        const LARGE_INTEGER due{.QuadPart = -delay};
        if (!SetWaitableTimer(ipc.vsync_timer_, &due, 0, nullptr, nullptr, FALSE) ||
            WaitForMultipleObjects(2, wait, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) return 0;
        SetEvent(ipc.vsync_event_);
        QueryPerformanceCounter(&now);
        next += period;
        if (next <= now.QuadPart) next = now.QuadPart + period;
    }
}

uint32_t HorizonIpc::copy_vsync_event() noexcept
{
    if (!vsync_event_) vsync_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!vsync_stop_) vsync_stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!vsync_timer_)
        vsync_timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                             TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!vsync_event_ || !vsync_stop_ || !vsync_timer_) return 0;
    if (!vsync_thread_) vsync_thread_ = CreateThread(nullptr, 0, vsync_main, this, 0, nullptr);
    return vsync_thread_ ? copy_event(vsync_event_) : 0;
}

uint32_t HorizonIpc::create_event() noexcept
{
    const auto handle = allocate(Service::kernel_event);
    if (!handle) return 0;
    auto *session = find(handle);
    session->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (session->event) return handle;
    close(handle);
    return 0;
}

uint32_t HorizonIpc::copy_event(HANDLE event) noexcept
{
    if (!event) return 0;
    const auto handle = allocate(Service::kernel_event);
    if (!handle) return 0;
    auto *session = find(handle);
    const auto process = GetCurrentProcess();
    if (!DuplicateHandle(process, event, process, &session->event, SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, 0)) {
        close(handle);
        return 0;
    }
    return handle;
}

uint32_t HorizonIpc::send(uint32_t handle, std::span<uint32_t, 64> m, GuestMemory memory) noexcept
{
    const bool trace = GetEnvironmentVariableW(L"DM_SVC", nullptr, 0) != 0;
    auto *session = find(handle);
    if (!session) {
        if (trace) {
            std::fprintf(stderr, " [invalid HIPC handle %#x, header %#x %#x]", handle, m[0], m[1]);
            for (size_t header = 4; header <= 16; header += 4)
                if (m[header] == sfci) std::fprintf(stderr, " [CMIF cmd %u]", m[header + 2]);
        }
        return invalid_handle;
    }
    if (session->closed || shared_memory_size(handle) || session->event) return peer_closed;
    if (trace) std::fprintf(stderr, " [HIPC header %#x %#x %#x]", m[0], m[1], m[2]);
    const auto type = m[0] & 0xffff;
    if (type == 2 || type == 15) {
        session->closed = true;
        return peer_closed;
    }
    const bool tipc = type >= 16;
    const bool control = type == 5 || type == 7;
    const bool domain = session->domain && !control && !tipc;
    auto &initialized = domain ? session->domain->initialized : session->initialized;
    const uint32_t descriptors = m[0] >> 16;
    const bool input_buffer = !tipc && (descriptors == 0x10 || descriptors == 0x11);
    const bool output_buffer = !tipc && descriptors == 0x100;
    const bool input_path = !tipc && (descriptors == 1 || descriptors == 2);
    const bool input_pointer_pair = input_path && descriptors == 2;
    const uint32_t receive_mode = (m[1] >> 10) & 15;
    if ((descriptors && !input_buffer && !output_buffer && !input_path) ||
        (m[1] & ~(special | 0x3fff)) ||
        (receive_mode && (!output_buffer || receive_mode != 3)) ||
        (!tipc && !control && type != 4 && type != 6))
        return unsupported;

    size_t data = 2;
    const bool send_pid = (m[1] & special) != 0;
    bool current_process = false;
    if (send_pid) {
        current_process = session->service == Service::applet_manager && m[2] == 3 && m[5] == 0xffff8001;
        if (m[2] != 1 && !current_process) return unsupported;
        data += current_process ? 4 : 3;
    }
    const auto descriptor = data;
    if (input_buffer || output_buffer) data += 3; // One map-alias descriptor.
    if (input_path || descriptors == 0x11) data += 2; // One input pointer descriptor.
    if (input_pointer_pair) data += 2;
    const auto end = data + (m[1] & 0x3ff);
    auto cm = (data + 3) & ~size_t{3};
    if (end > m.size()) return invalid_handle;
    // AutoSelect emits an unused receive-list entry when the server's pointer
    // buffer is zero and the real output uses the map-alias descriptor.
    if (receive_mode && (end + 2 > m.size() || m[end] || m[end + 1])) return unsupported;
    auto *service_slot = &session->service;
    auto *save_file = &session->file;
    auto *save_directory = &session->directory;
    auto storage = session->storage;
    if (domain) {
        if (cm + 4 > end) return invalid_handle;
        const auto request = m[cm] & 0xff;
        const auto object = m[cm + 1];
        auto &objects = session->domain->objects;
        if (!object || object > objects.size()) return invalid_handle;
        save_file = &session->domain->files[object - 1];
        save_directory = &session->domain->directories[object - 1];
        storage = session->domain->storage[object - 1];
        service_slot = &objects[object - 1];
        if (*service_slot == Service::unused) return invalid_handle;
        if (request == 2) { // Close a domain object.
            if (save_file->handle) CloseHandle(save_file->handle);
            *save_file = {};
            save_directory->reset();
            session->domain->storage[object - 1] = nullptr;
            objects[object - 1] = Service::unused;
            std::ranges::fill(m, 0);
            return 0;
        }
        if (request != 1 || (m[cm] & 0xff00)) return unsupported;
        cm += 4;
    }
    const auto service = *service_slot;
    const bool account_save = service == Service::account_save || service == Service::account_save_readonly;
    const bool device_save = service == Service::device_save || service == Service::device_save_readonly;
    const bool read_only_save = service == Service::account_save_readonly || service == Service::device_save_readonly;
    auto *transaction = account_save ? account_save_.get() : device_save ? device_save_.get() :
                        service == Service::cache_storage ? save_file->transaction : nullptr;
    if (input_buffer && service != Service::logger && service != Service::audio_device && service != Service::save_file)
        return unsupported;
    if (output_buffer && service != Service::random && service != Service::romfs_storage &&
        service != Service::launch_parameter_accessor && service != Service::audio_device && service != Service::save_file &&
        service != Service::add_on_content && service != Service::save_directory && service != Service::cache_reader)
        return unsupported;
    if (input_path && !transaction && service != Service::hid &&
        service != Service::audio_device)
        return unsupported;
    if (!tipc && (cm + 4 > end || m[cm] != sfci))
        return invalid_handle;
    const auto command = tipc ? type - 16 : m[cm + 2];
    const auto version = tipc ? 0 : m[cm + 1];
    const auto token = tipc ? 0 : m[cm + 3];
    const auto args = tipc ? data : cm + 4;
    if (input_pointer_pair && !((service == Service::hid && command == 206) ||
                                (transaction && (command == 5 || command == 6))))
        return unsupported;
    if (trace)
        std::fprintf(stderr, " [HIPC type %u service %u cmd %u]", type, static_cast<unsigned>(service), command);
    uint32_t result = unsupported, moved = 0, copied = 0, child = 0;
    uint64_t output = 0;
    const std::array<uint64_t, 2> cache_result{1, 0}; // User space, no additional space needed.
    UtcCalendar calendar{};
    HidInput::Vibration vibration_reply{};
    const void *output_data = &output;
    size_t output_size = 0;
    uint64_t buffer_address = 0, buffer_size = 0;
    const auto pointer_buffer = [&](size_t at) {
        const uint32_t packed = m[at];
        const uint64_t address = m[at + 1] | (uint64_t{(packed >> 12) & 15} << 32) |
                                 (uint64_t{(packed >> 6) & 63} << 36);
        return std::pair<uint64_t, uint64_t>{address, packed >> 16};
    };
    if (input_path) std::tie(buffer_address, buffer_size) = pointer_buffer(descriptor);
    const auto guest_path = [&](size_t at, std::string_view &path) {
        const auto [address, bytes] = pointer_buffer(at);
        if (!bytes || bytes > 0x301 || !memory.readable(memory.context, address, bytes)) return uint32_t{0xcc01};
        const auto *name = reinterpret_cast<const char *>(address);
        const auto *nul = static_cast<const char *>(std::memchr(name, 0, bytes));
        if (!nul) return uint32_t{0x2ee02};
        path = std::string_view(name, nul - name);
        return uint32_t{0};
    };
    if (output_buffer || input_buffer) {
        const auto alias = descriptor + (descriptors == 0x11 ? 2 : 0);
        if (descriptors == 0x11 && ((m[descriptor] >> 16) || m[descriptor + 1])) return unsupported;
        const uint32_t high = m[alias + 2];
        buffer_address = m[alias + 1] | (uint64_t{high >> 28} << 32) |
                         (uint64_t{(high >> 2) & 0x3fffff} << 36);
        buffer_size = m[alias] | (uint64_t{(high >> 24) & 0xf} << 32);
        if (trace) std::fprintf(stderr, " [%s buffer %#llx size %#llx]", output_buffer ? "output" : "input", static_cast<unsigned long long>(buffer_address),
                                static_cast<unsigned long long>(buffer_size));
    }
    const auto open_object = [&](Service target) {
        if (domain) {
            auto &objects = session->domain->objects;
            auto slot = std::ranges::find(objects, Service::unused);
            if (slot != objects.end()) {
                *slot = target;
                child = static_cast<uint32_t>(slot - objects.begin() + 1);
            }
        } else {
            moved = allocate(target);
        }
        return moved || child ? 0u : no_sessions;
    };
    const auto open_storage = [&](const Storage &image) {
        if (!image.view) return uint32_t{0x202};
        const auto status = open_object(Service::romfs_storage);
        if (!status) {
            if (domain) session->domain->storage[child - 1] = &image;
            else find(moved)->storage = &image;
        }
        return status;
    };
    if (control) {
        if (command == 0 && !session->domain) { // ConvertCurrentObjectToDomain.
            auto slot = std::ranges::find_if(domains_, [](const auto &item) { return !item.references; });
            if (slot == domains_.end()) result = no_sessions;
            else {
                session->domain = &*slot;
                slot->references = 1;
                slot->initialized = initialized;
                slot->objects[0] = service;
                slot->storage[0] = storage;
                result = 0;
                output = 1;
                output_size = sizeof(uint32_t);
            }
        } else if (command == 2 || (command == 4 && args < end)) { // CloneCurrentObject[Ex].
            moved = allocate(service);
            result = moved ? 0 : no_sessions;
            if (auto *clone = find(moved)) {
                clone->initialized = initialized;
                clone->storage = storage;
                if (service == Service::cache_storage || service == Service::cache_reader) clone->file = *save_file;
                clone->directory = *save_directory;
                clone->domain = session->domain;
                if (clone->domain) ++clone->domain->references;
            }
        } else if (command == 3) { // Guest filesystem paths use the pointer descriptor.
            result = 0;
            output = service == Service::file_system || service == Service::hid ? 0x1000 : 0;
            output_size = sizeof(uint16_t);
        }
    } else if (service == Service::manager) {
        if (command == 0 && send_pid) {
            initialized = true;
            result = 0;
        } else if (command == 1 && args + 2 <= end) {
            uint64_t name;
            std::memcpy(&name, &m[args], sizeof(name));
            if (trace)
                std::fprintf(stderr, " [sm:GetService %.8s]", reinterpret_cast<const char *>(&name));
            if (!initialized) result = not_initialized;
            else {
                Service target = Service::unused;
                if (name == 0x746573) target = Service::settings; // "set"
                else if (name == 0x6d6c) target = Service::log_service; // "lm"
                else if (name == 0x77613a78746365) target = Service::error_writer; // "ectx:aw"
                else if (name == 0x753a656d6974) target = Service::time_service; // "time:u"
                else if (name == 0x7672732d707366) target = Service::file_system; // "fsp-srv"
                else if (name == 0x676e727363) target = Service::random; // "csrng"
                else if (name == 0x454f74656c707061) target = Service::applet_manager; // "appletOE"
                else if (name == 0x30753a636361) target = Service::account_service; // "acc:u0"
                else if (name == 0x753a636f61) target = Service::add_on_content; // "aoc:u"
                else if (name == 0x646968) target = Service::hid; // "hid"
                else if (name == 0x753a6e6572647561) target = Service::audio_renderer_manager; // "audren:u"
                else if (name == 0x6d7061 || name == 0x6d613a6d7061) target = Service::apm_manager; // "apm", "apm:am"
                else if (name == 0x6c746370) target = Service::pctl_factory; // Application service "pctl".
                result = target == Service::unused ? not_registered : open_object(target);
            }
        }
    } else if (service == Service::apm_manager && !tipc) {
        if (command == 0) result = open_object(Service::apm_session);
        else if (command == 1) {
            output = docked_;
            output_size = sizeof(uint32_t);
            result = 0;
        } else if (command == 6) {
            output_size = sizeof(uint8_t); // Host CPU clocks stay under Windows control.
            result = 0;
        }
    } else if (service == Service::apm_session && !tipc && args < end) {
        if (m[args] > 1) result = 0xcc01;
        else if (command == 0 && args + 2 <= end) {
            windows_apm_set_configuration(m[args], m[args + 1]);
            result = 0;
        } else if (command == 1) {
            output = windows_apm_get_configuration(m[args]);
            output_size = sizeof(uint32_t);
            result = 0;
        }
    } else if (service == Service::pctl_factory && !tipc && send_pid && args + 2 <= end && command <= 1) {
        result = open_object(command == 0 ? Service::pctl_service : Service::pctl_service_uninitialized);
    } else if ((service == Service::pctl_service || service == Service::pctl_service_uninitialized) && !tipc) {
        if (command == 1) {
            *service_slot = Service::pctl_service;
            result = 0;
        } else if (service == Service::pctl_service_uninitialized) result = not_initialized;
        else if (command == 1001 || command == 1018) {
            result = 0x1ba8e; // This offline host makes free communication unavailable.
        } else if (command == 1017) result = 0;
    } else if (service == Service::settings && !tipc && command == 0) {
        result = 0;  // GetLanguageCode
        output = language_;
        output_size = sizeof(output);
    } else if (service == Service::settings && !tipc && command == 2 && args < end) {
        if (m[args] >= std::size(k_lang_code)) result = 0xcc01;
        else {
            std::memcpy(&output, k_lang_code[m[args]], sizeof(output));
            output_size = sizeof(output);
            result = 0;
        }
    } else if (service == Service::log_service && !tipc && command == 0 && send_pid && args + 2 <= end) {
        result = open_object(Service::logger); // OpenLogger
    } else if (service == Service::logger && !tipc &&
               ((command == 0 && input_buffer) || (command == 1 && args < end))) {
        // The retail logging interface accepts packets and destinations with no output.
        // Protocol: https://switchbrew.org/wiki/Log_services
        result = 0;
    } else if (service == Service::error_writer && !tipc && command == 0) {
        // CreateContextRegistrar. The SDK holds this object for later error reporting.
        // Protocol: https://switchbrew.org/wiki/Glue_services#ectx:aw
        result = open_object(Service::error_registrar);
    } else if (service == Service::time_service && !tipc && (command == 0 || command == 4)) {
        result = open_object(Service::system_clock); // Standard user and local clocks.
    } else if (service == Service::time_service && !tipc && command == 3) {
        result = open_object(Service::time_zone); // GetTimeZoneService
    } else if (service == Service::time_service && !tipc && command == 20) {
        copied = allocate(Service::time_memory); // GetSharedMemoryNativeHandle
        result = copied ? 0 : no_sessions;
    } else if (service == Service::time_zone && !tipc && command == 0) {
        // The Windows guest clock uses UTC until the host provides a time zone rule.
        output_data = utc_location;
        output_size = sizeof(utc_location);
        result = 0;
    } else if (service == Service::time_zone && !tipc && command == 101 && args + 2 <= end) {
        std::time_t seconds;
        static_assert(sizeof(seconds) == sizeof(uint64_t));
        std::memcpy(&seconds, &m[args], sizeof(seconds));
        std::tm utc{};
        if (gmtime_s(&utc, &seconds)) result = 0xcc01;
        else {
            calendar = {static_cast<uint16_t>(utc.tm_year + 1900), static_cast<uint8_t>(utc.tm_mon + 1),
                        static_cast<uint8_t>(utc.tm_mday), static_cast<uint8_t>(utc.tm_hour),
                        static_cast<uint8_t>(utc.tm_min), static_cast<uint8_t>(utc.tm_sec), 0,
                        static_cast<uint32_t>(utc.tm_wday), static_cast<uint32_t>(utc.tm_yday), "UTC", 0, 0};
            output_data = &calendar;
            output_size = sizeof(calendar);
            result = 0;
        }
    } else if (service == Service::system_clock && !tipc && command == 0) {
        FILETIME time;
        GetSystemTimePreciseAsFileTime(&time);
        const uint64_t ticks = (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        output = ticks / 10000000 - 11644473600; // Convert FILETIME to POSIX seconds.
        output_size = sizeof(output);
        result = 0;
    } else if (service == Service::file_system && !tipc && command == 1 && send_pid && args + 2 <= end) {
        // Bind the proxy to this process before it can open files or storage.
        initialized = true;
        result = 0;
    } else if (service == Service::file_system && !tipc && command == 1005 && initialized) {
        // GetGlobalAccessLogMode. Access logging to the console or SD card is disabled.
        output_size = sizeof(uint32_t);
        result = 0;
    } else if (service == Service::file_system && !tipc && command == 200 && initialized) {
        result = open_storage(romfs_);
    } else if (service == Service::file_system && !tipc && command == 202 && initialized && args + 4 <= end) {
        uint64_t id;
        std::memcpy(&id, &m[args + 2], sizeof(id));
        const auto addon = addons_.find(id);
        result = addon == addons_.end() ? 0x202 : open_storage(addon->second);
    } else if (service == Service::hid && !tipc && command == 0 && send_pid && args + 2 <= end) {
        uint64_t process;
        std::memcpy(&process, &m[args], sizeof(process));
        if (process == GetCurrentProcessId() || !process) result = open_object(Service::hid_resource);
    } else if (service == Service::hid_resource && !tipc && command == 0) {
        copied = allocate(Service::hid_memory);
        result = copied ? 0 : no_sessions;
    } else if (service == Service::hid && !tipc && (command == 21 || command == 31) && send_pid && args + 2 <= end) {
        // ActivateMouse / ActivateKeyboard. The guest HID rings for these
        // devices stay empty. Host keyboard input feeds the gamepad rings.
        result = 0;
    } else if (service == Service::hid && !tipc && (command == 66 || command == 67) && send_pid && args + 4 <= end) {
        // StartSixAxisSensor / StopSixAxisSensor. The gamepad provider has no
        // motion samples and the shared motion rings remain empty.
        result = 0;
    } else if (service == Service::hid && !tipc && (command == 103 || command == 104 || command == 109)) {
        input_.activate(command != 104);
        result = 0;
    } else if (service == Service::hid && !tipc && command == 100 && args < end) {
        input_.set_styles(m[args]);
        result = 0;
    } else if (service == Service::hid && !tipc && command == 101) {
        output = input_.styles();
        output_size = sizeof(uint32_t);
        result = 0;
    } else if (service == Service::hid && command == 102 && input_path) {
        std::array<uint32_t, 10> ids{};
        if (buffer_size > sizeof(ids) || buffer_size % sizeof(uint32_t) ||
            (buffer_size && !memory.readable(memory.context, buffer_address, buffer_size))) result = 0xcc01;
        else {
            if (buffer_size) std::memcpy(ids.data(), reinterpret_cast<const void *>(buffer_address), buffer_size);
            input_.set_ids(std::span(ids).first(buffer_size / sizeof(uint32_t)));
            result = 0;
        }
    } else if (service == Service::hid && !tipc && command == 106 && args < end) {
        const auto id = m[args];
        if (id < 8 || id == 0x20) {
            copied = copy_event(input_.style_event(id));
            result = copied ? 0 : no_sessions;
        } else result = 0x1c01;
    } else if (service == Service::hid && !tipc && command == 107 && send_pid && args + 2 <= end) {
        result = input_.disconnect(m[args]) ? 0 : 0x58aca;
    } else if (service == Service::hid && !tipc && command == 120 && args < end) {
        input_.set_joy_hold_type(m[args]); // SetNpadJoyHoldType
        result = 0;
    } else if (service == Service::hid && !tipc && command == 121) {
        output = input_.joy_hold_type();
        output_size = sizeof(output);
        result = 0;
    } else if (service == Service::hid && !tipc && command == 124 && send_pid && args + 2 <= end) {
        // SetNpadJoyAssignmentModeDual. Each host slot already represents a
        // complete controller, so a valid request needs no reassignment.
        const auto id = m[args];
        result = (id < 8 || id == 0x20) ? 0 : 0x58aca;
    } else if (service == Service::hid && !tipc && (command == 126 || command == 127) && send_pid && args + 2 <= end) {
        // Start/StopLrAssignmentMode. Host devices already report complete
        // gamepads, and the title still receives their L and R inputs.
        result = 0;
    } else if (service == Service::hid && !tipc && command == 130 && send_pid && args + 4 <= end) {
        result = input_.swap_assignments(m[args], m[args + 1]) ? 0 : 0x58aca;
    } else if (service == Service::hid && !tipc && command == 203) {
        result = open_object(Service::vibration_list);
    } else if (service == Service::vibration_list && !tipc && command == 0 && args < end) {
        // The SDK can register handles for controller styles and player slots
        // that are currently disconnected.
        try {
            vibration_handles_.insert(m[args]);
            result = 0;
        } catch (const std::bad_alloc &) {
            result = no_sessions;
        }
    } else if (service == Service::hid && !tipc && (command == 200 || command == 202 || command == 211 || command == 220) &&
               args < end) {
        const auto handle = m[args];
        const auto id = (handle >> 8) & 0xff;
        const auto side = (handle >> 16) & 1;
        const bool connected = input_.has_vibration(id);
        if (command == 200) {
            output = connected ? 1 + (uint64_t(1 + side) << 32) : 0; // type, actuator position.
            output_size = sizeof(output);
        } else if (command == 202) {
            vibration_reply = input_.vibration(id, side);
            output_data = &vibration_reply;
            output_size = sizeof(vibration_reply);
        } else {
            output = connected;
            output_size = 1;
        }
        result = 0;
    } else if (service == Service::hid && !tipc && command == 201 && args + 5 <= end) {
        const auto handle = m[args];
        const auto id = (handle >> 8) & 0xff;
        if (vibration_handles_.contains(handle)) {
            std::memcpy(vibration_reply.data(), &m[args + 1], sizeof(vibration_reply));
            input_.vibrate(id, (handle >> 16) & 1, vibration_reply);
        }
        result = 0;
    } else if (service == Service::hid && !tipc && command == 204 && args < end) {
        input_.permit_vibration((m[args] & 0xff) != 0);
        result = 0;
    } else if (service == Service::hid && !tipc && command == 205) {
        output = input_.vibration_permitted();
        output_size = 1;
        result = 0;
    } else if (service == Service::hid && command == 206 && input_pointer_pair && args + 2 <= end) {
        const auto [handles, handles_size] = pointer_buffer(descriptor);
        const auto [values, values_size] = pointer_buffer(descriptor + 2);
        constexpr auto handle_bytes = sizeof(uint32_t), value_bytes = sizeof(HidInput::Vibration);
        const auto count = handles_size / handle_bytes;
        if (handles_size % handle_bytes || values_size != count * value_bytes ||
            (count && (!memory.readable(memory.context, handles, handles_size) ||
                       !memory.readable(memory.context, values, values_size)))) {
            result = 0xcc01;
        } else {
            for (uint64_t i = 0; i < count; ++i) {
                uint32_t device;
                HidInput::Vibration value;
                std::memcpy(&device, reinterpret_cast<const void *>(handles + i * handle_bytes), handle_bytes);
                if (!vibration_handles_.contains(device)) continue;
                std::memcpy(&value, reinterpret_cast<const void *>(values + i * value_bytes), value_bytes);
                input_.vibrate((device >> 8) & 0xff, (device >> 16) & 1, value);
            }
            result = 0;
        }
    } else if (service == Service::audio_renderer_manager && !tipc && (command == 2 || command == 4) && args + 2 <= end) {
        result = open_object(Service::audio_device);
    } else if (service == Service::audio_device && !tipc) {
        switch (command) {
        case 1: case 2: case 7: case 8: {
            if ((!input_path && !input_buffer) || !buffer_size || buffer_size > 0x100 ||
                !memory.readable(memory.context, buffer_address, buffer_size)) {
                result = 0xcc01;
                break;
            }
            if (command == 1 || command == 7) {
                if (args >= end) break;
                audio_volume_ = m[args];
            } else {
                output = audio_volume_;
                output_size = sizeof(uint32_t);
            }
            result = 0;
            break;
        }
        case 0: case 3: case 6: case 10: case 13: case 14: {
            constexpr char speaker[] = "AudioBuiltInSpeakerOutput";
            if (!output_buffer || buffer_size < 0x100 || !memory.writable(memory.context, buffer_address, 0x100)) {
                result = 0xcc01;
                break;
            }
            auto *name = reinterpret_cast<char *>(buffer_address);
            std::memset(name, 0, 0x100);
            std::memcpy(name, speaker, sizeof(speaker));
            if (command == 0 || command == 6 || command == 14) {
                output = 1;
                output_size = sizeof(uint32_t);
            }
            result = 0;
            break;
        }
        case 4: case 11: case 12:
            copied = copy_applet_event(4); // The attached desktop output is stable for this session.
            result = copied ? 0 : no_sessions;
            break;
        case 5:
            output = 2;
            output_size = sizeof(uint32_t);
            result = 0;
            break;
        case 21:
            output_size = sizeof(uint8_t);
            result = 0;
            break;
        }
    } else if (service == Service::application_functions && !tipc && command == 27 &&
               args + 6 <= end && m[args] <= UINT16_MAX && !cache_prefix_.empty()) {
        // EnsureCacheStorage. Each index owns its own filesystem and journal.
        const auto index = static_cast<uint16_t>(m[args]);
        try {
            if (const auto it = caches_.find(index); it != caches_.end()) result = it->second->ensure();
            else {
                auto cache = std::make_unique<SaveTransaction>(cache_prefix_ + std::to_wstring(index));
                result = cache->ensure();
                if (!result) caches_.emplace(index, std::move(cache));
            }
            output_data = cache_result.data();
            output_size = sizeof(cache_result);
        } catch (const std::bad_alloc &) { result = no_sessions; }
    } else if (service == Service::file_system && !tipc && command == 62 && initialized) {
        result = open_object(Service::cache_reader);
    } else if (service == Service::cache_reader && !tipc && command == 0 && output_buffer) {
        // SaveDataInfo records. The reader cursor is the next possible index.
        constexpr size_t stride = 0x60;
        if (!memory.writable(memory.context, buffer_address, buffer_size)) result = 0xcc01;
        else {
            for (const auto &[index, cache] : caches_) {
                if (index < save_file->mode || output >= buffer_size / stride) continue;
                auto *record = reinterpret_cast<uint8_t *>(buffer_address + output * stride);
                std::memset(record, 0, stride);
                record[8] = 1;
                record[9] = 5;
                std::memcpy(record + 0x38, &index, sizeof(index));
                save_file->mode = uint32_t(index) + 1;
                ++output;
            }
            output_size = sizeof(output);
            result = 0;
        }
    } else if (service == Service::file_system && !tipc && (command == 51 || command == 53) &&
               initialized && args + 11 <= end) {
        const auto space = m[args] & 0xff;
        const auto type = m[args + 10] & 0xff;
        if (trace) std::fprintf(stderr, " [save space %u type %u]", space, type);
        const bool account = type == 1 && std::memcmp(local_user.data(), &m[args + 4], sizeof(local_user)) == 0;
        auto *save = account ? account_save_.get() : device_save_.get();
        if (space == 1 && type == 5 && command == 51) {
            const auto cache = caches_.find(static_cast<uint16_t>(m[args + 10] >> 16));
            result = 0x202;
            if (cache != caches_.end()) {
                try {
                    result = cache->second->mount();
                    if (!result) result = open_object(Service::cache_storage);
                    if (!result) {
                        auto &file = domain ? session->domain->files[child - 1] : find(moved)->file;
                        file.transaction = cache->second.get();
                    }
                } catch (const std::bad_alloc &) { result = no_sessions; }
            }
        } else if (space == 1 && (account || type == 3) && save) {
            try {
                result = save->mount();
                if (!result) {
                    auto target = account ? Service::account_save : Service::device_save;
                    if (command == 53) target = account ? Service::account_save_readonly : Service::device_save_readonly;
                    result = open_object(target);
                }
            } catch (const std::bad_alloc &) { result = no_sessions; }
        } else result = 0x202;
    } else if (transaction && !tipc && command == 10 && !read_only_save) {
        try { result = transaction->commit(); }
        catch (const std::bad_alloc &) { result = no_sessions; }
    } else if (transaction && input_path) {
        std::string_view path;
        result = guest_path(descriptor, path);
        if (!result) {
            try {
                const auto &root = transaction->work;
                std::wstring file;
                DWORD attributes;
                result = save_path(root, path, file, attributes);
                if (!result) {
                    result = unsupported;
                    if (command == 7) {
                        if (attributes == INVALID_FILE_ATTRIBUTES) result = 0x202;
                        else {
                            output = attributes & FILE_ATTRIBUTE_DIRECTORY ? 0 : 1;
                            output_size = sizeof(uint32_t);
                            result = 0;
                        }
                    } else if (command == 8 && args < end) {
                        const auto mode = m[args];
                        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY))
                            result = 0x202;
                        else if ((mode & 3) && !(mode & ~7u) && (!read_only_save || mode == 1)) {
                            const DWORD access = (mode & 1 ? GENERIC_READ : 0) |
                                                 (mode & 2 ? GENERIC_WRITE | FILE_READ_ATTRIBUTES : 0);
                            const auto native = CreateFileW(file.c_str(), access, FILE_SHARE_READ, nullptr,
                                                            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT |
                                                            (mode & 2 ? FILE_FLAG_WRITE_THROUGH : 0), nullptr);
                            if (native == INVALID_HANDLE_VALUE) result = save_error(GetLastError());
                            else if (GetFileType(native) != FILE_TYPE_DISK) {
                                CloseHandle(native);
                                result = 0x2ee02;
                            } else {
                                result = open_object(Service::save_file);
                                if (result) CloseHandle(native);
                                else {
                                    auto &opened = domain ? session->domain->files[child - 1] : find(moved)->file;
                                    opened = {native, mode, transaction};
                                    if (account_save && (mode & 1))
                                        opened.recovered_date = save_calendar().recover(native, path);
                                }
                            }
                        }
                    } else if (command == 9 && args < end) { // OpenDirectory
                        const auto mode = m[args];
                        constexpr auto types = SaveDirectory::directories | SaveDirectory::files;
                        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
                            result = 0x202;
                        else if (!(mode & types) || (mode & ~(types | SaveDirectory::omit_size)))
                            result = 0xca01;
                        else {
                            auto directory = std::make_shared<SaveDirectory>();
                            result = directory->open(file, mode);
                            if (!result) result = open_object(Service::save_directory);
                            if (!result) {
                                if (domain) session->domain->directories[child - 1] = std::move(directory);
                                else find(moved)->directory = std::move(directory);
                            }
                        }
                    } else if (command == 0 && args + 4 <= end && !read_only_save) {
                        LARGE_INTEGER size{};
                        std::memcpy(&size, &m[args + 2], sizeof(size));
                        if (attributes != INVALID_FILE_ATTRIBUTES) result = 0x402;
                        else if (size.QuadPart < 0 || m[args] != 0) result = 0xca01;
                        else {
                            const auto native = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                                            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH, nullptr);
                            if (native == INVALID_HANDLE_VALUE) result = save_error(GetLastError());
                            else {
                                result = GetFileType(native) == FILE_TYPE_DISK &&
                                         SetFilePointerEx(native, size, nullptr, FILE_BEGIN) && SetEndOfFile(native)
                                             ? 0 : save_error(GetLastError());
                                CloseHandle(native);
                                // Roll back only a file this command created itself.
                                if (result && !DeleteFileW(file.c_str())) transaction->write_error = result;
                            }
                        }
                    } else if (command == 2 && !read_only_save) {
                        result = CreateDirectoryW(file.c_str(), nullptr) ? 0 : save_error(GetLastError());
                    } else if (command == 1 && !read_only_save) { // DeleteFile
                        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY))
                            result = 0x202;
                        else result = DeleteFileW(file.c_str()) ? 0 : save_error(GetLastError());
                    } else if ((command == 3 || command == 4) && !read_only_save) {
                        if (file == root) result = 0x2ee02;
                        else if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
                            result = 0x202;
                        else if (command == 3) result = RemoveDirectoryW(file.c_str()) ? 0 : save_error(GetLastError());
                        else {
                            result = remove_save_directory(file, DirectoryRemoval::tree);
                            if (result) transaction->write_error = result;
                        }
                    } else if ((command == 5 || command == 6) && input_pointer_pair && !read_only_save) {
                        std::string_view destination_path;
                        result = guest_path(descriptor + 2, destination_path);
                        if (!result) {
                            std::wstring destination;
                            DWORD destination_attributes;
                            result = save_path(root, destination_path, destination, destination_attributes);
                            if (!result) {
                                const bool directory = attributes & FILE_ATTRIBUTE_DIRECTORY;
                                if (file == root || destination == root) result = 0x2ee02;
                                else if (attributes == INVALID_FILE_ATTRIBUTES || directory != (command == 6))
                                    result = 0x202;
                                else if (destination_attributes != INVALID_FILE_ATTRIBUTES) result = 0x402;
                                else result = MoveFileExW(file.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH)
                                    ? 0 : save_error(GetLastError());
                            }
                        }
                    } else if (command == 11 || command == 12) {
                        ULARGE_INTEGER free_bytes{}, total_bytes{};
                        if (GetDiskFreeSpaceExW(root.c_str(), &free_bytes, &total_bytes, nullptr)) {
                            output = command == 11 ? free_bytes.QuadPart : total_bytes.QuadPart;
                            output_size = sizeof(output);
                            result = 0;
                        } else result = save_error(GetLastError());
                    } else if (command == 13 && !read_only_save) {
                        result = remove_save_directory(file, DirectoryRemoval::contents);
                        if (result && attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY))
                            transaction->write_error = result;
                    }
                }
            } catch (const std::bad_alloc &) { result = no_sessions; }
        }
    } else if (service == Service::save_directory && *save_directory && !tipc) {
        auto &directory = **save_directory;
        if (command == 0 && output_buffer) { // Read
            const auto count = std::min<uint64_t>(buffer_size / sizeof(SaveDirectory::Entry),
                                                  directory.entries.size() - directory.position);
            const auto bytes = count * sizeof(SaveDirectory::Entry);
            if (buffer_size % sizeof(SaveDirectory::Entry)) result = 0xca01;
            else if (bytes && !memory.writable(memory.context, buffer_address, bytes)) result = 0xcc01;
            else {
                if (bytes) std::memcpy(reinterpret_cast<void *>(buffer_address),
                                       directory.entries.data() + directory.position, bytes);
                directory.position += count;
                output = count;
                output_size = sizeof(output);
                result = 0;
            }
        } else if (command == 1) { // GetEntryCount keeps the read position.
            output = directory.entries.size();
            output_size = sizeof(output);
            result = 0;
        }
    } else if (service == Service::save_file && save_file->handle && !tipc) {
        const auto native = static_cast<HANDLE>(save_file->handle);
        LARGE_INTEGER file_size{};
        if (command == 4) {
            if (GetFileSizeEx(native, &file_size)) {
                output = file_size.QuadPart;
                output_size = sizeof(output);
                result = 0;
            } else result = save_error(GetLastError());
        } else if (command == 2) {
            result = !(save_file->mode & 2) || FlushFileBuffers(native) ? 0 : save_error(GetLastError());
            if (result) save_file->transaction->write_error = result;
        } else if (command == 3 && args + 2 <= end && (save_file->mode & 2)) {
            LARGE_INTEGER size;
            std::memcpy(&size, &m[args], sizeof(size));
            if (size.QuadPart < 0) result = 0xca01;
            else {
                result = SetFilePointerEx(native, size, nullptr, FILE_BEGIN) && SetEndOfFile(native)
                    ? 0 : save_error(GetLastError());
                if (result) save_file->transaction->write_error = result;
            }
        } else if (args + 6 <= end && ((command == 0 && output_buffer && (save_file->mode & 1)) ||
                                      (command == 1 && input_buffer && (save_file->mode & 2)))) {
            LARGE_INTEGER offset;
            uint64_t size;
            std::memcpy(&offset, &m[args + 2], sizeof(offset));
            std::memcpy(&size, &m[args + 4], sizeof(size));
            const bool read = command == 0;
            if (offset.QuadPart < 0 || size > buffer_size || size > MAXDWORD || size > uint64_t(INT64_MAX - offset.QuadPart))
                result = 0xca01;
            else if (size && !(read ? memory.writable : memory.readable)(memory.context, buffer_address, size))
                result = 0xcc01;
            else if (!read && !(save_file->mode & 4) &&
                     (!GetFileSizeEx(native, &file_size) || uint64_t(offset.QuadPart) + size > uint64_t(file_size.QuadPart)))
                result = 0x307202;
            else if (!SetFilePointerEx(native, offset, nullptr, FILE_BEGIN)) result = save_error(GetLastError());
            else {
                DWORD transferred = 0;
                bool ok = !size || (read ? ReadFile(native, reinterpret_cast<void *>(buffer_address), static_cast<DWORD>(size), &transferred, nullptr)
                                         : WriteFile(native, reinterpret_cast<const void *>(buffer_address), static_cast<DWORD>(size), &transferred, nullptr));
                if (ok && !read && (m[args] & 1)) ok = FlushFileBuffers(native);
                result = ok ? 0 : save_error(GetLastError());
                if (ok && !read && transferred != size) result = 0x2ee02;
                if (result && !read) save_file->transaction->write_error = result;
                if (!read && transferred) save_file->recovered_date = {};
                if (ok && read) {
                    if (save_file->recovered_date[0])
                        save_calendar().overlay(reinterpret_cast<uint8_t *>(buffer_address), offset.QuadPart,
                                                transferred, save_file->recovered_date);
                    output = transferred;
                    output_size = sizeof(output);
                }
            }
        }
    } else if (service == Service::romfs_storage && storage && !tipc && command == 4) {
        output = storage->size;
        output_size = sizeof(output);
        result = 0;
    } else if (service == Service::romfs_storage && storage && command == 0 && output_buffer && args + 4 <= end) {
        uint64_t offset, size;
        std::memcpy(&offset, &m[args], sizeof(offset));
        std::memcpy(&size, &m[args + 2], sizeof(size));
        if (offset > storage->size || size > storage->size - offset || size > buffer_size) result = 0xca01;
        else if (size && !memory.writable(memory.context, buffer_address, size)) result = 0xcc01;
        else {
            if (size) storage->read(offset, {reinterpret_cast<std::byte *>(buffer_address), static_cast<size_t>(size)});
            result = 0;
        }
    } else if (service == Service::applet_manager && !tipc && command == 0 && current_process && args + 2 <= end) {
        result = open_object(Service::application_proxy);
    } else if (service == Service::application_proxy && !tipc) {
        // IApplicationProxy's interfaces have independent object lifetimes.
        switch (command) {
        case 0: result = open_object(Service::common_state_getter); break;
        case 1: result = open_object(Service::self_controller); break;
        case 2: result = open_object(Service::window_controller); break;
        case 3: result = open_object(Service::audio_controller); break;
        case 4: result = open_object(Service::display_controller); break;
        case 11: result = open_object(Service::library_applet_creator); break;
        case 20: result = open_object(Service::application_functions); break;
        case 1000: result = open_object(Service::applet_debug); break;
        }
    } else if (service == Service::add_on_content && !tipc) {
        if (command == 2 && send_pid && args + 2 <= end) {
            output = addons_.size();
            output_size = sizeof(uint32_t);
            result = 0;
        } else if (command == 3 && send_pid && output_buffer && args + 4 <= end) {
            const auto first = std::min<size_t>(m[args], addons_.size());
            const auto count = std::min<size_t>(m[args + 1], addons_.size() - first);
            const auto bytes = count * sizeof(uint32_t);
            if (bytes > buffer_size || (bytes && !memory.writable(memory.context, buffer_address, bytes))) result = 0xcc01;
            else {
                auto addon = std::next(addons_.begin(), first);
                for (size_t i = 0; i < count; ++i, ++addon) {
                    const auto index = static_cast<uint32_t>(addon->first - addon_base_);
                    std::memcpy(reinterpret_cast<void *>(buffer_address + i * sizeof(index)), &index, sizeof(index));
                }
                output = count;
                output_size = sizeof(uint32_t);
                result = 0;
            }
        } else if (command == 5 && send_pid && args + 2 <= end) {
            output = addon_base_;
            output_size = sizeof(output);
            result = 0;
        } else if (command == 8 || command == 10) {
            copied = copy_applet_event(6); // The launch's add-on list is fixed.
            result = copied ? 0 : no_sessions;
        } else if ((command == 7 || command == 11 || command == 12) && send_pid && args + 4 <= end) {
            result = addons_.contains(addon_base_ + m[args]) ? 0 : 0x202;
        } else if (command == 50 && send_pid && args + 2 <= end) {
            result = 0;
        }
    } else if (service == Service::account_service && !tipc) {
        if ((command == 100 || command == 140 || command == 160) && send_pid && args + 2 <= end) {
            initialized = true; // InitializeApplicationInfo
            result = 0;
        } else if (command == 0) {
            output = 1; // GetUserCount
            output_size = sizeof(uint32_t);
            result = 0;
        } else if (command == 150) {
            output_size = sizeof(uint8_t); // The local applet imposes no user-switch lock.
            result = 0;
        } else if (command == 101 && args + 4 <= end && initialized) {
            if (std::memcmp(local_user.data(), &m[args], sizeof(local_user)) == 0)
                result = open_object(Service::account_manager);
            else result = 0xd07c; // User not found.
        } else if (command == 4 || (command == 51 && args < end && !(m[args] & 1))) {
            output_data = local_user.data(); // GetLastOpenedUser or TrySelectUserWithoutInteraction.
            output_size = sizeof(local_user);
            result = 0;
        } else if (command == 1 && args + 4 <= end) {
            output = std::memcmp(local_user.data(), &m[args], sizeof(local_user)) == 0;
            output_size = sizeof(uint8_t);
            result = 0;
        }
    } else if (service == Service::account_manager && !tipc && command == 0) {
        output_size = sizeof(uint8_t); // The local user is unlinked from network services.
        result = 0;
    } else if (service == Service::application_functions && !tipc && command == 1 && args < end) {
        if (m[args] == 2 && preselected_user_pending_) {
            result = open_object(Service::launch_parameter);
            if (!result) preselected_user_pending_ = false;
        } else result = 0x480; // No data in this launch-parameter channel.
    } else if (service == Service::launch_parameter && !tipc && command == 0) {
        result = open_object(Service::launch_parameter_accessor);
    } else if (service == Service::launch_parameter_accessor && !tipc && command == 0) {
        output = sizeof(launch_user);
        output_size = sizeof(output);
        result = 0;
    } else if (service == Service::launch_parameter_accessor && command == 11 && output_buffer && args + 2 <= end) {
        uint64_t offset;
        std::memcpy(&offset, &m[args], sizeof(offset));
        if (offset > sizeof(launch_user) || buffer_size > sizeof(launch_user) - offset) result = 0x3ee80;
        else if (buffer_size && !memory.writable(memory.context, buffer_address, buffer_size)) result = 0xcc01;
        else {
            if (buffer_size) std::memcpy(reinterpret_cast<void *>(buffer_address),
                                          reinterpret_cast<const std::byte *>(&launch_user) + offset, buffer_size);
            result = 0;
        }
    } else if (service == Service::application_functions && !tipc && command == 20 && args + 4 <= end) {
        // EnsureSaveData returns the space still needed after provisioning.
        const std::array<uint32_t, 4> device_user{};
        const bool account = std::memcmp(local_user.data(), &m[args], sizeof(local_user)) == 0;
        const bool device = std::memcmp(device_user.data(), &m[args], sizeof(device_user)) == 0;
        auto *save = account ? account_save_.get() : device_save_.get();
        result = 0x202;
        if ((account || device) && save) {
            try { result = save->ensure(); }
            catch (const std::bad_alloc &) { result = no_sessions; }
            if (!result) output_size = sizeof(uint64_t);
        }
    } else if (service == Service::application_functions && !tipc && command == 21) {
        output = language_; // GetDesiredLanguage
        output_size = sizeof(output);
        result = 0;
    } else if (service == Service::application_functions && !tipc && command == 22 && args < end) {
        termination_result_ = m[args]; // SetTerminateResult
        result = 0;
    } else if (service == Service::application_functions && !tipc && command == 23) {
        output_data = display_version_.data();
        output_size = display_version_.size();
        result = 0;
    } else if (service == Service::application_functions && !tipc && command == 40) {
        application_running_ = true; // NotifyRunning
        output_size = sizeof(uint8_t);
        output = application_running_;
        result = 0;
    } else if (service == Service::application_functions && !tipc && command == 123) {
        // GetPreviousProgramIndex returns -1 for a direct launch from HOME.
        output = UINT32_MAX;
        output_size = sizeof(uint32_t);
        result = 0;
    } else if (service == Service::application_functions && !tipc && command == 130) {
        // SDK 21's SetupGpuErrorHandler obtains this event during applet startup.
        copied = copy_applet_event(3);
        result = copied ? 0 : no_sessions;
    } else if (service == Service::application_functions && !tipc && command == 210) {
        // SDK 21 uses this event to refresh the cached initial operation mode.
        copied = copy_applet_event(5);
        result = copied ? 0 : no_sessions;
    } else if (service == Service::window_controller && !tipc && command == 1) {
        output = GetCurrentProcessId(); // Applet resource user ID for the sole application.
        output_size = sizeof(output);
        result = 0;
    } else if (service == Service::window_controller && !tipc && command == 10) {
        result = 0; // The sole application owns the foreground.
    } else if (service == Service::common_state_getter && !tipc && (command == 5 || command == 6 || command == 9)) {
        output = command == 9 ? 1 : docked_; // Focus, operation mode, or performance mode.
        output_size = sizeof(uint8_t);
        result = 0;
    } else if (service == Service::common_state_getter && !tipc && command == 66 && args < end && m[args] <= 1) {
        // SetCpuBoostMode. Windows manages the host CPU and GPU clocks.
        result = 0;
    } else if (service == Service::common_state_getter && !tipc && command == 0) {
        copied = copy_applet_event(0);
        result = copied ? 0 : no_sessions;
    } else if (service == Service::common_state_getter && !tipc && command == 1) {
        if (foreground_message_pending_) {
            foreground_message_pending_ = false;
            if (applet_events_[0]) ResetEvent(applet_events_[0]);
            output = 15; // FocusStateChanged: the standalone application begins in the foreground.
            output_size = sizeof(uint32_t);
            result = 0;
        } else result = 0x680; // No messages in the applet queue.
    } else if (service == Service::self_controller && !tipc && command == 1) {
        if (exit_locks_ != UINT32_MAX) {
            ++exit_locks_;
            result = 0;
        }
    } else if (service == Service::self_controller && !tipc && command == 2) {
        if (exit_locks_) --exit_locks_;
        result = 0;
    } else if (service == Service::self_controller && !tipc && (command == 11 || command == 12 || command == 14) && args < end) {
        const uint8_t bit = command == 11 ? 1 : command == 12 ? 2 : 4;
        applet_notifications_ = static_cast<uint8_t>((applet_notifications_ & ~bit) | ((m[args] & 1) ? bit : 0));
        result = 0;
    } else if (service == Service::self_controller && !tipc && command == 13 && args < end) {
        focus_policy_ = m[args] & 0xffffff;
        result = 0;
    } else if (service == Service::self_controller && !tipc && command == 16 && args < end) {
        suspend_out_of_focus_ = m[args] & 1;
        result = 0;
    } else if (service == Service::self_controller && !tipc && command == 62 && args < end && m[args] <= 2) {
        // Keep the applet's idle policy setting separate from Windows power management.
        idle_time_detection_extension_ = m[args];
        result = 0;
    } else if (service == Service::self_controller && !tipc && command == 63) {
        output = idle_time_detection_extension_;
        output_size = sizeof(idle_time_detection_extension_);
        result = 0;
    } else if (service == Service::self_controller && !tipc && (command == 9 || command == 91)) {
        copied = copy_applet_event(command == 91 ? 1 : 2);
        result = copied ? 0 : no_sessions;
    } else if (service == Service::self_controller && !tipc && command == 90) {
        output_size = sizeof(uint64_t); // The standalone process has accumulated no applet suspend time.
        result = 0;
    } else if (service == Service::common_state_getter && !tipc && command == 900 && args < end) {
        exit_to_library_applet_ = m[args] & 1;
        result = 0;
    } else if (service == Service::random && command == 0 && output_buffer) {
        if (!buffer_size) result = 0;
        else if (buffer_size > UINT32_MAX || !memory.writable(memory.context, buffer_address, buffer_size)) result = 0xcc01;
        else if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(buffer_address), static_cast<ULONG>(buffer_size),
                                 BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0) result = 0;
    }

    if (trace) std::fprintf(stderr, " [service result %#x]", result);
    else if (std::getenv("DM_HORIZON_IPC_TRACE") &&
             service != Service::romfs_storage && service != Service::logger)
        std::fprintf(stderr, "[horizon] IPC service %u command %u result %#x\n",
                     static_cast<unsigned>(service), command, result);
    else if (result == unsupported && std::getenv("DM_HORIZON_WATCH"))
        std::fprintf(stderr, "[horizon] Unsupported IPC service %u command %u\n",
                     static_cast<unsigned>(service), command);
    std::ranges::fill(m, 0);
    const bool has_handle = moved || copied;
    if (has_handle) {
        m[2] = moved ? 1u << 5 : 1u << 1;
        m[3] = moved ? moved : copied;
    }
    const size_t data_start = has_handle ? 4 : 2;
    if (tipc) {
        m[1] = (has_handle ? special : 0) | 1u;
        m[data_start] = result;
    } else {
        const size_t output_words = (output_size + 3) / 4;
        const size_t head = domain ? 8 : 4;
        if (domain) m[4] = child ? 1 : 0;
        const size_t raw_words = head + 4 + output_words + (child ? 1 : 0);
        m[1] = (has_handle ? special : 0) | static_cast<uint32_t>(raw_words);
        m[head] = sfco;
        m[head + 1] = version;
        m[head + 2] = result;
        m[head + 3] = token;
        if (output_size) std::memcpy(&m[head + 4], output_data, output_size);
        if (child) m[head + 4 + output_words] = child;
    }
    return 0;
}
