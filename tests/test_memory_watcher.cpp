// MemoryWatcher sobre uma RAM de teste controlada diretamente.
#include <array>
#include <string>
#include <vector>

#include "check.hpp"
#include "quest_engine/memory_watcher.hpp"

using namespace retrox;
using V = MemoryWatcher::Verdict;

namespace {

// Core falso: so memoria. 256 bytes LE em 0x0000 e 256 bytes BE em 0x1000.
class RamCore final : public IRetroCore {
public:
    std::array<uint8_t, 256> le{}, be{};

    SystemType get_system_type() const override { return SystemType::DUMMY; }
    bool load_content(std::span<const uint8_t>) override { return true; }
    void reset(bool) override {}
    void run_frame(const InputFrame&, bool) override {}
    AvInfo av_info() const override { return {}; }
    size_t state_size() const override { return 512; }
    bool serialize(std::span<uint8_t>) const override { return true; }
    bool unserialize(std::span<const uint8_t>) override { return true; }
    std::span<const MemoryRegion> get_memory_regions() const override { return regions_; }
    uint8_t read_mem8(uint32_t a) const override {
        if (a < 256) return le[a];
        if (a >= 0x1000 && a < 0x1100) return be[a - 0x1000];
        return 0;
    }
    void write_mem8(uint32_t a, uint8_t v) override {
        if (a < 256) le[a] = v;
        else if (a >= 0x1000 && a < 0x1100) be[a - 0x1000] = v;
    }
    const uint32_t* get_framebuffer(uint32_t& w, uint32_t& h) const override {
        w = h = 0;
        return nullptr;
    }
    std::span<const int16_t> get_audio_samples() const override { return {}; }

private:
    std::array<MemoryRegion, 2> regions_{{{"LE", 0x0000, 256, Endian::Little}, {"BE", 0x1000, 256, Endian::Big}}};
};

Condition cond(uint32_t addr, ValueType t, CompareOp op, uint32_t value, uint32_t hits = 0,
               ChainFlag flag = ChainFlag::NONE) {
    Condition c;
    c.lhs.kind = OperandKind::MEM;
    c.lhs.address = addr;
    c.lhs.type = t;
    c.op = op;
    c.rhs.kind = OperandKind::VALUE;
    c.rhs.value = value;
    c.hits = hits;
    c.flag = flag;
    return c;
}

// Monta um watcher com uma unica condicao de vitoria (falha nunca).
V eval_once(RamCore& core, const Condition& c) {
    Rules r;
    r.win_conditions = {c};
    MemoryWatcher w;
    std::string err;
    if (!w.compile(r, core, &err)) {
        std::fprintf(stderr, "compile: %s\n", err.c_str());
        return V::Paused;
    }
    w.arm(core);
    return w.step(core);
}

void test_operators() {
    RamCore core;
    core.le[0x10] = 5;
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::EQUALS, 5)) == V::Win);
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::EQUALS, 4)) == V::Running);
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::NOT_EQUALS, 4)) == V::Win);
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::GREATER_THAN, 4)) == V::Win);
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::GREATER_THAN, 5)) == V::Running);
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::LESS_THAN, 6)) == V::Win);
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::GREATER_EQ, 5)) == V::Win);
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::LESS_EQ, 4)) == V::Running);
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::BIT_SET, 0x04)) == V::Win);
    CHECK(eval_once(core, cond(0x10, ValueType::UINT8, CompareOp::BIT_SET, 0x02)) == V::Running);
}

