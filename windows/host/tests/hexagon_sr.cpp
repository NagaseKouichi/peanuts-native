// Standalone device test. Place libpeanuts_sr_skel.so next to the test binary.
#include "hexagon/session.h"
#include "hexagon/weights.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <vector>

static bool check(nvn_d3d12::HexagonSession &dsp, int width, int height)
{
    std::mt19937 random(68);
    std::vector<unsigned char> input(width * height), output(4 * width * height);
    for (auto &x : input) x = static_cast<unsigned char>(random());
    const auto start = std::chrono::steady_clock::now();
    if (!dsp.run(input.data(), output.data(), width, height)) return false;
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);

    // Independent scalar reference, with the same edge replication and Q6 rounding.
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int mid = input[y * width + x];
            int h[8]{};
            for (int i = 0; i < 8; ++i) {
                int dot = 64;
                for (int j = 0; j < 8; ++j) {
                    const int pos = j + (j >= 4);
                    const int r = std::clamp(y + pos / 3 - 1, 0, height - 1);
                    const int c = std::clamp(x + pos % 3 - 1, 0, width - 1);
                    dot += features[i][j] * (input[r * width + c] - mid);
                }
                h[i] = std::max(0, dot) >> 7;
            }
            for (int q = 0; q < 4; ++q) {
                int dot = 16;
                for (int i = 0; i < 8; ++i) dot += reconstruct[q][i] * h[i];
                const int expected = std::clamp(mid + (dot >> 5), 0, 255);
                if (output[(2 * y + q / 2) * 2 * width + 2 * x + q % 2] != expected) {
                    std::fprintf(stderr, "[RED] Hexagon mismatch at %d,%d phase %d\n", x, y, q);
                    return false;
                }
            }
        }
    }
    std::printf("Hexagon v68 %dx%d -> %dx%d, %zu bytes verified, %.3f ms RPC\n",
                width, height, width * 2, height * 2, output.size(), elapsed.count());
    return true;
}

// The GPU samples the packed input and the DSP prediction at the same
// location. A slow dark gradient must stay inside the shader's noise floor
// at every 2x subpixel, including the replicated boundary.
static bool check_dark_ramp(nvn_d3d12::HexagonSession &dsp)
{
    constexpr int width = 1280;
    std::vector<unsigned char> input(width), output(width * 4);
    for (int x = 0; x < width; ++x) {
        const double encoded = 64.0 * x / (width - 1);
        const double linear = encoded * encoded / (255.0 * 255.0);
        input[x] = static_cast<unsigned char>(std::round(255 * std::sqrt(linear)));
    }
    if (!dsp.run(input.data(), output.data(), width, 1)) return false;
    for (int x = 0; x < width; ++x) {
        for (int q = 0; q < 4; ++q) {
            const int adjacent = std::clamp(x + (q % 2 ? 1 : -1), 0, width - 1);
            const double base = (3 * input[x] + input[adjacent]) * 0.25;
            if (std::abs(output[(q / 2) * width * 2 + x * 2 + q % 2] - base) > 1.5) {
                std::fprintf(stderr, "[RED] Dark ramp failed at %d phase %d\n", x, q);
                return false;
            }
        }
    }
    std::puts("Hexagon dark ramp within composition noise floor");
    return true;
}

int main()
{
    nvn_d3d12::HexagonSession dsp;
    return check(dsp, 128, 1) && check(dsp, 256, 127) && check(dsp, 1280, 720) && check_dark_ramp(dsp) ? 0 : 1;
}
