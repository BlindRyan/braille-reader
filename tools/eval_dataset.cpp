// Evaluate the engine on Angelina dataset photos (front side labelled).
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "../app/src/main/cpp/braille_engine.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <cstdlib>
using namespace be;
static int editDist(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = (int)j;
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = (int)i;
        for (size_t j = 1; j <= b.size(); ++j) cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] != b[j - 1])});
        std::swap(prev, cur);
    }
    return prev[b.size()];
}
static std::vector<uint8_t> flat(const std::vector<CellLine>& L) {
    std::vector<uint8_t> v;
    for (auto& l : L) for (auto c : l) if (c) v.push_back(c);
    return v;
}
int main(int argc, char** argv) {
    double totErr = 0, totN = 0, totErrSel = 0;
    for (int a = 1; a < argc; ++a) {
        std::string img = argv[a];
        std::string csv = img.substr(0, img.size() - 4) + ".csv";
        int w, h, ch;
        unsigned char* px = stbi_load(img.c_str(), &w, &h, &ch, 1);
        if (!px) { printf("cannot load %s\n", img.c_str()); continue; }
        struct B { float x, y, hgt; int l; };
        std::vector<B> bs;
        std::ifstream f(csv);
        std::string line;
        while (std::getline(f, line)) {
            float l, t, r, b; int lab;
            if (sscanf(line.c_str(), "%f;%f;%f;%f;%d", &l, &t, &r, &b, &lab) == 5) bs.push_back({(l + r) / 2, (t + b) / 2, b - t, lab});
        }
        std::sort(bs.begin(), bs.end(), [](const B& p, const B& q) { return p.y < q.y; });
        std::vector<std::vector<B>> gl;
        for (auto& b : bs) {
            if (gl.empty() || b.y - gl.back().back().y > b.hgt * 0.5f) gl.push_back({});
            gl.back().push_back(b);
        }
        std::vector<uint8_t> gt;
        for (auto& l : gl) { std::sort(l.begin(), l.end(), [](const B& p, const B& q) { return p.x < q.x; }); for (auto& b : l) gt.push_back((uint8_t)b.l); }
        auto t0 = std::chrono::steady_clock::now();
        std::vector<GridResult> res;
        if (getenv("GTDOTS")) {
            std::vector<std::pair<float, float>> pts;
            std::ifstream f2(csv);
            std::string ln;
            while (std::getline(f2, ln)) {
                float l, t, r, b; int lab;
                if (sscanf(ln.c_str(), "%f;%f;%f;%f;%d", &l, &t, &r, &b, &lab) != 5) continue;
                l *= w; r *= w; t *= h; b *= h;
                for (int k = 0; k < 6; ++k) if (lab & (1 << k)) {
                    float x = l + (r - l) * (k < 3 ? 0.25f : 0.75f);
                    float y = t + (b - t) * ((k % 3) * 2 + 1) / 6.f;
                    pts.push_back({x, y});
                }
            }
            res = decodePoints(pts);
        } else res = decode(px, w, h, w);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        int best = (int)gt.size(), sel = (int)gt.size();
        std::string info;
        for (size_t i = 0; i < res.size(); ++i) {
            for (int rot = 0; rot < 2; ++rot) {
                auto L = rot ? rotate180(res[i].lines) : res[i].lines;
                int e = editDist(flat(L), gt);
                best = std::min(best, e);
                if (i == 0 && rot == 0) sel = e;
                char buf[160];
                snprintf(buf, sizeof buf, " [g%d r%d dots=%d asg=%d err=%d]", res[i].group, rot, res[i].dotCount, res[i].assigned, e);
                info += buf;
            }
        }
        totErr += best; totErrSel += sel; totN += gt.size();
        printf("%-60s gt=%4zu best=%.3f %6.0fms%s\n", img.c_str() + (img.size() > 60 ? img.size() - 60 : 0), gt.size(), 1.0 - (double)best / std::max<size_t>(1, gt.size()), ms, info.c_str());
        stbi_image_free(px);
        fflush(stdout);
    }
    printf("TOTAL cell accuracy (oracle side/rotation): %.3f   first-candidate: %.3f\n", 1 - totErr / totN, 1 - totErrSel / totN);
}
