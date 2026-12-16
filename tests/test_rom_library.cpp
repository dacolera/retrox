// Biblioteca de ROMs (pastas e zips, cache em disco) e scripts de entrada.
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "check.hpp"
#include "cores/dummy/dummy_core.hpp"
#include "quest_engine/input_script.hpp"
#include "quest_engine/quest_director.hpp"
#include "quest_engine/rom_library.hpp"
#include "quest_engine/sha1.hpp"

using namespace retrox;
namespace fs = std::filesystem;

namespace {

const std::string kSource = RETROX_SOURCE_DIR;
const std::string kLoose = "d7d5fe504e9704fefe4051fee1c104dff3de0543";    // loose.dummy
const std::string kDeflate = "dad2380d1f2d280c0dfeebe1532f678eeb056033";  // sub/deflate.zip:second.dummy
const std::string kStored = "455ffee0b5a8f30c376ed5ba9c69c828fb1bd5d8";   // stored.zip:third.dummy

void test_library() {
    const fs::path cache = fs::temp_directory_path() / "retrox_romlib_test.tsv";
    fs::remove(cache);
    int hashed = 0;
    auto counting = [&hashed](std::span<const uint8_t> d) {
        ++hashed;
        return sha1_hex(d);
    };

    RomLibrary lib;
    lib.add_dir(kSource + "/tests/data/romlib");
    lib.set_cache_file(cache);
    std::vector<uint8_t> out;
    std::string where, err;

    CHECK(lib.find(SystemType::DUMMY, kLoose, counting, out, &where, &err));
    CHECK(where.find("loose.dummy") != std::string::npos);
    CHECK_EQ(out.size(), 8u);

    if (RomLibrary::zip_supported()) {
        CHECK(lib.find(SystemType::DUMMY, kDeflate, counting, out, &where, &err));
        CHECK(where.find("deflate.zip:second.dummy") != std::string::npos);
        CHECK(sha1_hex(out) == kDeflate);
        CHECK(lib.find(SystemType::DUMMY, kStored, counting, out, &where, &err));
        CHECK(where.find("stored.zip:third.dummy") != std::string::npos);
    }

    // Nao achou: erro claro; outro sistema nao olha arquivos .dummy.
    CHECK(!lib.find(SystemType::DUMMY, std::string(40, '0'), counting, out, &where, &err));
    CHECK(err.find("nenhuma ROM de DUMMY") != std::string::npos);
    CHECK(!lib.find(SystemType::NES, kLoose, counting, out, &where, &err));

    // Segunda instancia com o mesmo cache: acha sem recalcular nada alem da
    // conferencia do arquivo achado.
    CHECK(fs::exists(cache));
    RomLibrary again;
    again.add_dir(kSource + "/tests/data/romlib");
    again.set_cache_file(cache);
    hashed = 0;
    CHECK(again.find(SystemType::DUMMY, std::string(40, '1'), counting, out, &where, &err) == false);
    CHECK_EQ(hashed, 0);  // tudo veio do cache
    CHECK(again.find(SystemType::DUMMY, kLoose, counting, out, &where, &err));
    CHECK_EQ(hashed, 1);  // so a conferencia do achado
    fs::remove(cache);

    // roms_in e read_content.
    CHECK_EQ(RomLibrary::roms_in(kSource + "/tests/data/romlib/loose.dummy", SystemType::DUMMY).size(), 1u);
    CHECK(RomLibrary::roms_in(kSource + "/tests/data/romlib/ignored.bin", SystemType::DUMMY).empty());
    if (RomLibrary::zip_supported()) {
        const auto in_zip = RomLibrary::roms_in(kSource + "/tests/data/romlib/sub/deflate.zip", SystemType::DUMMY);
        CHECK_EQ(in_zip.size(), 1u);  // readme.txt nao conta
    }
    CHECK(!RomLibrary::read_content(kSource + "/tests/data/romlib/nada.zip:x.dummy", out, &err));
}

// Director: etapa sem rom_file acha a ROM pela biblioteca.
void test_director_uses_library() {
    Campaign c;
    std::string err;
    CHECK(parse_campaign(R"({"campaign_id": "lib", "title": "t", "mode": "SEQUENTIAL", "stages": [{
        "stage_id": "s", "system": "DUMMY", "rom_sha1": ")" + kLoose + R"(",
        "narration": {"intro_title": "t", "intro_text": "t", "victory_text": "t"},
        "rules": {"win_conditions": [{"address": "0x0010", "type": "UINT8", "op": "EQUALS", "value": 0}]}}]})",
                         c, &err));
    c.base_dir = kSource;
    CoreRegistry reg;
    reg.add(SystemType::DUMMY, [] { return std::make_unique<dummy::DummyCore>(); });
    std::vector<uint8_t> rom;
    std::string where;

    FileContentProvider no_library;
    CHECK(!load_stage_content(c, c.stages[0], reg, no_library, rom, &where, &err));
    CHECK(err.find("nenhuma biblioteca") != std::string::npos);

    RomLibrary lib;
    lib.add_dir(kSource + "/tests/data/romlib");
    FileContentProvider with_library(&lib);
    CHECK(load_stage_content(c, c.stages[0], reg, with_library, rom, &where, &err));
    CHECK(where.find("loose.dummy") != std::string::npos);
}

