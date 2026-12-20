#include "../../../dm/gfx/d3d12/scene_camera.h"
#include <cassert>

using namespace nvn_d3d12;

int main()
{
    std::array<float,44> rows{
        1,0,0,0, 0,1,0,0, 0,0,1,0,
        2,0,0,0, 0,3,0,0, 0,0,-1,-.2f, 0,0,-1,0,
        2,0,0,0, 0,3,0,0, 0,0,-1,-.2f, 0,0,-1,0
    };
    auto data = std::as_bytes(std::span(rows));
    SceneCamera previous, current;
    assert(!current.read(data.first(160)));
    assert(previous.read(data));
    assert(previous.near_plane == .1f);
    rows[3] = -1;
    assert(!current.read(data));
    rows[15] = -2;
    assert(current.read(data));
    SceneCamera::Matrix m;
    assert(current.transform(previous, m));
    // World point (0,0,-4) moves from centre to x = -0.5 NDC.
    float clip[]{-2,0,3.8f,4}, old[4]{};
    for (int i = 0; i < 16; ++i) old[i / 4] += m[i] * clip[i % 4];
    assert(std::abs(old[0]) < 1e-5f && old[1] == 0 && old[2] == clip[2] && old[3] == 4);
    current.vp = {};
    assert(!current.transform(previous, m));
    for (unsigned i = 0; i < 18; ++i) {
        auto offset = scene_jitter(i, 1280, 1920);
        assert(offset == scene_jitter(i + 18, 1280, 1920));
        assert(offset != scene_jitter(i + 1, 1280, 1920));
        for (auto v : offset) assert(std::abs(v) < .5f);
    }
}
