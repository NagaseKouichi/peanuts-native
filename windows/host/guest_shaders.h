#pragma once

#include "dmsh_abi_vk.h"
#include <nvn.h>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

struct GuestDxil {
    std::string stage;
    std::vector<std::byte> code;
    std::vector<std::byte> lower_left_code;
    uint32_t vertex_inputs = 0;
    std::vector<dmsh_vk_bind> bindings;
    std::vector<std::byte> constants;
};

class GuestShaders {
public:
    const GuestDxil &load(const NVNshaderData &shader);
    void clear() { shaders_.clear(); }

private:
    std::map<std::string, GuestDxil> shaders_;
};
