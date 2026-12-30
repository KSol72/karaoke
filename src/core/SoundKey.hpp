#pragma once

#include <string>
#include <string_view>

// Compares words by how they sound and not by how they are spelled.
// No Geometry Dash or Geode code in here.

namespace karaoke {
    // "Don't!" -> "don't"
    std::string normalizeWord(std::string_view word);

    // The same for words that sound alike: "too" and "two", "whole" and "hole", "singin" and "singing".
    // Never empty, except for an empty word.
    std::string soundKey(std::string const& normalized);

    // Whether two sound keys are almost the same: "gonna" and "gunna".
    // At most a third of the longer one may be different (Levenshtein distance).
    bool soundsSimilar(std::string const& a, std::string const& b);
}
