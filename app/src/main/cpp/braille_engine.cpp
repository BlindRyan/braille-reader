#include "braille_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <numeric>
#include <cstdio>
#include <cstdlib>

namespace be {
#ifdef BE_DEBUG
DebugInfo g_debug;
#endif
namespace {

constexpr float kPi = 3.14159265358979f;
static float envf(const char* n, float d) { const char* v = getenv(n); return v ? (float)atof(v) : d; }
static float kDotToSigma = envf("BE_DS", 4.3f);  // dot spacing / blur sigma used for detection
static float kBlob = envf("BE_BLOB", 0.0f);
static float kSignNms = envf("BE_SIGNNMS", 0.0f);
static float kLobe = envf("BE_LOBE", 1.5f);
static float kTemplate = envf("BE_TEMPLATE", 0.0f);

// ---------------------------------------------------------------- images

struct Img {
    int w = 0, h = 0;
    std::vector<float> d;
    Img() = default;
    Img(int W, int H, float v = 0) : w(W), h(H), d((size_t)W * H, v) {}
    float& operator()(int x, int y) { return d[(size_t)y * w + x]; }
    float operator()(int x, int y) const { return d[(size_t)y * w + x]; }
    float at(float x, float y) const {
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x > w - 1.001f) x = w - 1.001f;
        if (y > h - 1.001f) y = h - 1.001f;
        int x0 = (int)x, y0 = (int)y;
        float fx = x - x0, fy = y - y0;
        const float* r0 = &d[(size_t)y0 * w + x0];
        const float* r1 = r0 + w;
        return (r0[0] * (1 - fx) + r0[1] * fx) * (1 - fy) + (r1[0] * (1 - fx) + r1[1] * fx) * fy;
    }
};

// Resize an 8-bit grey image by `scale` (area average when shrinking, bilinear when growing).
Img loadScaled(const uint8_t* g, int w, int h, int stride, float scale) {
    int W = std::max(1, (int)std::lround(w * scale));
    int H = std::max(1, (int)std::lround(h * scale));
    Img out(W, H);
    if (scale <= 1.0f) {
        std::vector<int> sx0(W), sx1(W);
        for (int ox = 0; ox < W; ++ox) {
            sx0[ox] = std::min(w - 1, (int)(ox / scale));
            sx1[ox] = std::max(sx0[ox] + 1, std::min(w, (int)((ox + 1) / scale)));
        }
        std::vector<float> acc(W);
        for (int oy = 0; oy < H; ++oy) {
            int sy0 = std::min(h - 1, (int)(oy / scale));
            int sy1 = std::max(sy0 + 1, std::min(h, (int)((oy + 1) / scale)));
            std::fill(acc.begin(), acc.end(), 0.f);
            for (int sy = sy0; sy < sy1; ++sy) {
                const uint8_t* row = g + (size_t)sy * stride;
                for (int ox = 0; ox < W; ++ox) {
                    int s = 0;
                    for (int sx = sx0[ox]; sx < sx1[ox]; ++sx) s += row[sx];
                    acc[ox] += s;
                }
            }
            float rows = (float)(sy1 - sy0);
            for (int ox = 0; ox < W; ++ox) out(ox, oy) = acc[ox] / (rows * (sx1[ox] - sx0[ox]));
        }
    } else {
        for (int oy = 0; oy < H; ++oy) {
            float sy = std::min((float)h - 1.001f, std::max(0.f, (oy + 0.5f) / scale - 0.5f));
            int y0 = (int)sy;
            float fy = sy - y0;
            const uint8_t* r0 = g + (size_t)y0 * stride;
            const uint8_t* r1 = g + (size_t)std::min(h - 1, y0 + 1) * stride;
            for (int ox = 0; ox < W; ++ox) {
                float sx = std::min((float)w - 1.001f, std::max(0.f, (ox + 0.5f) / scale - 0.5f));
                int x0 = (int)sx;
                float fx = sx - x0;
                int x1 = std::min(w - 1, x0 + 1);
                out(ox, oy) = (r0[x0] * (1 - fx) + r0[x1] * fx) * (1 - fy) + (r1[x0] * (1 - fx) + r1[x1] * fx) * fy;
            }
        }
    }
    return out;
}

void gaussBlur(Img& im, float s) {
    if (s < 0.3f) return;
    int r = std::max(1, (int)std::ceil(3 * s));
    std::vector<float> k(2 * r + 1);
    float sum = 0;
    for (int i = -r; i <= r; ++i) sum += k[i + r] = std::exp(-0.5f * i * i / (s * s));
    for (float& v : k) v /= sum;
    int w = im.w, h = im.h;
    std::vector<float> tmp(w + 2 * r);
    for (int y = 0; y < h; ++y) {
        float* row = &im.d[(size_t)y * w];
        for (int x = 0; x < w + 2 * r; ++x) tmp[x] = row[std::min(w - 1, std::max(0, x - r))];
        for (int x = 0; x < w; ++x) {
            float a = 0;
            const float* t = &tmp[x];
            for (int i = 0; i <= 2 * r; ++i) a += k[i] * t[i];
            row[x] = a;
        }
    }
    Img out(w, h);
    for (int y = 0; y < h; ++y) {
        float* o = &out.d[(size_t)y * w];
        for (int i = -r; i <= r; ++i) {
            const float* in = &im.d[(size_t)std::min(h - 1, std::max(0, y + i)) * w];
            float kk = k[i + r];
            for (int x = 0; x < w; ++x) o[x] += kk * in[x];
        }
    }
    im.d.swap(out.d);
}

// Box blur of radius r (separable running sums, clamped edges).
void boxBlur(Img& im, int r) {
    if (r < 1) return;
    int w = im.w, h = im.h;
    float norm = 1.f / (2 * r + 1);
    std::vector<float> line(std::max(w, h));
    for (int y = 0; y < h; ++y) {
        float* row = &im.d[(size_t)y * w];
        double acc = 0;
        for (int i = -r; i <= r; ++i) acc += row[std::min(w - 1, std::max(0, i))];
        for (int x = 0; x < w; ++x) {
            line[x] = (float)(acc * norm);
            acc += row[std::min(w - 1, x + r + 1)] - row[std::max(0, x - r)];
        }
        std::memcpy(row, line.data(), sizeof(float) * w);
    }
    std::vector<double> acc(w, 0.0);
    Img out(w, h);
    for (int i = -r; i <= r; ++i) {
        const float* in = &im.d[(size_t)std::min(h - 1, std::max(0, i)) * w];
        for (int x = 0; x < w; ++x) acc[x] += in[x];
    }
    for (int y = 0; y < h; ++y) {
        float* o = &out.d[(size_t)y * w];
        const float* add = &im.d[(size_t)std::min(h - 1, y + r + 1) * w];
        const float* sub = &im.d[(size_t)std::max(0, y - r) * w];
        for (int x = 0; x < w; ++x) {
            o[x] = (float)(acc[x] * norm);
            acc[x] += add[x] - sub[x];
        }
    }
    im.d.swap(out.d);
}

// Remove lighting gradients and equalise local contrast.
Img normalise(const Img& I, float s) {
    Img B = I;
    int r = std::max(2, (int)std::lround(4 * s));
    boxBlur(B, r);
    boxBlur(B, r);
    Img N(I.w, I.h);
    double tot = 0;
    for (size_t i = 0; i < I.d.size(); ++i) {
        N.d[i] = I.d[i] - B.d[i];
        tot += N.d[i] * N.d[i];
    }
    float grms = (float)std::sqrt(tot / std::max<size_t>(1, I.d.size()));
    Img V(I.w, I.h);
    for (size_t i = 0; i < I.d.size(); ++i) V.d[i] = N.d[i] * N.d[i];
    int r2 = std::max(3, (int)std::lround(8 * s));
    boxBlur(V, r2);
    boxBlur(V, r2);
    float floor2 = (0.35f * grms) * (0.35f * grms) + 1e-4f;
    for (size_t i = 0; i < I.d.size(); ++i) N.d[i] /= std::sqrt(V.d[i] + floor2);
    return N;
}

struct Response {
    Img R;          // directional derivative along the light direction
    float lx = 1, ly = 0;
    float noise = 1;
    bool isotropic = false;
};

float madNoise(const std::vector<float>& d) {
    std::vector<float> samp;
    samp.reserve(d.size() / 16 + 16);
    for (size_t i = 0; i < d.size(); i += 16) samp.push_back(std::fabs(d[i]));
    if (samp.empty()) return 1.f;
    std::nth_element(samp.begin(), samp.begin() + samp.size() / 2, samp.end());
    return std::max(1e-4f, 1.4826f * samp[samp.size() / 2]);
}

// Dot response. Two channels are combined:
//  - directional: derivative along the light direction (dots lit from the side look
//    bright on one side and shadowed on the other),
//  - blob: centre-surround (dots lit from the front look like bright or dark discs).
// A dent is (to first order) the negative of a raised dot in both channels, so the sign
// of the combined response separates the two sides of the page.
Response directional(const Img& N, float s) {
    Img G = N;
    gaussBlur(G, s);
    Img G2 = N;
    gaussBlur(G2, 2.0f * s);
    int w = G.w, h = G.h;
    Img gx(w, h), gy(w, h);
    double jxx = 0, jxy = 0, jyy = 0;
    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x) {
            float a = 0.5f * (G(x + 1, y) - G(x - 1, y));
            float b = 0.5f * (G(x, y + 1) - G(x, y - 1));
            gx(x, y) = a;
            gy(x, y) = b;
            jxx += a * a;
            jxy += a * b;
            jyy += b * b;
        }
    Response r;
    float ang = 0.5f * (float)std::atan2(2 * jxy, jxx - jyy);
    r.lx = std::cos(ang);
    r.ly = std::sin(ang);
    Img Rd(w, h), Rb(w, h);
    for (size_t i = 0; i < Rd.d.size(); ++i) {
        Rd.d[i] = gx.d[i] * r.lx + gy.d[i] * r.ly;
        Rb.d[i] = G.d[i] - G2.d[i];
    }
    float nd = madNoise(Rd.d), nb = madNoise(Rb.d);
    // principal axis of (Rd, Rb) over strong pixels
    double sxx = 0, sxy = 0, syy = 0;
    for (size_t i = 0; i < Rd.d.size(); i += 3) {
        float a = Rd.d[i] / nd, b = Rb.d[i] / nb;
        if (a * a + b * b < 16) continue;
        sxx += a * a;
        sxy += a * b;
        syy += b * b;
    }
    float ux = 1, uy = 0;
    if (sxx + syy > 0) {
        float t = 0.5f * (float)std::atan2(2 * sxy, sxx - syy);
        ux = std::cos(t);
        uy = std::sin(t);
    }
    if (kBlob < 0.5f) {
        ux = 1;
        uy = 0;
    }
    r.R = Img(w, h);
    for (size_t i = 0; i < Rd.d.size(); ++i) r.R.d[i] = ux * Rd.d[i] / nd + uy * Rb.d[i] / nb;
    r.noise = madNoise(r.R.d);
    // If the light is nearly frontal the blob channel dominates and the "light direction"
    // is meaningless; use a round suppression neighbourhood then.
    r.isotropic = std::fabs(uy) > 0.8f;
    return r;
}

