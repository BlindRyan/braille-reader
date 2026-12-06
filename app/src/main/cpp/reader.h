// Turns braille cells into text with liblouis, using an English word list to pick
// the most sensible reading: which side of the page, which way up, and whether the
// braille is contracted (UEB grade 2) or uncontracted (grade 1).
#pragma once
#include <string>
#include <unordered_set>
#include <vector>

#include "braille_engine.h"

namespace be {

enum class Grade { Auto = 0, Contracted = 1, Uncontracted = 2 };

struct ReadResult {
    std::string text;        // what to speak
    std::string braille;     // Unicode braille of the chosen reading
    bool contracted = true;
    bool upsideDown = false;
    bool backSide = false;   // read from the dents (paper seen from behind)
    int dots = 0;
    int cells = 0;
    float score = 0;         // 0..1, share of letters that form known words
};

class Reader {
public:
    // tablesDir holds en-ueb-g1.ctb, en-ueb-g2.ctb and their includes.
    bool init(const std::string& tablesDir, const std::string& wordsFile);
    ReadResult read(const uint8_t* gray, int w, int h, int stride, Grade grade);
    ReadResult readGrid(const std::vector<GridResult>& grids, Grade grade);
    std::string backTranslate(const std::vector<CellLine>& lines, bool contracted);
    float scoreText(const std::string& text) const;
    float scoreText(const std::string& text, float* selection) const;

private:
    std::string g1_, g2_;
    std::unordered_set<std::string> words_;
};

}  // namespace be
