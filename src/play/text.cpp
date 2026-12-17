#include "play/text.hpp"

#include <algorithm>

#include "play/font_data.hpp"

namespace retrox::play {

namespace {

const font::Glyph* glyph_for(char32_t cp) {
    // kGlyphs: 32..126 e 160..255, em ordem.
    if (cp >= 32 && cp <= 126) return &font::kGlyphs[cp - 32];
    if (cp >= 160 && cp <= 255) return &font::kGlyphs[95 + (cp - 160)];
    return &font::kGlyphs['?' - 32];
}

constexpr int kLineGap = 4;

} // namespace

std::u32string decode_utf8(std::string_view s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        char32_t cp = '?';
        size_t len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
            len = 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
            len = 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            cp = '?';
            len = 4;
        }
        i += len;
        switch (cp) {
        case 0x2018: case 0x2019: cp = '\''; break;
        case 0x201C: case 0x201D: cp = '"'; break;
        case 0x2026: out += U"..."; continue;
        default: break;
        }
        if (cp == '\n' || (cp >= 32 && cp <= 126) || (cp >= 160 && cp <= 255)) out += cp;
        else if (cp == '\t') out += ' ';
        else out += U'?';
    }
    return out;
}

int text_width(std::u32string_view text) {
    int w = 0;
    for (char32_t cp : text) w += glyph_for(cp)->advance;
    return w;
}

int line_height() { return font::kHeight + kLineGap; }

std::vector<std::u32string> wrap(std::u32string_view text, int max_width) {
    std::vector<std::u32string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t nl = text.find(U'\n', start);
        const std::u32string_view para = text.substr(start, nl == std::u32string_view::npos ? text.npos : nl - start);
        std::u32string line;
        size_t i = 0;
        while (i < para.size()) {
            size_t j = para.find(U' ', i);
            if (j == std::u32string_view::npos) j = para.size();
            const std::u32string_view word = para.substr(i, j - i);
            std::u32string candidate = line.empty() ? std::u32string(word) : line + U' ' + std::u32string(word);
            if (!line.empty() && text_width(candidate) > max_width) {
                lines.push_back(line);
                line = std::u32string(word);
            } else {
                line = std::move(candidate);
            }
            i = j + 1;
        }
        lines.push_back(line);
        if (nl == std::u32string_view::npos) break;
        start = nl + 1;
    }
    return lines;
}

TextImage render_lines(const std::vector<std::u32string>& lines, uint32_t color, bool centered) {
    TextImage img;
    for (const auto& l : lines) img.width = std::max(img.width, text_width(l));
    img.height = static_cast<int>(lines.size()) * line_height();
    if (img.width == 0 || img.height == 0) return img;
    img.argb.assign(static_cast<size_t>(img.width) * img.height, 0);
    int y = 0;
    for (const auto& l : lines) {
        int pen = centered ? (img.width - text_width(l)) / 2 : 0;
        for (char32_t cp : l) {
            const font::Glyph* g = glyph_for(cp);
            for (int row = 0; row < font::kHeight; ++row) {
                const uint32_t bits = g->rows[row];
                if (!bits) continue;
                for (int col = 0; col < g->width; ++col) {
                    if (!(bits >> col & 1u)) continue;
                    const int x = pen + g->left + col;
                    if (x >= 0 && x < img.width) img.argb[static_cast<size_t>(y + row) * img.width + x] = color;
                }
            }
            pen += g->advance;
        }
        y += line_height();
    }
    return img;
}

} // namespace retrox::play