struct Pt {
    float x, y, v;
};

// Find dot centres. A lit bump gives a strong response at its centre with weaker
// opposite-sign side lobes along the light direction, so non-maximum suppression is
// done on |R| over an ellipse stretched along the light. Returns peaks of both signs;
// `sign` of each peak tells raised dots and dents apart.
struct SPt {
    float x, y, v;
    int sign;
};

std::vector<SPt> findPeaksBoth(const Response& rs, float s, float thrK) {
    const Img& R = rs.R;
    std::vector<SPt> out;
    float thr = thrK * rs.noise;
    float along = rs.isotropic ? 1.8f * s : 2.7f * s, across = rs.isotropic ? 1.8f * s : 1.5f * s;
    int rad = (int)std::ceil(along);
    struct Off {
        int dx, dy;
    };
    std::vector<Off> offs;
    for (int dy = -rad; dy <= rad; ++dy)
        for (int dx = -rad; dx <= rad; ++dx) {
            if (!dx && !dy) continue;
            float ul = dx * rs.lx + dy * rs.ly, up = -dx * rs.ly + dy * rs.lx;
            if ((ul * ul) / (along * along) + (up * up) / (across * across) <= 1.f) offs.push_back({dx, dy});
        }
    float px = -rs.ly, py = rs.lx;  // perpendicular to light
    float q = 2.2f * s;
    int m = rad + 1;
    for (int y = m; y < R.h - m; ++y) {
        const float* row = &R.d[(size_t)y * R.w];
        for (int x = m; x < R.w - m; ++x) {
            float v = std::fabs(row[x]);
            if (v <= thr) continue;
            bool isMax = true;
            float sg = row[x] > 0 ? 1.f : -1.f;
            for (const Off& o : offs) {
                float u = kSignNms > 0.5f ? sg * R.d[(size_t)(y + o.dy) * R.w + x + o.dx] : std::fabs(R.d[(size_t)(y + o.dy) * R.w + x + o.dx]);
                if (u > v || (u == v && (o.dy < 0 || (o.dy == 0 && o.dx < 0)))) {
                    isMax = false;
                    break;
                }
            }
            if (!isMax) continue;
            int sign = row[x] > 0 ? 1 : -1;
            // Reject straight edges: a dot's response falls off sideways, an edge's does not.
            float a = sign * R.at(x + px * q, y + py * q);
            float b = sign * R.at(x - px * q, y - py * q);
            if (!rs.isotropic && (a > 0.6f * v || b > 0.6f * v)) continue;
            float sw = 0, sx = 0, sy = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    float u = std::max(0.f, sign * R(x + dx, y + dy));
                    sw += u;
                    sx += u * dx;
                    sy += u * dy;
                }
            out.push_back({x + sx / sw, y + sy / sw, v / rs.noise, sign});
        }
    }
    // Remove side lobes: a weak peak sitting just above/below (along the light) a much
    // stronger peak of the opposite sign.
    std::vector<bool> drop(out.size(), false);
    float cell = 3.5f * s;
    std::map<long long, std::vector<int>> grid;
    auto key = [&](int gx, int gy) { return ((long long)gx << 32) ^ (unsigned)gy; };
    for (size_t i = 0; i < out.size(); ++i) grid[key((int)std::floor(out[i].x / cell), (int)std::floor(out[i].y / cell))].push_back((int)i);
    for (size_t i = 0; i < out.size(); ++i) {
        int gx = (int)std::floor(out[i].x / cell), gy = (int)std::floor(out[i].y / cell);
        for (int a = -1; a <= 1 && !drop[i]; ++a)
            for (int b = -1; b <= 1 && !drop[i]; ++b) {
                auto it = grid.find(key(gx + a, gy + b));
                if (it == grid.end()) continue;
                for (int j : it->second) {
                    if (out[j].sign == out[i].sign) continue;
                    float dx = out[j].x - out[i].x, dy = out[j].y - out[i].y;
                    float ul = std::fabs(dx * rs.lx + dy * rs.ly), up = std::fabs(-dx * rs.ly + dy * rs.lx);
                    float lim = rs.isotropic ? 2.4f * s : 3.3f * s;
                    if (ul < lim && up < 1.2f * s && out[j].v > 1.6f * out[i].v) {
                        drop[i] = true;
                        break;
                    }
                }
            }
    }
    std::vector<SPt> kept;
    for (size_t i = 0; i < out.size(); ++i)
        if (!drop[i]) kept.push_back(out[i]);
    return kept;
}

