#include "reader.h"

#include <algorithm>
#include <cctype>
#include <fstream>

extern "C" {
#include "liblouis/liblouis.h"
}

namespace be {

namespace {

void appendUtf8(std::string& s, unsigned cp) {
    if (cp < 0x80) {
        s += (char)cp;
    } else if (cp < 0x800) {
        s += (char)(0xC0 | (cp >> 6));
        s += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        s += (char)(0xE0 | (cp >> 12));
        s += (char)(0x80 | ((cp >> 6) & 0x3F));
        s += (char)(0x80 | (cp & 0x3F));
    } else {
        s += (char)(0xF0 | (cp >> 18));
        s += (char)(0x80 | ((cp >> 12) & 0x3F));
        s += (char)(0x80 | ((cp >> 6) & 0x3F));
        s += (char)(0x80 | (cp & 0x3F));
    }
}

}  // namespace

bool Reader::init(const std::string& tablesDir, const std::string& wordsFile) {
    std::string dir = tablesDir;
    if (!dir.empty() && dir.back() != '/') dir += '/';
    g1_ = dir + "en-ueb-g1.ctb";
    g2_ = dir + "en-ueb-g2.ctb";
    words_.clear();
    std::ifstream f(wordsFile);
    std::string w;
    while (std::getline(f, w)) {
        while (!w.empty() && (w.back() == '\r' || w.back() == ' ')) w.pop_back();
        if (!w.empty()) words_.insert(w);
    }
    // Compile both tables now so the first read is quick.
    bool ok = lou_getTable(g1_.c_str()) != nullptr && lou_getTable(g2_.c_str()) != nullptr;
    return ok && !words_.empty();
}

std::string Reader::backTranslate(const std::vector<CellLine>& lines, bool contracted) {
    const std::string& table = contracted ? g2_ : g1_;
    std::string out;
    for (size_t li = 0; li < lines.size(); ++li) {
        const CellLine& line = lines[li];
        if (line.empty()) continue;
        std::vector<widechar> in;
        for (uint8_t c : line) in.push_back((widechar)(0x2800 + c));
        int inlen = (int)in.size();
        std::vector<widechar> buf(in.size() * 8 + 64);
        int outlen = (int)buf.size();
        if (!lou_backTranslateString(table.c_str(), in.data(), &inlen, buf.data(), &outlen, nullptr, nullptr, 0)) continue;
        if (!out.empty()) out += '\n';
        for (int i = 0; i < outlen; ++i) appendUtf8(out, buf[i]);
    }
    return out;
}

float Reader::scoreText(const std::string& text) const {
    float sel;
    return scoreText(text, &sel);
}

float Reader::scoreText(const std::string& text, float* selection) const {
    // Share of letters that belong to known words, minus a penalty for braille that
    // liblouis could not translate (shown as \123/) and for stray symbols.
    int good = 0, total = 0, junk = 0;
    std::string word;
    auto flush = [&]() {
        if (word.empty()) return;
        std::string w = word;
        if (w.size() > 2 && w.compare(w.size() - 2, 2, "'s") == 0) w.resize(w.size() - 2);
        while (!w.empty() && w.back() == '\'') w.pop_back();
        while (!w.empty() && w.front() == '\'') w.erase(w.begin());
        int n = (int)w.size();
        if (n > 0) {
            total += n;
            if (words_.count(w)) good += n;
            else if (n == 1 && (w == "a" || w == "i")) good += n;
        }
        word.clear();
    };
    for (unsigned char ch : text) {
        if (std::isalpha(ch) || ch == '\'') {
            word += (char)std::tolower(ch);
        } else {
            flush();
            if (ch == '\\' || ch == '/' || ch == '@' || ch == '^' || ch == '_' || ch >= 0x80) ++junk;
        }
    }
    flush();
    *selection = good - 0.6f * (total - good) - 2.0f * junk;
    if (total == 0) return 0;
    float s = (good - 2.0f * junk) / (float)total;
    return std::max(0.f, std::min(1.f, s));
}

ReadResult Reader::readGrid(const std::vector<GridResult>& grids, Grade grade) {
    ReadResult best;
    best.score = 0;
    float bestSel = -1e9f;
    for (size_t gi = 0; gi < grids.size(); ++gi) {
        for (int rot = 0; rot < 2; ++rot) {
            std::vector<CellLine> lines = rot ? rotate180(grids[gi].lines) : grids[gi].lines;
            for (int con = 0; con < 2; ++con) {
                bool contracted = con == 0;
                if (grade == Grade::Contracted && !contracted) continue;
                if (grade == Grade::Uncontracted && contracted) continue;
                std::string text = backTranslate(lines, contracted);
                float sel;
                float sc = scoreText(text, &sel);
                // Most braille is contracted; uncontracted must clearly win.
                if (grade == Grade::Auto && !contracted) sel *= 0.9f;
                if (sel > bestSel) {
                    bestSel = sel;
                    best.score = sc;
                    best.text = text;
                    best.braille = toUnicodeBraille(lines);
                    best.contracted = contracted;
                    best.upsideDown = rot == 1;
                    best.backSide = grids[gi].group == 1;
                    best.dots = grids[gi].assigned;
                    int cells = 0;
                    for (auto& l : lines) cells += (int)l.size();
                    best.cells = cells;
                }
            }
        }
    }
    return best;
}

ReadResult Reader::read(const uint8_t* gray, int w, int h, int stride, Grade grade) {
    return readGrid(decode(gray, w, h, stride), grade);
}

}  // namespace be