void test_input_script() {
    std::vector<ScriptStep> steps;
    std::string err;
    std::istringstream in("# comentario\n3 A+RIGHT\npoke 0x10 0x2A\nrepeat 2\n1 -\nend\n010 START\n");
    CHECK(parse_input_script(in, steps, err));
    CHECK_EQ(steps.size(), 5u);
    CHECK(steps[1].is_poke() && steps[1].address == 0x10 && steps[1].value == 0x2A);
    CHECK_EQ(steps[4].frames, 10u);  // decimal, nao octal

    for (const char* bad : {"0 A\n", "2 FOO\n", "poke 0x10 300\n", "repeat 2\n1 A\n", "end\n", "-1 A\n"}) {
        std::istringstream b(bad);
        std::vector<ScriptStep> s;
        CHECK(!parse_input_script(b, s, err));
    }
    CHECK(format_buttons(BTN_A | BTN_RIGHT) == "A+RIGHT");
    CHECK(format_buttons(0) == "-");

    // Recorder: run-length, pokes e ida e volta pelo texto.
    ReplayRecorder rec;
    rec.frame(BTN_A);
    rec.frame(BTN_A);
    rec.poke(0x11, 7);
    rec.frame(0);
    CHECK_EQ(rec.frames(), 3u);
    CHECK_EQ(rec.steps().size(), 3u);
    std::ostringstream text;
    rec.write(text, {"sistema DUMMY"});
    std::istringstream back(text.str());
    std::vector<ScriptStep> parsed;
    CHECK(parse_input_script(back, parsed, err));
    CHECK_EQ(parsed.size(), 3u);
    CHECK(parsed[0].frames == 2 && parsed[0].buttons == BTN_A && parsed[1].is_poke());

    // Player aplica o poke antes do quadro seguinte.
    dummy::DummyCore core;
    const std::vector<uint8_t> content = {'D', 'M', 'Y', '1', 5, 3, 0, 30};
    CHECK(core.load_content(content));
    ScriptPlayer player(parsed);
    CHECK(player.next(core).port[0].buttons == BTN_A);
    CHECK(player.next(core).port[0].buttons == BTN_A);
    CHECK(core.read_mem8(0x11) != 7);
    CHECK(player.next(core).port[0].buttons == 0);
    CHECK_EQ(core.read_mem8(0x11), 7);
    CHECK(player.done());
    CHECK_EQ(player.frames_played(), 3u);
}

} // namespace

int main() {
    test_library();
    test_director_uses_library();
    test_input_script();
    return finish("rom_library");
}