std::vector<Pt> bySign(const std::vector<SPt>& all, int sign) {
    std::vector<Pt> o;
    for (auto& p : all)
        if (p.sign == sign) o.push_back({p.x, p.y, p.v});
    return o;
}

// Nearest-neighbour distance for each point (within maxR), -1 if none.
std::vector<float> nnDist(const std::vector<Pt>& p, float maxR, std::vector<int>* nnIdx = nullptr) {
    std::vector<float> d(p.size(), -1.f);
    if (nnIdx) nnIdx->assign(p.size(), -1);
    if (p.empty()) return d;
    float cs = maxR;
    std::map<long long, std::vector<int>> grid;
    auto key = [&](int gx, int gy) { return ((long long)gx << 32) ^ (unsigned)gy; };
    for (size_t i = 0; i < p.size(); ++i) grid[key((int)std::floor(p[i].x / cs), (int)std::floor(p[i].y / cs))].push_back((int)i);
    for (size_t i = 0; i < p.size(); ++i) {
        int gx = (int)std::floor(p[i].x / cs), gy = (int)std::floor(p[i].y / cs);
        float best = maxR * maxR;
        int bi = -1;
        for (int a = -1; a <= 1; ++a)
            for (int b = -1; b <= 1; ++b) {
                auto it = grid.find(key(gx + a, gy + b));
                if (it == grid.end()) continue;
                for (int j : it->second) {
                    if (j == (int)i) continue;
                    float dx = p[j].x - p[i].x, dy = p[j].y - p[i].y;
                    float dd = dx * dx + dy * dy;
                    if (dd < best) {
                        best = dd;
                        bi = j;
                    }
                }
            }
        if (bi >= 0) {
            d[i] = std::sqrt(best);
            if (nnIdx) (*nnIdx)[i] = bi;
        }
    }
    return d;
}

