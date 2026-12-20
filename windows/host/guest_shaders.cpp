#include "guest_shaders.h"
#include "horizon.h"
#include "nvn_shader_control.h"

#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <charconv>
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
        Algorithm()
        {
            if (BCryptOpenAlgorithmProvider(&handle, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
                throw std::runtime_error("Cannot open SHA-256 provider");
        }
        ~Algorithm() { BCryptCloseAlgorithmProvider(handle, 0); }
    };
    static const Algorithm algorithm;
    std::array<UCHAR, 32> digest{};
    if (BCryptHash(algorithm.handle, nullptr, 0,
                   reinterpret_cast<PUCHAR>(const_cast<std::byte *>(bytes.data())),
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

struct ShaderInput {
    std::span<const std::byte> control, code;
    bool nvn2;

    std::vector<std::byte> canonical_bytes() const
    {
        std::vector<std::byte> bytes(control.size() + code.size());
        std::memcpy(bytes.data(), control.data(), control.size());
        if (nvn2) std::memset(bytes.data() + 0x30, 0, 4);
        std::memcpy(bytes.data() + control.size(), code.data(), code.size());
        return bytes;
    }

    bool matches(std::span<const std::byte> bytes, size_t control_size) const
    {
        if (control_size != control.size() || bytes.size() != control.size() + code.size())
            return false;
        const bool same_control = nvn2 ?
            std::memcmp(bytes.data(), control.data(), 0x30) == 0 &&
                std::memcmp(bytes.data() + 0x34, control.data() + 0x34, control.size() - 0x34) == 0 :
            std::memcmp(bytes.data(), control.data(), control.size()) == 0;
        return same_control && std::memcmp(bytes.data() + control.size(), code.data(), code.size()) == 0;
    }
};

ShaderInput shader_input(const NVNshaderData &shader)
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
    return {{reinterpret_cast<const std::byte *>(control), control_bytes},
            {reinterpret_cast<const std::byte *>(shader.data), code_bytes}, nvn2};
}

std::string shader_key(const NVNshaderData &shader)
{
    return shader_digest(shader_input(shader).canonical_bytes()).substr(0, 16);
}

void read_at(std::ifstream &file, uint64_t size, uint64_t offset, std::span<std::byte> bytes)
{
    if (offset > size || bytes.size() > size - offset ||
        !file.seekg(offset) || !file.read(reinterpret_cast<char *>(bytes.data()), bytes.size()))
        throw std::runtime_error("Invalid shader binding metadata range");
}

} // namespace

// The guest graphics lock serializes shader lookup and teardown. Retain one
// validated index for the library lifetime. Constants share the blob with
// potentially multi-gigabyte modules, so read only requested constant ranges.
class ShaderBindingTable {
    std::ifstream file;
    uint64_t size;
    dmsh_vk_header header{};
    std::vector<dmsh_vk_entry> entries;
    std::vector<dmsh_vk_bind> bindings;

    template<class T>
    void cache(std::vector<T> &table, uint32_t count, uint64_t offset)
    {
        // Larger libraries keep the checked random-access path per table.
        if (!count || count > (8u << 20) / sizeof(T)) return;
        table.resize(count);
        read_at(file, size, offset, std::as_writable_bytes(std::span(table)));
    }

public:
    explicit ShaderBindingTable(const std::filesystem::path &path)
        : file(path, std::ios::binary), size(std::filesystem::file_size(path))
    {
        read_at(file, size, 0, std::as_writable_bytes(std::span(&header, 1)));
        if (header.magic != DMSH_VK_LIB_MAGIC || header.version != DMSH_VK_LIB_VERSION ||
            header.entry_off > size || uint64_t(header.entry_count) * sizeof(dmsh_vk_entry) > size - header.entry_off ||
            header.bind_off > size || uint64_t(header.bind_count) * sizeof(dmsh_vk_bind) > size - header.bind_off ||
            header.blob_off > size || header.blob_size > size - header.blob_off)
            throw std::runtime_error("Invalid shader binding metadata header");
        cache(entries, header.entry_count, header.entry_off);
        cache(bindings, header.bind_count, header.bind_off);
    }

    void load(uint64_t key, GuestDxil &shader)
    {
        uint32_t first = 0, last = header.entry_count;
        while (first < last) {
            const auto index = first + (last - first) / 2;
            dmsh_vk_entry entry{};
            if (!entries.empty()) entry = entries[index];
            else read_at(file, size, header.entry_off + uint64_t(index) * sizeof(entry),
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
                shader.vertex_types = entry.vin_types;
                if (header.ssbo_align && (header.ssbo_align & (header.ssbo_align - 1)))
                    throw std::runtime_error("Invalid shader storage alignment");
                shader.ssbo_align = header.ssbo_align;
                shader.alpha_test = (entry.flags & DMSH_VK_F_ALPHA_TEST) != 0;
                shader.bindings.resize(entry.bind_count);
                shader.constants.resize(entry.c1_len);
                if (!bindings.empty() && !shader.bindings.empty())
                    std::copy_n(bindings.data() + entry.bind, entry.bind_count, shader.bindings.begin());
                else if (!shader.bindings.empty())
                    read_at(file, size, header.bind_off + uint64_t(entry.bind) * sizeof(dmsh_vk_bind),
                            std::as_writable_bytes(std::span(shader.bindings)));
                if (!shader.constants.empty()) read_at(file, size, header.blob_off + constants_at, shader.constants);
                return;
            }
        }
        throw std::runtime_error("NVN shader key is absent from the binding metadata");
    }
};

GuestShaders::GuestShaders() = default;
GuestShaders::~GuestShaders() = default;

void GuestShaders::clear()
{
    shader_identities_ = {};
    shaders_.clear();
    linked_shaders_.clear();
    manifest_.clear();
    binding_table_.reset();
    root_.clear();
}

std::string GuestShaders::identify(const NVNshaderData &shader) { return shader_key(shader); }

void GuestShaders::load_manifest()
{
    const auto *directory = _wgetenv(L"DM_HORIZON_DXIL");
    if (!directory || !*directory) throw std::runtime_error("Set DM_HORIZON_DXIL to the converted DXIL library directory");
    const auto root = std::filesystem::path(directory);
    std::ifstream manifest(root / "dxil.tsv");
    if (!manifest) throw std::runtime_error("Cannot open dxil.tsv");
    decltype(manifest_) entries;
    for (std::string line; std::getline(manifest, line);) {
        if (line.empty() || line.front() == '#') continue;
        std::istringstream tokens(line);
        std::string name, stage, source_hash, dxil_hash;
        if (tokens >> name >> stage >> source_hash >> dxil_hash) {
            std::string usage;
            tokens >> usage;
            unsigned row = 0;
            constexpr std::string_view prefix = "projection-row=";
            if (usage.starts_with(prefix)) {
                const auto end = usage.data() + usage.size();
                const auto result = std::from_chars(usage.data() + prefix.size(), end, row);
                if (result.ec != std::errc{} || result.ptr != end || row < 3 || row > 4092) row = 0;
            }
            unsigned small = 0;
            constexpr std::string_view page = "cb-page=";
            if (usage.starts_with(page)) {
                const auto end = usage.data() + usage.size();
                const auto result = std::from_chars(usage.data() + page.size(), end, small);
                if (result.ec != std::errc{} || result.ptr != end || small > UINT16_MAX) small = 0;
            }
            std::string extra;
            if (row) tokens >> extra;
            const bool pair = stage == "vs-unit" && (usage == "cb-pair=1,2" || extra == "cb-pair=1,2");
            entries.insert_or_assign(std::move(name), ManifestEntry{std::move(stage), std::move(dxil_hash),
                usage == "dimensions-only", row, small, pair, usage.starts_with("gather=")
                    ? std::make_unique<std::string>(usage.substr(7)) : nullptr});
        }
    }
    if (manifest.bad()) throw std::runtime_error("Cannot read dxil.tsv");
    root_ = root;
    manifest_.swap(entries);
}

void GuestShaders::read_dxil(const std::string &name, const ManifestEntry &entry, std::vector<std::byte> &code) const
{
    const auto path = root_ / name;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = static_cast<std::streamoff>(input.tellg());
    if (size < 4 || size > 16 * 1024 * 1024) throw std::runtime_error("Invalid DXIL size for " + name);
    code.resize(size);
    input.seekg(0);
    if (!input.read(reinterpret_cast<char *>(code.data()), code.size()) ||
        std::memcmp(code.data(), "DXBC", 4) || shader_digest(code) != entry.hash)
        throw std::runtime_error("DXIL library integrity check failed for " + name);
}

std::span<const std::byte> GuestShaders::linked_shader(std::string_view key, std::string_view partner,
                                                      std::string_view suffix, std::string_view stage)
{
    if (key.empty() || (partner.empty() && suffix.empty())) return {};
    std::string name(key);
    name.append(suffix);
    if (!partner.empty()) name.append(".linked-").append(partner);
    name.append(".dxil");
    if (const auto loaded = linked_shaders_.find(name); loaded != linked_shaders_.end()) return loaded->second;
    const auto entry = manifest_.find(name);
    if (entry == manifest_.end()) return {};
    if (entry->second.stage != stage) throw std::runtime_error("Invalid linked DXIL shader stage");
    std::vector<std::byte> code;
    read_dxil(name, entry->second, code);
    return linked_shaders_.emplace(name, std::move(code)).first->second;
}

const GuestDxil &GuestShaders::load(const NVNshaderData &shader)
{
    const auto input = shader_input(shader);
    if (input.control.size() + input.code.size() > 32 * 1024)
        return load_key(shader_digest(input.canonical_bytes()).substr(0, 16));
    const auto tag = (shader.data >> 4) ^ (reinterpret_cast<uintptr_t>(shader.control) >> 4);
    const auto slot = ((tag * 0x9e3779b97f4a7c15ull) >> 32) % shader_identities_.size();
    auto &cached = shader_identities_[slot];
    // The addresses only select a slot. Guest code and control blocks can be
    // replaced in place, so reuse the identity after comparing their contents.
    if (cached.shader && input.matches(cached.bytes, cached.control_size)) return *cached.shader;
    auto bytes = input.canonical_bytes();
    const auto &resolved = load_key(shader_digest(bytes).substr(0, 16));
    cached = {std::move(bytes), input.control.size(), &resolved};
    return resolved;
}

const GuestDxil &GuestShaders::load_key(const std::string &key)
{
    if (key.size() != 16 || key.find_first_not_of("0123456789abcdef") != std::string::npos)
        throw std::runtime_error("Invalid DXIL shader key");
    if (auto found = shaders_.find(key); found != shaders_.end()) return found->second;
    if (root_.empty()) load_manifest();
    const auto filename = key + ".dxil";
    const auto base = manifest_.find(filename);
    if (base == manifest_.end()) throw std::runtime_error("NVN shader key " + key + " is absent from dxil.tsv");
    GuestDxil result{};
    result.key = key;
    result.point_coord = base->second.stage == "ps-point";
    result.unit_point_size = base->second.stage == "vs-unit";
    result.stage = result.point_coord ? "ps" : result.unit_point_size ? "vs" : base->second.stage;
    result.dimensions_only = result.stage == "vs" && base->second.dimensions_only;
    if (result.stage == "vs") result.projection_row = base->second.projection_row;
    read_dxil(filename, base->second, result.code);
    const auto read_variant = [&](std::string_view suffix, std::string_view stage, std::vector<std::byte> &code) {
        const auto name = key + std::string(suffix);
        if (const auto variant = manifest_.find(name); variant != manifest_.end()) {
            if (variant->second.stage != stage) throw std::runtime_error("Invalid DXIL shader variant stage");
            read_dxil(name, variant->second, code);
        }
    };
    if (result.stage == "vs") {
        read_variant(".lower-left.dxil", "vs", result.lower_left_code);
        read_variant(".point.dxil", "vs", result.point_code);
        read_variant(".lower-left.point.dxil", "vs", result.point_lower_left_code);
        read_variant(".point-geometry.dxil", "gs", result.point_geometry);
    } else if (result.stage == "ps" && !result.point_coord) {
        const auto gather = manifest_.find(key + ".gather.dxil");
        if (gather != manifest_.end() && gather->second.gather) {
            result.gather_extents = nvn_d3d12::parse_gather_extents(*gather->second.gather);
            if (!result.gather_extents.empty()) read_variant(".gather.dxil", "ps", result.gather_code);
        }
        if (const auto *tiles = _wgetenv(L"DM_D3D12_FEEDBACK_TILES"); tiles && std::wstring_view(tiles) == L"1")
            read_variant(".tiles.dxil", "ps", result.feedback_tiles);
        read_variant(".readonly.dxil", "ps", result.read_only_storage);
        if (!result.read_only_storage.empty())
            read_variant(".readonly.alpha.dxil", "ps", result.read_only_storage_alpha);
    }
    if (!binding_table_) {
        if (const auto *metadata = _wgetenv(L"DM_HORIZON_SHADER_INFO"); metadata && *metadata)
            binding_table_ = std::make_unique<ShaderBindingTable>(metadata);
    }
    if (binding_table_) binding_table_->load(std::stoull(key, nullptr, 16), result);
    // The on-disk ABI reserves bytes for shared spills. Annotate only the
    // private Windows copy of a guest CBV after validating its DXIL.
    for (auto &b : result.bindings) {
        if (b.kind == DMSH_VK_KIND_CBUF)
            b.bytes = !b.set && b.count == 1 && b.binding &&
                (b.binding == base->second.small_constant || (base->second.small_pair && b.binding <= 2)) ? 256 : 0;
    }
    return shaders_.try_emplace(key, std::move(result)).first->second;
}
