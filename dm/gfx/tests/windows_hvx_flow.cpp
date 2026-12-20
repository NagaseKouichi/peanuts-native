// Standalone FastRPC test. Run next to the v68 skeleton with ADSP_LIBRARY_PATH set.
#include "../d3d12/hexagon/session.h"
#include <algorithm>
#include <chrono>
#include <vector>

int main() {
    nvn_d3d12::HexagonSession session;
    constexpr int w=256,h=144;
    std::vector<unsigned char> pair(w*h*2+w),flow(w*h/8);
    unsigned seed=3;
    for (int i=0;i<w*h;++i) pair[i]=(seed=seed*1664525u+1013904223u)>>24;
    using Clock=std::chrono::steady_clock;
    std::vector<double> times;
    int hits=0, samples=0;
    for (int i=0;i<205;++i) {
        int dx=(i%9)-4, dy=(i/9%9)-4;
        for (int y=0;y<h;++y) for (int x=0;x<w;++x)
            pair[w*h+y*w+x]=pair[((y-dy+h)%h)*w+(x-dx+w)%w];
        auto start=Clock::now();
        if (!session.flow(pair.data(),flow.data())) return 2;
        if (i>=5) times.push_back(std::chrono::duration<double,std::milli>(Clock::now()-start).count());
        for (int y=1;y<17;++y) for (int x=1;x<63;++x) {
            auto p=&flow[y*256+4*x];
            hits+=p[0]==128+dx && p[1]==128+dy && p[2]==128-dx && p[3]==128-dy;
            ++samples;
        }
    }
    std::sort(times.begin(),times.end());
    std::printf("v68 bidirectional hits %d/%d, RPC median %.3f ms p95 %.3f ms max %.3f ms\n",
                hits,samples,times[100],times[189],times.back());
    return hits==samples ? 0 : 1;
}