float median(std::vector<float> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

struct ScaleProbe {
    float s = 0, D = 0, q = 0, score = 0, contrast = 0;
    int n = 0, sign = 1;
    std::vector<Pt> pts;
    Response resp;
};

// Try several blur scales and keep the one where dots look most like a braille lattice.
ScaleProbe probeScales(const Img& I, const std::vector<float>& scales) {
    ScaleProbe best;
    for (float s : scales) {
        if (s * 30 > std::min(I.w, I.h)) break;
        Img N = normalise(I, s);
        Response rs = directional(N, s);
        std::vector<SPt> all = findPeaksBoth(rs, s, 3.5f);
        for (int sign : {1, -1}) {
            std::vector<Pt> pts = bySign(all, sign);
            if (pts.size() < 8) continue;
            std::vector<float> nd = nnDist(pts, 12 * s);
            std::vector<float> valid;
            for (float v : nd)
                if (v > 0) valid.push_back(v);
            if (valid.size() < 8) continue;
            float D = median(valid);
            int good = 0;
            for (float v : valid)
                if (v > 0.8f * D && v < 1.25f * D) ++good;
            float q = (float)good / pts.size();
            float ratio = D / s;
            float lr = std::log(ratio / 3.6f);
            std::vector<float> vs;
            for (auto& p : pts) vs.push_back(p.v);
            float contrast = median(vs);
            float score = (float)good * q * q * q * contrast * std::exp(-lr * lr / 0.25f);
            if (score > best.score) {
                best.s = s;
                best.D = D;
                best.q = q;
                best.n = (int)pts.size();
                best.sign = sign;
                best.score = score;
                best.contrast = contrast;
                best.pts = pts;
                best.resp = rs;
            }
        }
    }
    return best;
}

// Self-calibrating matched filter: average the appearance of the strongest dots in this
// very photo (whatever the lighting does to them) and correlate the image with it.
// Raised dots then give one clean positive peak each; dents (the inverse shape) give
// negative peaks.
Response templateResponse(const Img& N, const std::vector<Pt>& seeds, float D) {
    Response r;
    int rad = std::max(3, (int)std::lround(0.5f * D));
    int sz = 2 * rad + 1;
    std::vector<float> T((size_t)sz * sz, 0.f);
    int used = 0;
    for (const Pt& p : seeds) {
        int cx = (int)std::lround(p.x), cy = (int)std::lround(p.y);
        if (cx - rad < 0 || cy - rad < 0 || cx + rad >= N.w || cy + rad >= N.h) continue;
        for (int dy = -rad; dy <= rad; ++dy)
            for (int dx = -rad; dx <= rad; ++dx) T[(size_t)(dy + rad) * sz + dx + rad] += N(cx + dx, cy + dy);
        ++used;
    }
    r.R = Img(N.w, N.h);
    if (used < 5) {
        r.noise = 1;
        return r;
    }
    double mean = 0;
    for (float v : T) mean += v;
    mean /= T.size();
    double norm = 0;
    for (float& v : T) {
        v = (float)(v / used - mean);
        norm += v * v;
    }
    norm = std::sqrt(norm) + 1e-6;
    for (float& v : T) v = (float)(v / norm);
    for (int y = rad; y < N.h - rad; ++y) {
        float* out = &r.R.d[(size_t)y * N.w];
        for (int dy = -rad; dy <= rad; ++dy) {
            const float* in = &N.d[(size_t)(y + dy) * N.w];
            const float* t = &T[(size_t)(dy + rad) * sz];
            for (int x = rad; x < N.w - rad; ++x) {
                const float* ii = in + x - rad;
                float a = 0;
                for (int k = 0; k < sz; ++k) a += t[k] * ii[k];
                out[x] += a;
            }
        }
    }
    r.noise = madNoise(r.R.d);
    r.isotropic = true;
    r.lx = 1;
    r.ly = 0;
    return r;
}

std::vector<Pt> strongest(const std::vector<Pt>& pts, size_t n) {
    std::vector<Pt> v = pts;
    std::sort(v.begin(), v.end(), [](const Pt& a, const Pt& b) { return a.v > b.v; });
    if (v.size() > n) v.resize(n);
    return v;
}

// ---------------------------------------------------------------- grid fitting

struct RowFit {
    std::vector<int> idx;
    double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
    float lastx = 0, lasty = 0, xmin = 1e9f, xmax = -1e9f;
    float a = 0, b = 0;  // y = a + b*x
    void add(int i, float x, float y) {
        idx.push_back(i);
        n += 1;
        sx += x;
        sy += y;
        sxx += x * x;
        sxy += x * y;
        lastx = x;
        lasty = y;
        xmin = std::min(xmin, x);
        xmax = std::max(xmax, x);
        refit();
    }
    void refit() {
        double den = n * sxx - sx * sx;
        if (n >= 2 && den > 1e-6 && (xmax - xmin) > 1e-3) {
            b = (float)((n * sxy - sx * sy) / den);
            b = std::max(-0.12f, std::min(0.12f, b));
            a = (float)((sy - b * sx) / n);
        } else {
            b = 0;
            a = (float)(sy / n);
        }
    }
    float yAt(float x) const { return a + b * x; }
};

struct LineGroup {
    int rows[3] = {-1, -1, -1};  // row index for dot rows 1-2-3 (top, middle, bottom)
    float top = 0;               // y of top row at line centre
    float xmid = 0;
};

GridResult fitOrientation(const std::vector<Pt>& P, float theta, float D, int group, const Response& resp, float sigma, int sign) {
    GridResult res;
    res.group = group;
    res.dotCount = (int)P.size();
    float c = std::cos(theta), s = std::sin(theta);
    struct Q {
        float x, y;
        int id;
    };
    std::vector<Q> q(P.size());
    for (size_t i = 0; i < P.size(); ++i) q[i] = {P[i].x * c + P[i].y * s, -P[i].x * s + P[i].y * c, (int)i};
    std::sort(q.begin(), q.end(), [](const Q& a, const Q& b) { return a.x < b.x; });

    // 1. Chain dots into rows, following slow changes in slope.
    std::vector<RowFit> rows;
    for (const Q& p : q) {
        int best = -1;
        float bestErr = 0.33f * D;
        for (size_t r = 0; r < rows.size(); ++r) {
            float gap = p.x - rows[r].lastx;
            if (gap < 0.55f * D || gap > 14 * D) continue;
            float pred = rows[r].n >= 2 ? rows[r].yAt(p.x) : rows[r].lasty;
            float err = std::fabs(p.y - pred);
            if (err < bestErr) {
                bestErr = err;
                best = (int)r;
            }
        }
        if (best < 0) {
            rows.emplace_back();
            best = (int)rows.size() - 1;
        }
        rows[best].add(p.id, p.x, p.y);
    }
    // Map point id -> rotated coordinates.
    std::vector<float> rx(P.size()), ry(P.size());
    for (const Q& p : q) {
        rx[p.id] = p.x;
        ry[p.id] = p.y;
    }
    // 2. Merge row fragments that line up.
    std::sort(rows.begin(), rows.end(), [](const RowFit& a, const RowFit& b) { return a.n > b.n; });
    std::vector<bool> dead(rows.size(), false);
    for (size_t i = 0; i < rows.size(); ++i) {
        if (dead[i]) continue;
        for (size_t j = i + 1; j < rows.size(); ++j) {
            if (dead[j]) continue;
            RowFit& A = rows[i];
            RowFit& B = rows[j];
            bool overlap = !(B.xmax < A.xmin - 0.5f * D || B.xmin > A.xmax + 0.5f * D);
            if (overlap) continue;
            float gap = B.xmin > A.xmax ? B.xmin - A.xmax : A.xmin - B.xmax;
            if (gap > 30 * D) continue;
            bool ok = true;
            for (int id : B.idx)
                if (std::fabs(ry[id] - A.yAt(rx[id])) > 0.3f * D) {
                    ok = false;
                    break;
                }
            if (!ok) continue;
            for (int id : B.idx) A.add(id, rx[id], ry[id]);
            dead[j] = true;
        }
    }
    std::vector<RowFit> R;
    for (size_t i = 0; i < rows.size(); ++i)
        if (!dead[i]) R.push_back(rows[i]);
    if (R.empty()) return res;
    auto ymid = [&](const RowFit& r) { return r.yAt(0.5f * (r.xmin + r.xmax)); };
    std::sort(R.begin(), R.end(), [&](const RowFit& a, const RowFit& b) { return ymid(a) < ymid(b); });

    // 3. Link vertically adjacent rows that are one dot apart (same braille line).
    int nr = (int)R.size();
    auto vdist = [&](int a, int b, float& ov) {
        float lo = std::max(R[a].xmin, R[b].xmin), hi = std::min(R[a].xmax, R[b].xmax);
        ov = hi - lo;
        float xm = ov > 0 ? 0.5f * (lo + hi) : 0.5f * (0.5f * (R[a].xmin + R[a].xmax) + 0.5f * (R[b].xmin + R[b].xmax));
        return R[b].yAt(xm) - R[a].yAt(xm);
    };
    std::vector<int> below(nr, -1), above(nr, -1);
    std::vector<float> belowErr(nr, 1e9f);
    for (int a = 0; a < nr; ++a)
        for (int b = 0; b < nr; ++b) {
            if (a == b) continue;
            float ov;
            float dv = vdist(a, b, ov);
            if (ov < -2 * D) continue;
            if (dv < 0.7f * D || dv > 1.35f * D) continue;
            float e = std::fabs(dv - D) - 0.02f * std::min(ov, 20 * D) / D;
            if (e < belowErr[a]) {
                belowErr[a] = e;
                below[a] = b;
            }
        }
    for (int a = 0; a < nr; ++a)
        if (below[a] >= 0) {
            int b = below[a];
            if (above[b] < 0)
                above[b] = a;
            else {
                // keep the better link
                if (belowErr[a] < belowErr[above[b]]) {
                    below[above[b]] = -1;
                    above[b] = a;
                } else
                    below[a] = -1;
            }
        }
    std::vector<std::vector<int>> chains;
    for (int a = 0; a < nr; ++a) {
        if (above[a] >= 0) continue;
        std::vector<int> ch;
        for (int x = a; x >= 0 && ch.size() < 8; x = below[x]) ch.push_back(x);
        while (ch.size() > 3) {  // too long: split off three rows at a time
            chains.push_back({ch[0], ch[1], ch[2]});
            ch.erase(ch.begin(), ch.begin() + 3);
        }
        chains.push_back(ch);
    }
    // 4. Use complete lines (3 rows) to learn the line pitch, then place partial lines.
    std::vector<LineGroup> lines;
    std::vector<int> fullIdx;
    for (auto& ch : chains) {
        LineGroup lg;
        float x0 = 1e9f, x1 = -1e9f;
        for (int r : ch) {
            x0 = std::min(x0, R[r].xmin);
            x1 = std::max(x1, R[r].xmax);
        }
        lg.xmid = 0.5f * (x0 + x1);
        if (ch.size() == 3) {
            for (int j = 0; j < 3; ++j) lg.rows[j] = ch[j];
            lg.top = R[ch[0]].yAt(lg.xmid);
            fullIdx.push_back((int)lines.size());
        } else {
            for (size_t j = 0; j < ch.size(); ++j) lg.rows[j] = ch[j];
            lg.top = R[ch[0]].yAt(lg.xmid);
            lg.top = -1e9f;  // marks "needs placement"; true top stored below
        }
        lines.push_back(lg);
    }
    float Lp = 4.06f * D;
    {
        std::vector<float> tops;
        for (int i : fullIdx) tops.push_back(lines[i].top);
        std::sort(tops.begin(), tops.end());
        std::vector<float> est;
        for (size_t i = 1; i < tops.size(); ++i) {
            float dlt = tops[i] - tops[i - 1];
            int k = (int)std::lround(dlt / Lp);
            if (k >= 1 && k <= 3) est.push_back(dlt / k);
        }
        if (est.size() >= 2) {
            float m = median(est);
            if (m > 3.0f * D && m < 7.0f * D) Lp = m;
        }
    }
    for (size_t li = 0; li < lines.size(); ++li) {
        LineGroup& lg = lines[li];
        if (lg.top > -1e8f) continue;
        std::vector<int> ch;
        for (int j = 0; j < 3; ++j)
            if (lg.rows[j] >= 0) ch.push_back(lg.rows[j]);
        float y0 = R[ch[0]].yAt(lg.xmid);
        int bestJ = 0;
        if (!fullIdx.empty()) {
            // nearest complete line
            int nf = -1;
            float bd = 1e9f;
            for (int i : fullIdx) {
                float dd = std::fabs(lines[i].top - y0) + 0.1f * std::fabs(lines[i].xmid - lg.xmid);
                if (dd < bd) {
                    bd = dd;
                    nf = i;
                }
            }
            float ref = R[lines[nf].rows[0]].yAt(lg.xmid);
            float bestE = 1e9f;
            for (int j0 = 0; j0 + (int)ch.size() <= 3; ++j0) {
                float top = y0 - j0 * D;
                float k = (top - ref) / Lp;
                float e = std::fabs(k - std::round(k)) * Lp;
                if (e < bestE) {
                    bestE = e;
                    bestJ = j0;
                }
            }
        } else if (ch.size() == 1) {
            bestJ = 0;
        }
        if (!fullIdx.empty()) {
            // must sit on the line lattice, otherwise it is print or noise between lines
            float ref = 0, bd = 1e9f;
            for (int i : fullIdx) {
                float dd = std::fabs(lines[i].top - y0);
                if (dd < bd) {
                    bd = dd;
                    ref = R[lines[i].rows[0]].yAt(lg.xmid);
                }
            }
            float k = (y0 - bestJ * D - ref) / Lp;
            if (std::fabs(k - std::round(k)) * Lp > 0.45f * D) {
                lg.top = -2e9f;  // drop
                continue;
            }
        }
        int tmp[3] = {-1, -1, -1};
        for (size_t j = 0; j < ch.size(); ++j) tmp[bestJ + j] = ch[j];
        for (int j = 0; j < 3; ++j) lg.rows[j] = tmp[j];
        lg.top = y0 - bestJ * D;
    }
    lines.erase(std::remove_if(lines.begin(), lines.end(), [](const LineGroup& l) { return l.top < -1.5e9f; }), lines.end());
    // Merge partial lines that turned out to be the same braille line (e.g. rows 1 and 3).
    std::sort(lines.begin(), lines.end(), [](const LineGroup& a, const LineGroup& b) { return a.top < b.top; });
    for (size_t i = 0; i < lines.size(); ++i) {
        for (size_t j = i + 1; j < lines.size(); ++j) {
            if (std::fabs(lines[j].top - lines[i].top) > 0.45f * D) break;
            bool clash = false;
            for (int k = 0; k < 3; ++k)
                if (lines[i].rows[k] >= 0 && lines[j].rows[k] >= 0) clash = true;
            if (clash) continue;
            for (int k = 0; k < 3; ++k)
                if (lines[j].rows[k] >= 0) lines[i].rows[k] = lines[j].rows[k];
            lines.erase(lines.begin() + j);
            --j;
        }
    }

    // 5. Horizontal: columns, dot pitch inside a cell and cell pitch.
    struct Col {
        float x;
        std::vector<std::pair<int, int>> dots;  // (point id, row j)
    };
    std::vector<std::vector<Col>> lineCols(lines.size());
    std::vector<float> pairGaps;
    for (size_t li = 0; li < lines.size(); ++li) {
        std::vector<std::pair<float, std::pair<int, int>>> pts;
        for (int j = 0; j < 3; ++j) {
            int r = lines[li].rows[j];
            if (r < 0) continue;
            for (int id : R[r].idx) pts.push_back({rx[id], {id, j}});
        }
        std::sort(pts.begin(), pts.end());
        std::vector<Col>& cols = lineCols[li];
        for (auto& p : pts) {
            if (!cols.empty() && p.first - cols.back().x < 0.42f * D) {
                Col& cl = cols.back();
                float n = (float)cl.dots.size();
                cl.x = (cl.x * n + p.first) / (n + 1);
                cl.dots.push_back(p.second);
            } else {
                cols.push_back({p.first, {p.second}});
            }
        }
        for (size_t k = 1; k < cols.size(); ++k) {
            float g = cols[k].x - cols[k - 1].x;
            if (g > 0.7f * D && g < 1.3f * D) pairGaps.push_back(g);
        }
    }
    float dh = pairGaps.size() >= 3 ? median(pairGaps) : D;
    float C = 2.45f * dh;
    {
        std::vector<float> est;
        for (auto& cols : lineCols) {
            float prevLeft = -1e9f;
            for (size_t k = 1; k < cols.size(); ++k) {
                float g = cols[k].x - cols[k - 1].x;
                if (g > 0.75f * dh && g < 1.22f * dh) {
                    float left = cols[k - 1].x;
                    if (prevLeft > -1e8f) {
                        float dl = left - prevLeft;
                        int n = (int)std::lround(dl / C);
                        if (n >= 1 && n <= 3) est.push_back(dl / n);
                    }
                    prevLeft = left;
                }
            }
        }
        if (est.size() >= 3) {
            float m = median(est);
            if (m > 2.0f * dh && m < 3.0f * dh) C = m;
        }
    }

#ifdef BE_DEBUG
    if (getenv("BE_TRACE")) fprintf(stderr, "theta=%.1f D=%.1f rows=%zu chains=%zu lines=%zu full=%zu Lp=%.1f dh=%.1f C=%.1f\n", theta * 180 / kPi, D, R.size(), chains.size(), lines.size(), fullIdx.size(), Lp, dh, C);
#endif
    // 6. Assign columns to cells, anchored on confident left/right pairs.
    struct LineOut {
        float top;
        CellLine cells;
        int dots;
    };
    std::vector<LineOut> outLines;
    float noise = resp.noise;
    std::vector<float> strengths;
    for (auto& p : P) strengths.push_back(p.v);
    float lowThr = std::max(2.0f, 0.3f * median(strengths));
    std::vector<Pt> foundSlots;
    // elliptical neighbourhood used to make sure a sampled dot is a real peak, not a side lobe
    float along = resp.isotropic ? 1.8f * sigma : 2.7f * sigma, across = resp.isotropic ? 1.8f * sigma : 1.5f * sigma;
    auto isPeak = [&](float x, float y, float v) {
        int rad = (int)std::ceil(along);
        for (int dy = -rad; dy <= rad; ++dy)
            for (int dx = -rad; dx <= rad; ++dx) {
                float ul = dx * resp.lx + dy * resp.ly, up = -dx * resp.ly + dy * resp.lx;
                if ((ul * ul) / (along * along) + (up * up) / (across * across) > 1.f) continue;
                if (std::fabs(resp.R.at(x + dx, y + dy)) > v * kLobe) return false;
            }
        return true;
    };
    // sample the dot response near a predicted position (rotated coords)
    // Sample the dot response near a predicted position (rotated coords). On success the
    // refined position (rotated coords) is returned in ox/oy.
    std::map<long long, std::vector<int>> pgrid;
    float pcs = 0.5f * D;
    auto pkey = [&](int gx, int gy) { return ((long long)gx << 32) ^ (unsigned)gy; };
    if (resp.R.w == 0)
        for (size_t i = 0; i < P.size(); ++i) pgrid[pkey((int)std::floor(rx[i] / pcs), (int)std::floor(ry[i] / pcs))].push_back((int)i);
    auto sample = [&](float xr, float yr, bool record, float* ox, float* oy) {
        if (resp.R.w == 0) {
            int gx = (int)std::floor(xr / pcs), gy = (int)std::floor(yr / pcs);
            float bd = 0.33f * D;
            int bi = -1;
            for (int a2 = -1; a2 <= 1; ++a2)
                for (int b2 = -1; b2 <= 1; ++b2) {
                    auto it = pgrid.find(pkey(gx + a2, gy + b2));
                    if (it == pgrid.end()) continue;
                    for (int j : it->second) {
                        float dd = std::hypot(rx[j] - xr, ry[j] - yr);
                        if (dd < bd) {
                            bd = dd;
                            bi = j;
                        }
                    }
                }
            if (ox) *ox = bi >= 0 ? rx[bi] : xr;
            if (oy) *oy = bi >= 0 ? ry[bi] : yr;
            if (bi >= 0 && record) foundSlots.push_back(P[bi]);
#ifdef BE_DEBUG
            if (record) g_debug.slots.push_back({xr * c - yr * s, xr * s + yr * c, bi >= 0 ? 1.f : 0.f, group});
#endif
            return bi >= 0;
        }
        float best = -1e9f, bx = 0, by = 0, brx = 0, bry = 0;
        float rad = 0.25f * D;
        for (int iy = -2; iy <= 2; ++iy)
            for (int ix = -2; ix <= 2; ++ix) {
                float ax = xr + ix * rad / 2, ay = yr + iy * rad / 2;
                float X = ax * c - ay * s, Y = ax * s + ay * c;
                float v = sign * resp.R.at(X, Y);
                if (v > best) {
                    best = v;
                    bx = X;
                    by = Y;
                    brx = ax;
                    bry = ay;
                }
            }
        bool ok = best / noise >= lowThr && isPeak(bx, by, best);
        if (ok && record) foundSlots.push_back({bx, by, best});
        if (ox) *ox = brx;
        if (oy) *oy = bry;
#ifdef BE_DEBUG
        if (record) {
            float X0 = xr * c - yr * s, Y0 = xr * s + yr * c;
            g_debug.slots.push_back({X0, Y0, ok ? 1.f : 0.f, group});
        }
#endif
        return ok;
    };
    for (size_t li = 0; li < lines.size(); ++li) {
        std::vector<Col>& cols = lineCols[li];
        if (cols.empty()) continue;
        int lineDots = 0;
        for (auto& cl : cols) lineDots += (int)cl.dots.size();
        // Lattice search: columns sit at x0 + k*Cl and x0 + k*Cl + dhl.
        float bestSc = -1, bx0 = cols[0].x, bC = C, bdh = dh;
        float sig = 0.14f * D;
        for (int ic = -6; ic <= 6; ++ic) {
            float Cl = C * (1 + 0.015f * ic);
            for (int id = -3; id <= 3; ++id) {
                float dhl = dh * (1 + 0.04f * id);
                if (dhl > 0.6f * Cl) continue;
                for (int ip = 0; ip < 48; ++ip) {
                    float x0 = cols[0].x - Cl + Cl * ip / 48.f;
                    float sc = 0;
                    for (auto& cl : cols) {
                        float u = cl.x - x0;
                        float k = std::floor(u / Cl);
                        float r = u - k * Cl;  // 0..Cl
                        float d1 = std::min(r, Cl - r), d2 = std::fabs(r - dhl);
                        float dd = std::min(d1, d2);
                        sc += cl.dots.size() * std::exp(-dd * dd / (2 * sig * sig));
                    }
                    if (sc > bestSc) {
                        bestSc = sc;
                        bx0 = x0;
                        bC = Cl;
                        bdh = dhl;
                    }
                }
            }
        }
        int kmin = 1 << 30, kmax = -(1 << 30);
        for (auto& cl : cols) {
            float u = (cl.x - bx0) / bC;
            int kl = (int)std::lround(u), kr = (int)std::lround(u - bdh / bC);
            float el = std::fabs(cl.x - (bx0 + kl * bC)), er = std::fabs(cl.x - (bx0 + kr * bC + bdh));
            int k = el <= er ? kl : kr;
            kmin = std::min(kmin, k);
            kmax = std::max(kmax, k);
        }
        if (kmax - kmin > 300) continue;
        res.assigned += lineDots;
        double kc = 0.5 * (kmin + kmax);
        double A[3] = {bx0 + bC * kc, bC, 0};
        float dhl = bdh;
        float rowOff[3] = {0, 0, 0};
        auto rowY = [&](int j, float x) {
            int r = lines[li].rows[j];
            if (r >= 0) return R[r].yAt(x) + rowOff[j];
            for (int k = 0; k < 3; ++k)
                if (lines[li].rows[k] >= 0) return R[lines[li].rows[k]].yAt(x) + (j - k) * D + rowOff[j];
            return lines[li].top + j * D + rowOff[j];
        };
        auto colX = [&](int k, int side) {
            double kk = k - kc;
            return (float)(A[0] + A[1] * kk + A[2] * kk * kk) + side * dhl;
        };
        // Pass 1: sample, then refit the column model and row offsets from what was found.
        {
            std::vector<double> ks, xs;
            double dyS[3] = {0, 0, 0};
            int dyN[3] = {0, 0, 0};
            double dhS = 0;
            int dhN = 0;
            for (int k = kmin; k <= kmax; ++k) {
                float fx[2][3];
                bool fok[2][3];
                for (int side = 0; side < 2; ++side)
                    for (int j = 0; j < 3; ++j) {
                        float px = colX(k, side), py = rowY(j, px), ox, oy;
                        fok[side][j] = sample(px, py, false, &ox, &oy);
                        fx[side][j] = ox;
                        if (fok[side][j]) {
                            ks.push_back(k);
                            xs.push_back(ox - side * dhl);
                            dyS[j] += oy - py;
                            dyN[j]++;
                        }
                    }
                for (int j = 0; j < 3; ++j)
                    if (fok[0][j] && fok[1][j]) {
                        dhS += fx[1][j] - fx[0][j];
                        ++dhN;
                    }
            }
            if (dhN >= 3) {
                float m = (float)(dhS / dhN);
                if (m > 0.75f * dh && m < 1.25f * dh) dhl = m;
            }
            for (int j = 0; j < 3; ++j)
                if (dyN[j] >= 2) rowOff[j] = (float)(dyS[j] / dyN[j]);
            int nterm = (kmax - kmin >= 10 && ks.size() >= 10) ? 3 : (ks.size() >= 3 ? 2 : 0);
            if (nterm) {
                double M[3][4] = {{0}};
                for (size_t i = 0; i < ks.size(); ++i) {
                    double kk = ks[i] - kc;
                    double bas[3] = {1, kk, kk * kk};
                    for (int r = 0; r < nterm; ++r) {
                        for (int q = 0; q < nterm; ++q) M[r][q] += bas[r] * bas[q];
                        M[r][3] += bas[r] * xs[i];
                    }
                }
                bool okSolve = true;
                for (int i = 0; i < nterm && okSolve; ++i) {
                    int piv = i;
                    for (int r = i + 1; r < nterm; ++r)
                        if (std::fabs(M[r][i]) > std::fabs(M[piv][i])) piv = r;
                    for (int q = 0; q < 4; ++q) std::swap(M[i][q], M[piv][q]);
                    if (std::fabs(M[i][i]) < 1e-9) {
                        okSolve = false;
                        break;
                    }
                    for (int r = 0; r < nterm; ++r) {
                        if (r == i) continue;
                        double f2 = M[r][i] / M[i][i];
                        for (int q = i; q < 4; ++q) M[r][q] -= f2 * M[i][q];
                    }
                }
                if (okSolve) {
                    double nA[3] = {0, 0, 0};
                    for (int i = 0; i < nterm; ++i) nA[i] = M[i][3] / M[i][i];
                    if (std::fabs(nA[1] - bC) < 0.1 * bC && std::fabs(nA[2]) * (kmax - kc) * (kmax - kc) < 0.5 * D) {
                        A[0] = nA[0];
                        A[1] = nA[1];
                        A[2] = nA[2];
                    }
                }
            }
        }
        LineOut lo;
        lo.top = lines[li].top;
        lo.dots = 0;
        for (int k = kmin; k <= kmax; ++k) {
            uint8_t bits = 0;
            for (int side = 0; side < 2; ++side)
                for (int j = 0; j < 3; ++j) {
                    float px = colX(k, side);
                    if (sample(px, rowY(j, px), true, nullptr, nullptr)) bits |= (uint8_t)(1 << (side * 3 + j));
                }
            lo.cells.push_back(bits);
            for (int j = 0; j < 6; ++j)
                if (bits & (1 << j)) ++lo.dots;
        }
        // trim blanks
        while (!lo.cells.empty() && lo.cells.back() == 0) lo.cells.pop_back();
        size_t f0 = 0;
        while (f0 < lo.cells.size() && lo.cells[f0] == 0) ++f0;
        lo.cells.erase(lo.cells.begin(), lo.cells.begin() + f0);
        int nonblank = 0;
        for (auto cc : lo.cells)
            if (cc) ++nonblank;
        if (lo.dots < 3 || nonblank < 1) continue;
        if (!fullIdx.empty()) {
            uint8_t rowsUsed = 0;
            for (auto cc : lo.cells) rowsUsed |= (uint8_t)((cc | (cc >> 3)) & 7);
            if (rowsUsed == 1 || rowsUsed == 2 || rowsUsed == 4) continue;  // a single row of marks is not braille text
        }
        if (nonblank == 1 && lo.dots < 4) continue;
        outLines.push_back(lo);
    }
    std::sort(outLines.begin(), outLines.end(), [](const LineOut& a, const LineOut& b) { return a.top < b.top; });
    for (auto& lo : outLines) res.lines.push_back(lo.cells);
    // How many detected dots are explained by dots read from the grid.
    {
        std::vector<Pt> all = P;
        size_t nP = all.size();
        all.insert(all.end(), foundSlots.begin(), foundSlots.end());
        float cs2 = 0.35f * D;
        std::map<long long, std::vector<int>> grid;
        auto key = [&](int gx, int gy) { return ((long long)gx << 32) ^ (unsigned)gy; };
        for (size_t i = nP; i < all.size(); ++i) grid[key((int)std::floor(all[i].x / cs2), (int)std::floor(all[i].y / cs2))].push_back((int)i);
        int expl = 0;
        for (size_t i = 0; i < nP; ++i) {
            int gx = (int)std::floor(all[i].x / cs2), gy = (int)std::floor(all[i].y / cs2);
            bool hit = false;
            for (int a2 = -1; a2 <= 1 && !hit; ++a2)
                for (int b2 = -1; b2 <= 1 && !hit; ++b2) {
                    auto it = grid.find(key(gx + a2, gy + b2));
                    if (it == grid.end()) continue;
                    for (int j : it->second) {
                        float dx = all[j].x - all[i].x, dy = all[j].y - all[i].y;
                        if (dx * dx + dy * dy < cs2 * cs2) {
                            hit = true;
                            break;
                        }
                    }
                }
            if (hit) ++expl;
        }
        res.assigned = expl;
    }
    res.structure = res.dotCount ? (float)res.assigned / res.dotCount : 0;
    return res;
}

GridResult fitGrid(const std::vector<Pt>& P, int group, const Response& resp, float sigma, int sign, float D0) {
    GridResult empty;
    empty.group = group;
    empty.dotCount = (int)P.size();
    if (P.size() < 3) return empty;
    std::vector<int> nn;
    std::vector<float> nd = nnDist(P, 60.f, &nn);
    std::vector<float> valid;
    for (float v : nd)
        if (v > 0 && (D0 <= 0 || (v > 0.75f * D0 && v < 1.3f * D0))) valid.push_back(v);
    if (valid.size() < 3) {
        if (D0 <= 0) return empty;
        valid.push_back(D0);
    }
    float D = median(valid);
    // Dominant lattice angle: the rotation at which dot rows line up best (sharpest
    // projection histogram). Searched over 90 degrees; the other axis is tried below.
    auto sharp = [&](float t) {
        float c = std::cos(t), s = std::sin(t);
        std::map<int, int> hist;
        for (auto& p : P) hist[(int)std::floor((-p.x * s + p.y * c) / (0.25f * D))]++;
        float sh = 0;
        for (auto& kv : hist) sh += (float)kv.second * kv.second;
        return sh;
    };
    float phi = 0, bestSh = -1;
    for (int k = -90; k < 90; ++k) {
        float t = k * 0.5f * kPi / 180.f;
        float sh = sharp(t);
        if (sh > bestSh) {
            bestSh = sh;
            phi = t;
        }
    }
    (void)nn;
    GridResult best = empty;
#ifdef BE_DEBUG
    size_t dbgStart = g_debug.slots.size();
#endif
    int hyp = -1;
    for (float base : {phi, phi + kPi / 2}) {
        ++hyp;
#ifdef BE_DEBUG
        if (getenv("BE_FORCE") && atoi(getenv("BE_FORCE")) != hyp) continue;
#endif
        // refine angle by row-histogram sharpness
        float bestT = base, bestS = -1;
        for (int k = -20; k <= 20; ++k) {
            float t = base + k * 0.1f * kPi / 180.f;
            float c = std::cos(t), s = std::sin(t);
            std::map<int, int> hist;
            for (auto& p : P) hist[(int)std::floor((-p.x * s + p.y * c) / (0.25f * D))]++;
            float sh = 0;
            for (auto& kv : hist) sh += (float)kv.second * kv.second;
            if (sh > bestS) {
                bestS = sh;
                bestT = t;
            }
        }
#ifdef BE_DEBUG
        size_t before = g_debug.slots.size();
#endif
        GridResult r = fitOrientation(P, bestT, D, group, resp, sigma, sign);
#ifdef BE_DEBUG
        if (getenv("BE_TRACE")) fprintf(stderr, "  hyp %d explained %d lines %zu\n", hyp, r.assigned, r.lines.size());
#endif
        if (r.assigned > best.assigned) {
            best = r;
#ifdef BE_DEBUG
            g_debug.slots.erase(g_debug.slots.begin() + (std::ptrdiff_t)dbgStart, g_debug.slots.begin() + (std::ptrdiff_t)before);
#endif
        } else {
#ifdef BE_DEBUG
            g_debug.slots.resize(before);
#endif
        }
    }
    return best;
}

}  // namespace

