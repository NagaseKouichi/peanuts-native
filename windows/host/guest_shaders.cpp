#include "guest_shaders.h"
#include "horizon.h"
#include "nvn_shader_control.h"

#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace {

std::string shader_digest(std::span<const std::byte> bytes)
{
    struct Algorithm {
        BCRYPT_ALG_HANDLE handle = nullptr;
        ~Algorithm() { if (handle) BCryptCloseAlgorithmProvider(handle, 0); }
    } algorithm;
    std::array<UCHAR, 32> digest{};
    if (BCryptOpenAlgorithmProvider(&algorithm.handle, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
        BCryptHash(algorithm.handle, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<std::byte *>(bytes.data())),
                   static_cast<ULONG>(bytes.size()), digest.data(), static_cast<ULONG>(digest.size())) < 0)
        throw std::runtime_error("Cannot calculate shader SHA-256");
    constexpr char hex[] = "0123456789abcdef";
    std::string text(digest.size() * 2, '0');
    for (size_t i = 0; i < digest.size(); ++i) {
        text[2 * i] = hex[digest[i] >> 4];
        text[2 * i + 1] = hex[digest[i] & 15];
    }
    return text;
}

std::string shader_key(const NVNshaderData &shader)
{
    const auto address = reinterpret_cast<uint64_t>(shader.control);
    if (!windows_guest_readable(address, 8)) throw std::runtime_error("Unreadable NVN shader control header");
    const auto *control = static_cast<const uint8_t *>(shader.control);
    const bool nvn2 = nvn2_ctl(control);
    if (!windows_guest_readable(address, nvn2 ? NVN2_KEY_CTL : 0x708))
        throw std::runtime_error("Unreadable NVN shader control lengths");
    uint32_t control_bytes = 0, code_bytes = 0;
    nvn_shader_control_lengths(control, &control_bytes, &code_bytes);
    if (!code_bytes || code_bytes >= (1u << 24) || !windows_guest_readable(shader.data, code_bytes) ||
        !windows_guest_readable(address, control_bytes))
        throw std::runtime_error("Unreadable NVN shader code or control data");
    std::vector<std::byte> bytes(control_bytes + code_bytes);
    std::memcpy(bytes.data(), control, control_bytes);
    if (nvn2) std::memset(bytes.data() + 0x30, 0, 4);
    std::memcpy(bytes.data() + control_bytes, reinterpret_cast<const void *>(shader.data), code_bytes);
    return shader_digest(bytes).substr(0, 16);
}

void read_at(std::ifstream &file, uint64_t size, uint64_t offset, std::span<std::byte> bytes)
{
    if (offset > size || bytes.size() > size - offset ||
        !file.seekg(offset) || !file.read(reinterpret_cast<char *>(bytes.data()), bytes.size()))
        throw std::runtime_error("Invalid shader binding metadata range");
}

void load_bindings(const std::filesystem::path &path, uint64_t key, GuestDxil &shader)
{
    const auto size = std::filesystem::file_size(path);
    std::ifstream file(path, std::ios::binary);
    dmsh_vk_header header{};
    read_at(file, size, 0, std::as_writable_bytes(std::span(&header, 1)));
    if (header.magic != DMSH_VK_LIB_MAGIC || header.version != DMSH_VK_LIB_VERSION ||
        header.entry_off > size || uint64_t(header.entry_count) * sizeof(dmsh_vk_entry) > size - header.entry_off ||
        header.bind_off > size || uint64_t(header.bind_count) * sizeof(dmsh_vk_bind) > size - header.bind_off ||
        header.blob_off > size || header.blob_size > size - header.blob_off)
        throw std::runtime_error("Invalid shader binding metadata header");
    // The offline shader library keeps the NVN slot mappings and embedded C1
    // constants. Rendering does not consume the library's SPIR-V modules.
    uint32_t first = 0, last = header.entry_count;
    while (first < last) {
        const auto index = first + (last - first) / 2;
        dmsh_vk_entry entry{};
        read_at(file, size, header.entry_off + uint64_t(index) * sizeof(entry),
                std::as_writable_bytes(std::span(&entry, 1)));
        if (entry.key < key) first = index + 1;
        else if (entry.key > key) last = index;
        else {
            const uint64_t constants_at = uint64_t(entry.c1_off_hi) << 32 | entry.c1_off;
            if (entry.bind > header.bind_count || entry.bind_count > header.bind_count - entry.bind ||
                constants_at > header.blob_size || entry.c1_len > header.blob_size - constants_at ||
                entry.c1_len > 65536)
                throw std::runtime_error("Invalid shader binding metadata entry");
            shader.vertex_inputs = entry.vin_mask;
            shader.bindings.resize(entry.bind_count);
            shader.constants.resize(entry.c1_len);
            if (!shader.bindings.empty())
                read_at(file, size, header.bind_off + uint64_t(entry.bind) * sizeof(dmsh_vk_bind),
                        std::as_writable_bytes(std::span(shader.bindings)));
            if (!shader.constants.empty()) read_at(file, size, header.blob_off + constants_at, shader.constants);
            return;
        }
    }
    throw std::runtime_error("NVN shader key is absent from the binding metadata");
}

} // namespace

const GuestDxil &GuestShaders::load(const NVNshaderData &shader)
{
    const auto key = shader_key(shader);
    if (auto found = shaders_.find(key); found != shaders_.end()) return found->second;
    const auto *directory = _wgetenv(L"DM_HORIZON_DXIL");
    if (!directory || !*directory) throw std::runtime_error("Set DM_HORIZON_DXIL to the converted DXIL library directory");
    const auto root = std::filesystem::path(directory);
    std::ifstream manifest(root / "dxil.tsv");
    if (!manifest) throw std::runtime_error("Cannot open dxil.tsv");
    const auto filename = key + ".dxil";
    const auto lower_left = key + ".lower-left.dxil";
    GuestDxil result{};
    for (std::string line; std::getline(manifest, line);) {
        std::istringstream tokens(line);
        std::string name, stage, source_hash, dxil_hash;
        if (!(tokens >> name >> stage >> source_hash >> dxil_hash) || (name != filename && name != lower_left)) continue;
        const auto path = root / name;
        const auto size = std::filesystem::file_size(path);
        if (size < 4 || size > 16u * 1024 * 1024) throw std::runtime_error("Invalid DXIL size for " + key);
        if (name == filename) result.stage = stage;
        else if (stage != "vs") throw std::runtime_error("Invalid lower-left DXIL shader stage");
        auto &code = name == filename ? result.code : result.lower_left_code;
        code.resize(size);
        std::ifstream input(path, std::ios::binary);
        if (!input.read(reinterpret_cast<char *>(code.data()), code.size()) ||
            std::memcmp(code.data(), "DXBC", 4) || shader_digest(code) != dxil_hash)
            throw std::runtime_error("DXIL library integrity check failed for " + name);
    }
    if (result.code.empty()) throw std::runtime_error("NVN shader key " + key + " is absent from dxil.tsv");
    if (const auto *metadata = _wgetenv(L"DM_HORIZON_SHADER_INFO"); metadata && *metadata)
        load_bindings(std::filesystem::path(metadata), std::stoull(key, nullptr, 16), result);
    if (shaders_.size() < 8) {
        std::printf("[nvn] Matched guest shader %s to DXIL (%s)\n", key.c_str(), result.stage.c_str());
        std::fflush(stdout);
    }
    return shaders_.try_emplace(key, std::move(result)).first->second;
}
