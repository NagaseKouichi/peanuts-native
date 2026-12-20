#pragma once

#include "dmsh_abi_vk.h"
#include "gather_extents.h"
#include <nvn.h>
#include <array>
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct GuestDxil {
    std::string key;
    std::string stage;
    std::vector<std::byte> code;
    std::vector<std::byte> lower_left_code;
    std::vector<std::byte> point_code, point_lower_left_code, point_geometry;
    bool point_coord = false;
    bool unit_point_size = false;
    bool dimensions_only = false;
    unsigned projection_row = 0;
    bool alpha_test = false;
    uint32_t vertex_inputs = 0;
    uint64_t vertex_types = 0;
    uint16_t ssbo_align = 0;
    std::vector<dmsh_vk_bind> bindings;
    std::vector<std::byte> constants;
    std::vector<std::byte> read_only_storage, read_only_storage_alpha;
    std::vector<std::byte> feedback_tiles;
    std::vector<std::byte> gather_code;
    std::vector<nvn_d3d12::GatherExtent> gather_extents;
};

class ShaderBindingTable;

class GuestShaders {
public:
    GuestShaders();
    ~GuestShaders();
    static std::string identify(const NVNshaderData &shader);
    const GuestDxil &load_key(const std::string &key);
    const GuestDxil &load(const NVNshaderData &shader);
    std::span<const std::byte> linked_shader(std::string_view key, std::string_view partner,
                                             std::string_view suffix, std::string_view stage);
    void clear();

private:
    struct ManifestEntry {
        std::string stage, hash;
        bool dimensions_only;
        unsigned projection_row;
        unsigned small_constant;
        bool small_pair;
        std::unique_ptr<std::string> gather;
    };
    struct ShaderIdentity {
        std::vector<std::byte> bytes;
        size_t control_size = 0;
        const GuestDxil *shader = nullptr;
    };
    void load_manifest();
    void read_dxil(const std::string &name, const ManifestEntry &entry, std::vector<std::byte> &code) const;
    std::filesystem::path root_;
    std::unique_ptr<ShaderBindingTable> binding_table_;
    std::map<std::string, ManifestEntry> manifest_;
    std::map<std::string, GuestDxil> shaders_;
    std::map<std::string, std::vector<std::byte>> linked_shaders_;
    std::array<ShaderIdentity, 128> shader_identities_;
};