// ---------------------------------------------------------------- public API

FrameStats analyzeFrame(const uint8_t* gray, int w, int h, int stride) {
    FrameStats st;
    float scale = std::min(1.f, 640.f / std::max(w, h));
    Img I = loadScaled(gray, w, h, stride, scale);
    double sum = 0;
    int blown = 0;
    for (float v : I.d) {
        sum += v;
        if (v >= 250) ++blown;
    }
    st.brightness = (float)(sum / I.d.size());
    st.glare = (float)blown / I.d.size();
    double lap = 0;
    for (int y = 1; y < I.h - 1; ++y)
        for (int x = 1; x < I.w - 1; ++x) lap += std::fabs(4 * I(x, y) - I(x - 1, y) - I(x + 1, y) - I(x, y - 1) - I(x, y + 1));
    st.sharpness = (float)(lap / std::max(1, (I.w - 2) * (I.h - 2)));
    ScaleProbe pr = probeScales(I, {0.9f, 1.3f, 1.8f, 2.6f, 3.6f, 5.0f});
    if (pr.n > 0 && pr.q > 0.25f) {
        st.dotCount = (int)(pr.n * pr.q);
        st.dotSpacing = pr.D / I.w;
        st.contrast = pr.contrast;
        std::vector<float> xs, ys;
        for (auto& p : pr.pts) {
            xs.push_back(p.x);
            ys.push_back(p.y);
        }
        std::sort(xs.begin(), xs.end());
        std::sort(ys.begin(), ys.end());
        size_t lo = xs.size() / 50, hi = xs.size() - 1 - xs.size() / 50;
        st.coverL = xs[lo] / I.w;
        st.coverR = xs[hi] / I.w;
        st.coverT = ys[lo] / I.h;
        st.coverB = ys[hi] / I.h;
    }
    return st;
}

