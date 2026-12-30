#include "SoundKey.hpp"

#include <algorithm>
#include <vector>

namespace karaoke {
    std::string normalizeWord(std::string_view word) {
        std::string out;
        for (size_t i = 0; i < word.size(); i++) {
            unsigned char c = word[i];
            // UTF-8 curly apostrophe
            if (c == 0xE2 && i + 2 < word.size() && (unsigned char)word[i + 1] == 0x80 &&
                (unsigned char)word[i + 2] == 0x99) {
                out += '\'';
                i += 2;
            }
            else if (c >= 'A' && c <= 'Z') out += (char)(c + 32);
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '\'') out += (char)c;
        }
        while (!out.empty() && out.front() == '\'') out.erase(out.begin());
        while (!out.empty() && out.back() == '\'') out.pop_back();
        return out;
    }

    namespace {
        struct Respelling {
            std::string_view word, like;
        };

        // Common words that no spelling rule gets right, written the way they sound.
        constexpr Respelling kIrregular[] = {
            // Not spoken like they are spelled
            { "to", "too" }, { "two", "too" }, { "do", "doo" }, { "who", "hoo" }, { "whose", "hoos" }, { "you", "yoo" }, { "through", "throo" },
            { "one", "won" }, { "son", "sun" }, { "eye", "i" }, { "been", "bin" }, { "of", "ov" }, { "are", "ar" }, { "were", "wur" },
            { "there", "their" }, { "where", "wair" }, { "wear", "wair" }, { "now", "nou" }, { "how", "hou" },
            // Short forms that sound almost the same when they are sung
            { "our", "ar" }, { "hour", "ar" }, { "an", "and" }, { "ya", "yoo" }, { "yah", "yeah" }, { "cuz", "because" }, { "cause", "because" }, { "you're", "your" }, { "im", "i'm" },
            // Letters that are written instead of a word
            { "u", "yoo" }, { "r", "ar" }, { "b", "be" }, { "c", "see" },
            { "0", "zero" }, { "1", "won" }, { "2", "too" }, { "3", "three" }, { "4", "for" },
            { "5", "five" }, { "6", "six" }, { "7", "seven" }, { "8", "ate" }, { "9", "nine" },
        };

        struct Spelling {
            std::string_view letters, sound;
            bool atEnd = false; // only at the end of a word, or before an "s" there
        };

        // How English writes its vowels. The first one that fits counts.
        // Capital letters are long vowels, small ones are short: "made" is MAD, "mad" is MaD.
        // Out of the ones that were tried, these are the ones that make a difference.
        constexpr Spelling kVowels[] = {
            { "igh", "I" }, { "ould", "UD" }, { "ough", "O", true }, { "ough", "o" },
            { "our", "OR" }, { "oor", "OR" }, { "or", "OR" }, { "ir", "eR" }, { "ur", "eR" },
            { "ai", "A" }, { "ay", "A" }, { "ei", "A" }, { "ey", "A" },
            { "ee", "E" }, { "ea", "E" }, { "ie", "I", true }, { "ie", "E" }, { "uy", "I" }, { "ye", "I", true },
            { "oa", "O" }, { "oe", "O", true }, { "oh", "O", true }, { "ow", "O", true }, { "ow", "8" }, { "ou", "8" },
            { "oo", "U" }, { "ew", "U" }, { "ue", "U", true }, { "ui", "U" },
            { "au", "o" }, { "aw", "o" }, { "oi", "y" }, { "oy", "y" },
        };

        // Letters that are one consonant together. 0 is "th" and X is "sh", like in Metaphone.
        constexpr Spelling kConsonants[] = {
            { "sch", "SK" }, { "tch", "X" }, { "ch", "X" }, { "sh", "X" }, { "ph", "F" }, { "th", "0" }, { "ck", "K" }, { "dg", "J" }, { "gh", "" },
        };

        bool oneOf(char c, std::string_view letters) {
            return c && letters.find(c) != std::string_view::npos;
        }

        std::string respell(std::string const& word) {
            // "who's" is "who" with something behind it.
            auto const base = std::string_view(word).substr(0, word.find('\''));
            for (auto& [from, like] : kIrregular) {
                if (word == from) return std::string(like);
            }
            for (auto& [from, like] : kIrregular) {
                if (base == from) return std::string(like) + word.substr(base.size());
            }
            return word;
        }
    }

    // The consonants follow Metaphone (Lawrence Philips, 1990). Metaphone itself ignores vowels and
    // whether a consonant is voiced, so "me" and "my" or "do" and "to" would be the same word. That
    // is fine for finding names, but not for judging a singer, so both are kept here.
    std::string soundKey(std::string const& normalized) {
        auto const word = respell(normalized);
        std::string_view const all = word;
        size_t const n = word.size();
        auto at = [&](size_t i) { return i < n ? word[i] : '\0'; };
        auto before = [&](size_t i) { return i > 0 ? word[i - 1] : '\0'; };
        auto vowel = [&](size_t i) { return oneOf(at(i), "aeiou") || (at(i) == 'y' && i > 0); };
        auto over = [&](size_t i) { return i >= n || word[i] == '\''; };
        auto ending = [&](size_t i) { return over(i) || (at(i) == 's' && over(i + 1)); };
        auto find = [&](auto& spellings, size_t i) -> Spelling const* {
            for (auto& spelling : spellings) {
                size_t const end = i + spelling.letters.size();
                if (!all.substr(i).starts_with(spelling.letters)) continue;
                if (!spelling.atEnd || ending(end)) return &spelling;
            }
            return nullptr;
        };

        std::string out;
        size_t i = 0;
        // Silent at the start: know, gnome, write, what. But not in "whole".
        if (all.starts_with("kn") || all.starts_with("gn") || all.starts_with("wr")) i = 1;
        else if (all.starts_with("wh")) out = at(2) == 'o' ? "H" : "W", i = 2;

        bool syllable = false; // whether there was a vowel already
        while (i < n) {
            char const c = word[i], next = at(i + 1);
            if (vowel(i)) {
                if (auto spelling = find(kVowels, i)) {
                    // "die", but "cutie"
                    out += spelling->letters == "ie" && syllable ? "E" : spelling->sound;
                    i += spelling->letters.size();
                }
                // Silent: made, times, loved
                else if (c == 'e' && syllable && over(i + 1)) i++;
                else if (c == 'e' && syllable && next == 's' && over(i + 2) && !oneOf(before(i), "sxzcgh")) i++;
                else if (c == 'e' && syllable && next == 'd' && over(i + 2) && !oneOf(before(i), "td")) {
                    out += oneOf(before(i), "cfhkpsx") ? 'T' : 'D';
                    i += 2;
                }
                else {
                    // Long when nothing or just one consonant follows: me, made, making
                    bool const open = over(i + 1) || (!vowel(i + 1) && vowel(i + 2));
                    if (c == 'y') out += syllable && over(i + 1) ? 'E' : open ? 'I' : 'i';
                    else if (c == 'a' && over(i + 1)) out += 'a';
                    else out += open ? (char)(c - 32) : c;
                    i++;
                }
                syllable = true;
                continue;
            }
            if (next == c) {
                i++; // double letters are one sound
                continue;
            }
            if (auto spelling = find(kConsonants, i)) {
                out += spelling->sound;
                i += spelling->letters.size();
                continue;
            }
            switch (c) {
                case '\'': break;
                case 'b': if (before(i) != 'm' || !ending(i + 1)) out += 'B'; break; // climb
                case 'c': out += oneOf(next, "eiy") ? 'S' : 'K'; break;
                case 'g': out += i > 0 && before(i) != 'g' && oneOf(next, "ey") ? 'J' : 'G'; break;
                case 'h': if (vowel(i + 1)) out += 'H'; break;
                case 'q': out += 'K'; break;
                case 't': out += all.substr(i).starts_with("tio") ? 'X' : 'T'; break;
                case 'x': out += "KS"; break;
                case 'z': out += 'S'; break;
                default: out += c >= 'a' && c <= 'z' ? (char)(c - 32) : c; break;
            }
            i++;
        }
        // singin' -> singing. The apostrophe is already gone at this point.
        if (n > 4 && word.ends_with("in") && out.ends_with("iN")) out += 'G';
        return out.empty() ? normalized : out;
    }

    bool soundsSimilar(std::string const& a, std::string const& b) {
        size_t const n = a.size(), m = b.size();
        if (std::max(n, m) < 4 || std::max(n, m) - std::min(n, m) > 2) return false;
        std::vector<size_t> row(m + 1);
        for (size_t j = 0; j <= m; j++) row[j] = j;
        for (size_t i = 1; i <= n; i++) {
            size_t corner = row[0];
            row[0] = i;
            for (size_t j = 1; j <= m; j++) {
                size_t const above = row[j];
                row[j] = std::min({ row[j] + 1, row[j - 1] + 1, corner + (a[i - 1] != b[j - 1]) });
                corner = above;
            }
        }
        return row[m] * 3 <= std::max(n, m);
    }
}
