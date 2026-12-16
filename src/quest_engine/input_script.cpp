#include "quest_engine/input_script.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

namespace retrox {

namespace {

const std::pair<const char*, uint32_t> kButtonNames[] = {
    {"A", BTN_A},         {"B", BTN_B},          {"X", BTN_X},       {"Y", BTN_Y},
    {"L", BTN_L},         {"R", BTN_R},          {"Z", BTN_Z},       {"START", BTN_START},
    {"SELECT", BTN_SELECT}, {"UP", BTN_UP},      {"DOWN", BTN_DOWN}, {"LEFT", BTN_LEFT},
    {"RIGHT", BTN_RIGHT},
};

// base 10 para contagens; base 0 (aceita 0x) para endereco e valor de poke.
bool parse_u32(const std::string& text, uint32_t& out, int base = 10) {
    if (text.empty() || text[0] == '-' || text[0] == '+') return false;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(text.c_str(), &end, base);
    if (*end != '\0' || v > 0xFFFFFFFFull) return false;
    out = static_cast<uint32_t>(v);
    return true;
}

bool parse_block(std::istream& in, int& line_no, std::vector<ScriptStep>& out, bool nested, std::string& error) {
    std::string line;
    while (std::getline(in, line)) {
        ++line_no;
        if (auto h = line.find('#'); h != std::string::npos) line.resize(h);
        std::stringstream ss(line);
        std::string first, second, third;
        if (!(ss >> first)) continue;
        const std::string at = "linha " + std::to_string(line_no) + ": ";
        if (first == "end") {
            if (!nested) {
                error = at + "end sem repeat";
                return false;
            }
            return true;
        }
        if (first == "repeat") {
            uint32_t n = 0;
            if (!(ss >> second) || !parse_u32(second, n) || n == 0) {
                error = at + "repeat precisa de um numero positivo";
                return false;
            }
            std::vector<ScriptStep> body;
            if (!parse_block(in, line_no, body, true, error)) return false;
            for (uint32_t i = 0; i < n; ++i) out.insert(out.end(), body.begin(), body.end());
            continue;
        }
        if (first == "poke") {
            uint32_t address = 0, value = 0;
            if (!(ss >> second >> third) || !parse_u32(second, address, 0) || !parse_u32(third, value, 0) ||
                value > 0xFF) {
                error = at + "esperado 'poke <endereco> <byte>'";
                return false;
            }
            ScriptStep s;
            s.address = address;
            s.value = static_cast<uint8_t>(value);
            out.push_back(s);
            continue;
        }
        uint32_t frames = 0, buttons = 0;
        if (!parse_u32(first, frames) || frames == 0 || !(ss >> second) || !parse_buttons(second, buttons)) {
            error = at + "esperado '<quadros> <botoes>' ou 'poke <endereco> <byte>'";
            return false;
        }
        ScriptStep s;
        s.frames = frames;
        s.buttons = buttons;
        out.push_back(s);
    }
    if (nested) {
        error = "repeat sem end";
        return false;
    }
    return true;
}

} // namespace

bool parse_buttons(const std::string& text, uint32_t& out) {
    out = 0;
    if (text == "-") return true;
    std::stringstream ss(text);
    std::string item;
    while (std::getline(ss, item, '+')) {
        bool found = false;
        for (const auto& [name, bit] : kButtonNames) {
            if (item == name) {
                out |= bit;
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

std::string format_buttons(uint32_t buttons) {
    std::string out;
    for (const auto& [name, bit] : kButtonNames) {
        if (buttons & bit) {
            if (!out.empty()) out += '+';
            out += name;
        }
    }
    return out.empty() ? "-" : out;
}

bool parse_input_script(std::istream& in, std::vector<ScriptStep>& out, std::string& error) {
    int line_no = 0;
    return parse_block(in, line_no, out, false, error);
}

bool load_input_script(const std::string& path, std::vector<ScriptStep>& out, std::string& error) {
    std::ifstream in(path);
    if (!in) {
        error = "nao consegui abrir " + path;
        return false;
    }
    if (!parse_input_script(in, out, error)) {
        error = path + ": " + error;
        return false;
    }
    return true;
}

InputFrame ScriptPlayer::next(IRetroCore& core) {
    InputFrame input;
    while (index_ < steps_.size() && steps_[index_].is_poke()) {
        core.write_mem8(steps_[index_].address, steps_[index_].value);
        ++index_;
    }
    if (index_ >= steps_.size()) return input;
    input.port[0].buttons = steps_[index_].buttons;
    ++played_;
    if (++used_ >= steps_[index_].frames) {
        ++index_;
        used_ = 0;
    }
    return input;
}

bool ScriptPlayer::done() const {
    // Pokes no fim (sem quadro depois) nao contam: nao mudam um estado ja salvo.
    for (size_t i = index_; i < steps_.size(); ++i)
        if (!steps_[i].is_poke()) return false;
    return true;
}

void ReplayRecorder::frame(uint32_t buttons) {
    ++frames_;
    if (!steps_.empty() && !steps_.back().is_poke() && steps_.back().buttons == buttons &&
        steps_.back().frames < 0xFFFFFFFFu) {
        ++steps_.back().frames;
        return;
    }
    ScriptStep s;
    s.frames = 1;
    s.buttons = buttons;
    steps_.push_back(s);
}

void ReplayRecorder::poke(uint32_t address, uint8_t value) {
    ScriptStep s;
    s.address = address;
    s.value = value;
    steps_.push_back(s);
}

void ReplayRecorder::assign(const std::vector<ScriptStep>& steps) {
    steps_ = steps;
    frames_ = 0;
    for (const auto& s : steps_) frames_ += s.frames;
}

void ReplayRecorder::write(std::ostream& out, const std::vector<std::string>& header) const {
    for (const auto& h : header) out << "# " << h << '\n';
    char buf[48];
    for (const auto& s : steps_) {
        if (s.is_poke()) {
            std::snprintf(buf, sizeof buf, "poke 0x%X %u\n", s.address, static_cast<unsigned>(s.value));
            out << buf;
        } else {
            out << s.frames << ' ' << format_buttons(s.buttons) << '\n';
        }
    }
}

bool ReplayRecorder::save(const std::string& path, const std::vector<std::string>& header, std::string& error) const {
    std::error_code ec;
    const auto parent = std::filesystem::path(path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);
    std::ofstream out(path);
    if (!out) {
        error = "nao consegui gravar " + path;
        return false;
    }
    write(out, header);
    return static_cast<bool>(out);
}

} // namespace retrox
