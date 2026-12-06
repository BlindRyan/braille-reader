// Braille camera recognition engine.
// Finds embossed braille dots from the shadows they cast, works out which dots are
// raised (front of the page) and which are dents (the back side showing through),
// fits the braille cell grid and returns lines of 6-dot cells.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace be {

// Bits: dot1 = 0x01, dot2 = 0x02, dot3 = 0x04, dot4 = 0x08, dot5 = 0x10, dot6 = 0x20.
// 0 is a blank cell (space). Same encoding as Unicode braille (U+2800 + bits).
using CellLine = std::vector<uint8_t>;

struct FrameStats {
    float brightness = 0;   // mean grey level 0..255
    float glare = 0;        // fraction of pixels that are blown out
    int dotCount = 0;       // dots found in the strongest group
    float dotSpacing = 0;   // dot-to-dot distance as a fraction of image width (0 if unknown)
    float contrast = 0;     // how clearly the dots stand out from paper texture
    float sharpness = 0;    // focus measure
    float coverL = 0, coverT = 0, coverR = 0, coverB = 0;  // dot bounding box, 0..1
};

struct GridResult {
    std::vector<CellLine> lines;
    int dotCount = 0;           // dots in this group
    int assigned = 0;           // dots that landed on the cell grid
    float structure = 0;        // 0..1, how well the grid fits
    int group = 0;              // 0 = stronger polarity group, 1 = opposite polarity
};

// Fast analysis for camera guidance (call on a small frame, e.g. 640 px wide).
FrameStats analyzeFrame(const uint8_t* gray, int w, int h, int stride);

// Full decode. Returns up to two results (one per dot polarity), best structure first.
std::vector<GridResult> decode(const uint8_t* gray, int w, int h, int stride);

// Decode from already-detected dot centres (e.g. from a neural dot detector), in pixels.
std::vector<GridResult> decodePoints(const std::vector<std::pair<float, float>>& pts);

// Helpers for orientation handling.
CellLine rotateLine180(const CellLine& line);
std::vector<CellLine> rotate180(const std::vector<CellLine>& lines);
std::string toUnicodeBraille(const std::vector<CellLine>& lines);  // UTF-8, lines joined by '\n'

}  // namespace be

#ifdef BE_DEBUG
namespace be {
struct DebugDot { float x, y, v; int group; };
struct DebugInfo { std::vector<DebugDot> dots, slots; float scale = 0, sigma = 0, lx = 0, ly = 0; float D = 0; };
extern DebugInfo g_debug;
}
#endif