std::vector<GridResult> decode(const uint8_t* gray, int w, int h, int stride) {
    std::vector<GridResult> out;
    // Coarse pass to find the dot size.
    float s0 = std::min(1.f, 1000.f / std::max(w, h));
    Img I0 = loadScaled(gray, w, h, stride, s0);
    ScaleProbe pr = probeScales(I0, {0.8f, 1.1f, 1.5f, 2.0f, 2.8f, 3.8f, 5.2f, 7.0f});
    if (pr.n < 6) return out;
    // Fine pass at a scale where dots are ~12 px apart, blur matched to the dot size.
    const float targetD = 12.0f;
    float F = s0 * targetD / pr.D;
    float maxDim = std::max(w, h) * F;
    if (maxDim > 4200) F *= 4200 / maxDim;
    Img I = loadScaled(gray, w, h, stride, F);
    float s = (pr.D * F / s0) / kDotToSigma;
    Img N = normalise(I, s);
    Response rs = directional(N, s);
    std::vector<Pt> groups[2];
    std::vector<SPt> all = findPeaksBoth(rs, s, 3.0f);
    groups[0] = bySign(all, pr.sign);
    groups[1] = bySign(all, -pr.sign);
    float Dfine = pr.D * F / s0;
    if (kTemplate > 0.5f) {
        // Two rounds of template matching seeded from the strongest dots.
        std::vector<Pt> seeds = strongest(groups[0], 300);
        for (int it = 0; it < 2; ++it) {
            Response tr = templateResponse(N, seeds, Dfine);
            if (tr.noise <= 0 || tr.R.w == 0) break;
            std::vector<SPt> tall = findPeaksBoth(tr, s, 3.0f);
            std::vector<Pt> pos = bySign(tall, 1), neg = bySign(tall, -1);
            if (pos.size() < 6) break;
            rs = tr;
            groups[0] = pos;
            groups[1] = neg;
            seeds = strongest(pos, 300);
        }
    }
#ifdef BE_DEBUG
    g_debug = DebugInfo();
    g_debug.scale = F; g_debug.sigma = s; g_debug.lx = rs.lx; g_debug.ly = rs.ly; g_debug.D = pr.D * F / s0;
    for (int g = 0; g < 2; ++g) for (auto& p : groups[g]) g_debug.dots.push_back({p.x / F, p.y / F, p.v, g});
    g_debug.slots.clear();
#endif
    for (int g = 0; g < 2; ++g) {
        if (groups[g].size() < 3) continue;
        GridResult r = fitGrid(groups[g], g, rs, s, (kTemplate > 0.5f) ? (g == 0 ? 1 : -1) : (g == 0 ? pr.sign : -pr.sign), Dfine);
        if (!r.lines.empty()) out.push_back(r);
    }
    std::sort(out.begin(), out.end(), [](const GridResult& a, const GridResult& b) { return a.assigned > b.assigned; });
    return out;
}

