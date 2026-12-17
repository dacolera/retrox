#pragma once
// Texto da janela de jogo com a fonte retrox (bitmap 1 bit, ASCII e
// Latin-1). Sem SDL: decodifica UTF-8, quebra linhas e rasteriza em ARGB.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace retrox::play {

// UTF-8 -> codepoints que a fonte tem. Aspas e apostrofos tipograficos viram
// os retos; o que nao existe na fonte vira '?'.
std::u32string decode_utf8(std::string_view text);

int text_width(std::u32string_view text);
int line_height();

// Quebra em palavras para caber em max_width pixels (da fonte). Respeita \n.
std::vector<std::u32string> wrap(std::u32string_view text, int max_width);

struct TextImage {
    int width = 0, height = 0;
    std::vector<uint32_t> argb;  // transparente fora das letras
};

// Rasteriza linhas centralizadas (ou alinhadas a esquerda) numa imagem.
TextImage render_lines(const std::vector<std::u32string>& lines, uint32_t argb_color, bool centered);

} // namespace retrox::play