void test_sizes_and_endianness() {
    RamCore core;
    core.le[0x20] = 0x34; core.le[0x21] = 0x12; core.le[0x22] = 0x56; core.le[0x23] = 0x78;
    CHECK(eval_once(core, cond(0x20, ValueType::UINT16_LE, CompareOp::EQUALS, 0x1234)) == V::Win);
    CHECK(eval_once(core, cond(0x20, ValueType::UINT16_BE, CompareOp::EQUALS, 0x3412)) == V::Win);
    CHECK(eval_once(core, cond(0x20, ValueType::UINT24_LE, CompareOp::EQUALS, 0x561234)) == V::Win);
    CHECK(eval_once(core, cond(0x20, ValueType::UINT32_LE, CompareOp::EQUALS, 0x78561234)) == V::Win);
    CHECK(eval_once(core, cond(0x20, ValueType::UINT32_BE, CompareOp::EQUALS, 0x34125678)) == V::Win);
    // Sem sufixo: ordem nativa da regiao.
    CHECK(eval_once(core, cond(0x20, ValueType::UINT16, CompareOp::EQUALS, 0x1234)) == V::Win);
    core.be[0x00] = 0x12; core.be[0x01] = 0x34;
    CHECK(eval_once(core, cond(0x1000, ValueType::UINT16, CompareOp::EQUALS, 0x1234)) == V::Win);
    // Bits e nibbles: 0x34 = 0011 0100.
    CHECK(eval_once(core, cond(0x20, ValueType::BIT2, CompareOp::EQUALS, 1)) == V::Win);
    CHECK(eval_once(core, cond(0x20, ValueType::BIT0, CompareOp::EQUALS, 0)) == V::Win);
    CHECK(eval_once(core, cond(0x20, ValueType::LOWER4, CompareOp::EQUALS, 4)) == V::Win);
    CHECK(eval_once(core, cond(0x20, ValueType::UPPER4, CompareOp::EQUALS, 3)) == V::Win);
    CHECK(eval_once(core, cond(0x20, ValueType::BITCOUNT, CompareOp::EQUALS, 3)) == V::Win);
    // BCD e invert.
    Condition bcd = cond(0x22, ValueType::UINT8, CompareOp::EQUALS, 56);
    bcd.lhs.bcd = true;
    CHECK(eval_once(core, bcd) == V::Win);
    Condition inv = cond(0x20, ValueType::UINT8, CompareOp::EQUALS, 0xCB);
    inv.lhs.invert = true;
    CHECK(eval_once(core, inv) == V::Win);
}

void test_delta_and_prior() {
    RamCore core;
    Rules r;
    Condition dec = cond(0x10, ValueType::UINT8, CompareOp::DECREASED, 0);
    r.win_conditions = {dec};
    MemoryWatcher w;
    std::string err;
    core.le[0x10] = 10;
    CHECK(w.compile(r, core, &err));
    w.arm(core);
    CHECK(w.step(core) == V::Running);  // sem mudanca desde o arm
    core.le[0x10] = 11;
    CHECK(w.step(core) == V::Running);  // subiu
    core.le[0x10] = 9;
    CHECK(w.step(core) == V::Win);      // desceu

    // prior: ultimo valor diferente. 3 -> 3 -> 7: prior = 3 e continua 3.
    Rules r2;
    Condition c = cond(0x11, ValueType::UINT8, CompareOp::EQUALS, 0);
    c.rhs.kind = OperandKind::PRIOR;
    c.rhs.address = 0x11;
    c.rhs.type = ValueType::UINT8;
    c.lhs.kind = OperandKind::VALUE;
    c.lhs.value = 3;
    r2.win_conditions = {c};
    MemoryWatcher w2;
    core.le[0x11] = 3;
    CHECK(w2.compile(r2, core, &err));
    w2.arm(core);
    core.le[0x11] = 7;
    CHECK(w2.step(core) == V::Win);
    CHECK(w2.step(core) == V::Win);  // prior continua 3 enquanto o valor nao muda
    core.le[0x11] = 8;
    CHECK(w2.step(core) == V::Running);  // prior agora e 7
}

void test_hits_and_retry() {
    RamCore core;
    Rules r;
    r.win_conditions = {cond(0x10, ValueType::UINT8, CompareOp::EQUALS, 1, 3)};
    MemoryWatcher w;
    std::string err;
    CHECK(w.compile(r, core, &err));
    core.le[0x10] = 1;
    w.arm(core);
    CHECK(w.step(core) == V::Running);
    CHECK(w.step(core) == V::Running);
    core.le[0x10] = 0;
    CHECK(w.step(core) == V::Running);  // nao conta, mas nao zera
    core.le[0x10] = 1;
    CHECK(w.step(core) == V::Win);      // terceiro quadro verdadeiro
    core.le[0x10] = 0;
    CHECK(w.step(core) == V::Win);      // travado
    w.arm(core);                        // retry zera os hits
    CHECK(w.step(core) == V::Running);
}