std::vector<GridResult> decodePoints(const std::vector<std::pair<float, float>>& pts) {
    std::vector<Pt> P;
    for (auto& p : pts) P.push_back({p.first, p.second, 10.f});
    Response none;
    none.noise = 1;
    std::vector<GridResult> out;
    GridResult r = fitGrid(P, 0, none, 1.0f, 1, 0.f);
    if (!r.lines.empty()) out.push_back(r);
    return out;
}

CellLine rotateLine180(const CellLine& line) {
    CellLine r(line.rbegin(), line.rend());
    for (auto& c : r) {
        uint8_t o = 0;
        // dot1<->6, dot2<->5, dot3<->4
        if (c & 0x01) o |= 0x20;
        if (c & 0x02) o |= 0x10;
        if (c & 0x04) o |= 0x08;
        if (c & 0x08) o |= 0x04;
        if (c & 0x10) o |= 0x02;
        if (c & 0x20) o |= 0x01;
        c = o;
    }
    return r;
}

std::vector<CellLine> rotate180(const std::vector<CellLine>& lines) {
    std::vector<CellLine> r;
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) r.push_back(rotateLine180(*it));
    return r;
}

std::string toUnicodeBraille(const std::vector<CellLine>& lines) {
    std::string s;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i) s += '\n';
        for (uint8_t c : lines[i]) {
            unsigned cp = 0x2800 + c;
            s += (char)(0xE0 | (cp >> 12));
            s += (char)(0x80 | ((cp >> 6) & 0x3F));
            s += (char)(0x80 | (cp & 0x3F));
        }
    }
    return s;
}

}  // namespace be
