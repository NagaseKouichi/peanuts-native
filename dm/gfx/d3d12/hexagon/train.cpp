// Offline coefficient generator. Samples paired subpixel edges and box-filtered
// low-resolution patches. No game data or external weights are used.
// Build with ARM64 clang++ -O3 and redirect stdout to a new coefficients file.
// Floating-point training can vary across toolchains. The device test checks
// the checked-in coefficients, independent of the generator.
#include <cmath>
#include <cstdio>
#include <random>
#include <algorithm>
using namespace std;
constexpr int N = 8;
struct Net {
    float w[N][8], o[4][N];
} m{}, v{}, g{}, u{};
int main() {
    mt19937 r(328);
    auto randf = [&]() { return (float)r() / 4294967296.f; };
    for (auto &row : m.w)
        for (auto &a : row)
            a = randf() - .5f;
    for (auto &row : m.o)
        for (auto &a : row)
            a = .3f * (randf() - .5f);
    double err = 0, base = 0;
    // Adam on 128 samples per step, with a smaller final learning rate.
    for (int t = 1; t <= 6200; t++) {
        g = {};
        for (int ex = 0; ex < 128; ex++) {
            float theta = randf() * 6.283185f, c = cosf(theta), s = sinf(theta), shift = randf() * 1.8f - .9f;
            float amp = (randf() - .5f) * 1.8f, scale = .08f + .38f * randf(), bias = .5f;
            float width = randf() < .3f ? .15f + randf() * .9f : 5.f;
            auto pixel = [&](float x, float y) {
                float d = x * c + y * s + shift;
                return bias + amp * clamp(min(d, width - d) / scale, -.5f, .5f);
            };
            auto low = [&](float x, float y) {
                return .25f * (pixel(x - .25f, y - .25f) + pixel(x + .25f, y - .25f) +
                               pixel(x - .25f, y + .25f) + pixel(x + .25f, y + .25f));
            };
            float a[8], h[N] = {}, dh[N] = {}, mid = low(0, 0);
            for (int j = 0; j < 8; j++) {
                int k = j + (j >= 4);
                a[j] = low(k % 3 - 1, k / 3 - 1) - mid;
            }
            for (int i = 0; i < N; i++) {
                for (int j = 0; j < 8; j++)
                    h[i] += a[j] * m.w[i][j];
                h[i] = max(0.f, h[i]);
            }
            for (int q = 0; q < 4; q++) {
                float target = pixel((q % 2) * .5f - .25f, (q / 2) * .5f - .25f) - mid;
                float dy = -target;
                for (int i = 0; i < N; i++)
                    dy += m.o[q][i] * h[i];
                if (t > 6000) {
                    err += dy * dy;
                    base += target * target;
                }
                for (int i = 0; i < N; i++) {
                    g.o[q][i] += dy * h[i];
                    dh[i] += dy * m.o[q][i];
                }
            }
            for (int i = 0; i < N; i++)
                if (h[i] > 0)
                    for (int j = 0; j < 8; j++)
                        g.w[i][j] += dh[i] * a[j];
        }
        auto step = [&](float &a, float &b, float &d, float f) {
            b = .9f * b + .1f * f;
            d = .999f * d + .001f * f * f;
            a = clamp(a - (t > 4000 ? .001f : .006f) * b / (sqrtf(d) + 1e-6f), -1.95f, 1.95f);
        };
        for (int i = 0; i < N; i++)
            for (int j = 0; j < 8; j++)
                step(m.w[i][j], v.w[i][j], u.w[i][j], g.w[i][j]);
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < N; j++)
                step(m.o[i][j], v.o[i][j], u.o[i][j], g.o[i][j]);
    }
    fprintf(stderr, "synthetic loss ratio vs nearest %f\n", err / base);
    // Each layer contributes six fractional bits. The kernel uses shifts
    // of seven and five to fit the hidden activations in int16.
    auto emit = [](auto &w, const char *name) {
        printf("static const signed char %s[][8] = {\n", name);
        for (auto &row : w) {
            printf(" {");
            for (auto a : row)
                printf("%d,", int(roundf(a * 64)));
            puts("},");
        }
        puts("};");
    };
    emit(m.w, "features");
    emit(m.o, "reconstruct");
}