void test_chains_and_groups() {
    RamCore core;
    std::string err;
    // ADD_SOURCE: le[1] + le[2] == 10
    {
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::NONE, 0, 0, ChainFlag::ADD_SOURCE),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 10)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[1] = 4; core.le[2] = 6;
        w.arm(core);
        CHECK(w.step(core) == V::Win);
        core.le[2] = 5;
        CHECK(w.step(core) == V::Running);
    }
    // SUB_SOURCE: le[2] - le[1] == 1
    {
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::NONE, 0, 0, ChainFlag::SUB_SOURCE),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 1)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[1] = 4; core.le[2] = 5;
        w.arm(core);
        CHECK(w.step(core) == V::Win);
    }
    // AND_NEXT com hits no fim: (le[3]==1 && le[4]==1) por 2 quadros.
    {
        Rules r;
        r.win_conditions = {cond(3, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::AND_NEXT),
                            cond(4, ValueType::UINT8, CompareOp::EQUALS, 1, 2)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[3] = 1; core.le[4] = 0;
        w.arm(core);
        CHECK(w.step(core) == V::Running);
        core.le[4] = 1;
        CHECK(w.step(core) == V::Running);
        CHECK(w.step(core) == V::Win);
    }
    // OR_NEXT
    {
        Rules r;
        r.win_conditions = {cond(5, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::OR_NEXT),
                            cond(6, ValueType::UINT8, CompareOp::EQUALS, 1)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[5] = 0; core.le[6] = 1;
        w.arm(core);
        CHECK(w.step(core) == V::Win);
    }
    // Grupo nucleo + alternativos: le[7]==1 && (le[8]==1 || le[9]==1)
    {
        Rules r;
        r.win_conditions = {cond(7, ValueType::UINT8, CompareOp::EQUALS, 1)};
        r.win_alt_groups = {{cond(8, ValueType::UINT8, CompareOp::EQUALS, 1)},
                            {cond(9, ValueType::UINT8, CompareOp::EQUALS, 1)}};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[7] = 1; core.le[8] = 0; core.le[9] = 0;
        w.arm(core);
        CHECK(w.step(core) == V::Running);
        core.le[9] = 1;
        CHECK(w.step(core) == V::Win);
    }
}

void test_fail_pause_lock() {
    RamCore core;
    std::string err;
    Rules r;
    r.win_conditions = {cond(0x10, ValueType::UINT8, CompareOp::EQUALS, 0)};
    r.fail_conditions = {cond(0x11, ValueType::UINT8, CompareOp::EQUALS, 0),
                         cond(0x12, ValueType::UINT8, CompareOp::EQUALS, 9)};
    r.pause_conditions = {cond(0x13, ValueType::UINT8, CompareOp::EQUALS, 1)};
    r.memory_locks = {{0x14, ValueType::UINT8, 0, "arma"}, {0x1002, ValueType::UINT16, 0xBEEF, "be"}};
    MemoryWatcher w;
    CHECK(w.compile(r, core, &err));
    core.le[0x10] = 5; core.le[0x11] = 3; core.le[0x14] = 7;
    w.arm(core);
    CHECK_EQ(core.le[0x14], 0);  // lock aplicado no arm
    CHECK_EQ(core.be[2], 0xBE);  // UINT16 numa regiao BE
    CHECK_EQ(core.be[3], 0xEF);
    core.le[0x14] = 3;
    CHECK(w.step(core) == V::Running);
    CHECK_EQ(core.le[0x14], 0);  // reaplicado depois do quadro
    core.le[0x12] = 9;           // segunda condicao de falha (OU)
    CHECK(w.step(core) == V::Fail);
    CHECK_EQ(w.last_fail_index(), 1);
    core.le[0x12] = 0;
    core.le[0x13] = 1;           // pausa: nem falha nem vitoria
    core.le[0x11] = 0;
    core.le[0x10] = 0;
    CHECK(w.step(core) == V::Paused);
    core.le[0x13] = 0;           // vitoria e falha no mesmo quadro: falha
    CHECK(w.step(core) == V::Fail);
}

void test_compile_errors() {
    RamCore core;
    std::string err;
    MemoryWatcher w;
    Rules r;
    r.win_conditions = {cond(0x500, ValueType::UINT8, CompareOp::EQUALS, 0)};
    CHECK(!w.compile(r, core, &err));
    CHECK(err.find("0x500") != std::string::npos);
    r.win_conditions = {cond(0xFF, ValueType::UINT16_LE, CompareOp::EQUALS, 0)};  // atravessa o fim
    CHECK(!w.compile(r, core, &err));
    r.win_conditions = {cond(0x10, ValueType::UINT8, CompareOp::EQUALS, 0, 0, ChainFlag::AND_NEXT)};
    CHECK(!w.compile(r, core, &err));  // cadeia sem fim
    r.win_conditions = {};
    CHECK(!w.compile(r, core, &err));  // sem vitoria
}

} // namespace

int main() {
    test_operators();
    test_sizes_and_endianness();
    test_delta_and_prior();
    test_hits_and_retry();
    test_chains_and_groups();
    test_fail_pause_lock();
    test_compile_errors();
    return finish("memory_watcher");
}
