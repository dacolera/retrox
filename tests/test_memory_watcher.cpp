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

Condition src(uint32_t addr, ValueType t, ChainFlag flag, CompareOp op = CompareOp::NONE, uint32_t value = 0) {
    Condition c = cond(addr, t, op, value, 0, flag);
    return c;
}

void test_pointers() {
    std::string err;
    // Ponteiro simples: *(0x40) + 5 == 7
    {
        RamCore core;
        Rules r;
        r.win_conditions = {src(0x40, ValueType::UINT8, ChainFlag::ADD_ADDRESS),
                            cond(0x05, ValueType::UINT8, CompareOp::EQUALS, 7)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[0x40] = 0x80;
        core.le[0x85] = 7;
        w.arm(core);
        CHECK(w.step(core) == V::Win);
        core.le[0x40] = 0x90;  // ponteiro mudou: agora le 0x95
        core.le[0x95] = 1;
        CHECK(w.step(core) == V::Running);
        core.le[0x95] = 7;
        CHECK(w.step(core) == V::Win);
    }
    // Cadeia: P1 = *(0x40); P2 = *(P1 + 2); *(P2 + 1) == 9
    {
        RamCore core;
        Rules r;
        r.win_conditions = {src(0x40, ValueType::UINT8, ChainFlag::ADD_ADDRESS),
                            src(0x02, ValueType::UINT8, ChainFlag::ADD_ADDRESS),
                            cond(0x01, ValueType::UINT8, CompareOp::EQUALS, 9)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[0x40] = 0x50;
        core.le[0x52] = 0x60;
        core.le[0x61] = 9;
        w.arm(core);
        CHECK(w.step(core) == V::Win);
        core.le[0x52] = 0x70;  // segundo elo mudou
        CHECK(w.step(core) == V::Running);
    }
    // Mascara no ponteiro (como o & 0x1FFFFFFF do N64): (*(0x41) & 0x0F) + 0x10
    {
        RamCore core;
        Rules r;
        r.win_conditions = {src(0x41, ValueType::UINT8, ChainFlag::ADD_ADDRESS, CompareOp::BITWISE_AND, 0x0F),
                            cond(0x10, ValueType::UINT8, CompareOp::EQUALS, 4)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[0x41] = 0xF3;
        core.le[0x13] = 4;
        w.arm(core);
        CHECK(w.step(core) == V::Win);
    }
    // Delta num operando indireto (dano no HP apontado), avaliado em falha.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(0x00, ValueType::UINT8, CompareOp::EQUALS, 1)};
        r.fail_conditions = {src(0x40, ValueType::UINT8, ChainFlag::ADD_ADDRESS),
                             cond(0x00, ValueType::UINT8, CompareOp::DECREASED, 0)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[0x40] = 0x30;
        core.le[0x30] = 8;
        w.arm(core);
        CHECK(w.step(core) == V::Running);
        core.le[0x30] = 7;
        CHECK(w.step(core) == V::Fail);
    }
    // Delta nao envelhece em pausa: o dano acontece pausado e nao dispara depois.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(0x00, ValueType::UINT8, CompareOp::EQUALS, 1)};
        r.fail_conditions = {src(0x40, ValueType::UINT8, ChainFlag::ADD_ADDRESS),
                             cond(0x00, ValueType::UINT8, CompareOp::DECREASED, 0)};
        r.pause_conditions = {cond(0x50, ValueType::UINT8, CompareOp::EQUALS, 1)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[0x40] = 0x30;
        core.le[0x30] = 8;
        w.arm(core);
        core.le[0x50] = 1;
        core.le[0x30] = 7;
        CHECK(w.step(core) == V::Paused);
        core.le[0x50] = 0;
        CHECK(w.step(core) == V::Running);
    }
    // Offset numa regiao big-endian: UINT16 sem sufixo segue a regiao do offset.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {src(0x42, ValueType::UINT8, ChainFlag::ADD_ADDRESS),
                            cond(0x1000, ValueType::UINT16, CompareOp::EQUALS, 0x1234)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[0x42] = 0x10;
        core.be[0x10] = 0x12;
        core.be[0x11] = 0x34;
        w.arm(core);
        CHECK(w.step(core) == V::Win);
    }
}

void test_arithmetic_sources() {
    std::string err;
    RamCore core;
    Rules r;
    // minutos * 60 + segundos == 125
    r.win_conditions = {src(1, ValueType::UINT8, ChainFlag::ADD_SOURCE, CompareOp::MULTIPLY, 60),
                        cond(2, ValueType::UINT8, CompareOp::EQUALS, 125)};
    MemoryWatcher w;
    CHECK(w.compile(r, core, &err));
    core.le[1] = 2;
    core.le[2] = 5;
    w.arm(core);
    CHECK(w.step(core) == V::Win);
    // Divisao por zero nao derruba: vira 0.
    Rules z;
    z.win_conditions = {src(1, ValueType::UINT8, ChainFlag::ADD_SOURCE, CompareOp::DIVIDE, 0),
                        cond(2, ValueType::UINT8, CompareOp::EQUALS, 5)};
    MemoryWatcher wz;
    CHECK(wz.compile(z, core, &err));
    wz.arm(core);
    CHECK(wz.step(core) == V::Win);
}

void test_add_hits() {
    std::string err;
    // C:a=1_C:b=1_c=1.3.  -> 3 hits somando as tres condicoes
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::ADD_HITS),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::ADD_HITS),
                            cond(3, ValueType::UINT8, CompareOp::EQUALS, 1, 3)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        w.arm(core);
        core.le[1] = 1;
        CHECK(w.step(core) == V::Running);  // 1
        core.le[1] = 0;
        core.le[2] = 1;
        CHECK(w.step(core) == V::Running);  // 2
        core.le[2] = 0;
        CHECK(w.step(core) == V::Running);  // nada novo
        core.le[3] = 1;
        CHECK(w.step(core) == V::Win);      // 3 (o proprio hit da terminal)
        w.arm(core);                        // retry zera os contadores
        core.le[3] = 0;
        CHECK(w.step(core) == V::Running);
    }
    // ADD_HITS com meta propria para de contar na meta (C:a=1.1. conta no maximo 1).
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 1, ChainFlag::ADD_HITS),
                            cond(3, ValueType::UINT8, CompareOp::EQUALS, 1, 3)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        w.arm(core);
        core.le[1] = 1;
        for (int i = 0; i < 5; ++i) CHECK(w.step(core) == V::Running);
        core.le[3] = 1;
        CHECK(w.step(core) == V::Running);  // 1 + 1
        CHECK(w.step(core) == V::Win);      // 1 + 2
    }
    // SUB_HITS desconta; total negativo nao derruba. Os hits da terminal param
    // na meta (como no rcheevos), entao quem empurra o total aqui e o ADD_HITS.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::ADD_HITS),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::SUB_HITS),
                            cond(3, ValueType::UINT8, CompareOp::EQUALS, 1, 3)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        w.arm(core);
        core.le[2] = 1;
        CHECK(w.step(core) == V::Running);  // 0 - 1
        core.le[2] = 0;
        core.le[1] = 1;
        CHECK(w.step(core) == V::Running);  // 1 - 1
        CHECK(w.step(core) == V::Running);  // 2 - 1
        CHECK(w.step(core) == V::Running);  // 3 - 1
        CHECK(w.step(core) == V::Win);      // 4 - 1
    }
    // AND_NEXT liga so a condicao seguinte: N:x_C:y vale x&&y para o C:.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::AND_NEXT),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::ADD_HITS),
                            cond(3, ValueType::UINT8, CompareOp::EQUALS, 1, 2)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        w.arm(core);
        core.le[2] = 1;  // y sem x: nao conta
        CHECK(w.step(core) == V::Running);
        core.le[1] = 1;  // x e y: conta 1
        CHECK(w.step(core) == V::Running);
        core.le[1] = core.le[2] = 0;
        core.le[3] = 1;  // terminal nao herda o x: 1 + 1 = 2
        CHECK(w.step(core) == V::Win);
    }
    // Ponteiro dentro de ADD_HITS (padrao dos conjuntos de N64).
    {
        RamCore core;
        Rules r;
        r.win_conditions = {src(0x40, ValueType::UINT8, ChainFlag::ADD_ADDRESS),
                            cond(0x02, ValueType::UINT8, CompareOp::EQUALS, 5, 0, ChainFlag::ADD_HITS),
                            cond(0x00, ValueType::UINT8, CompareOp::EQUALS, 9, 2)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        core.le[0x40] = 0x80;
        core.le[0x82] = 5;
        w.arm(core);
        CHECK(w.step(core) == V::Running);  // 1 hit via ponteiro
        core.le[0x82] = 0;
        core.le[0x00] = 9;
        CHECK(w.step(core) == V::Win);      // 1 + 1
    }
}

void test_reset_next_if() {
    std::string err;
    const auto Z = ChainFlag::RESET_NEXT_IF;
    // Z:x=1_y=1.3. : x zera a contagem de y, sem reiniciar a etapa.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 0, Z),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 1, 3)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        w.arm(core);
        core.le[2] = 1;
        CHECK(w.step(core) == V::Running);  // 1
        CHECK(w.step(core) == V::Running);  // 2
        core.le[1] = 1;
        CHECK(w.step(core) == V::Running);  // zerou (e nao e falha)
        core.le[1] = 0;
        CHECK(w.step(core) == V::Running);  // 1
        CHECK(w.step(core) == V::Running);  // 2
        CHECK(w.step(core) == V::Win);      // 3
    }
    // O Z: com hits proprios so dispara na meta: Z:x=1.2._y=1.3.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 2, Z),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 1, 3)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        w.arm(core);
        core.le[1] = 1;
        core.le[2] = 1;
        CHECK(w.step(core) == V::Running);  // Z 1/2, y 1
        CHECK(w.step(core) == V::Running);  // Z 2/2 dispara: y zera
        core.le[1] = 0;
        CHECK(w.step(core) == V::Running);  // Z continua na meta (hits latched): y segue zerado
        w.arm(core);                        // so o retry limpa o Z
        for (int i = 0; i < 2; ++i) CHECK(w.step(core) == V::Running);
        CHECK(w.step(core) == V::Win);
    }
    // O reset atravessa AND_NEXT: Z:x_N:a=1.5._b=1.2. (zera a e b; a sem hits aqui).
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 0, Z),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::AND_NEXT),
                            cond(3, ValueType::UINT8, CompareOp::EQUALS, 1, 2)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        w.arm(core);
        core.le[2] = core.le[3] = 1;
        CHECK(w.step(core) == V::Running);  // b 1
        core.le[1] = 1;
        CHECK(w.step(core) == V::Running);  // reset chega ao b
        core.le[1] = 0;
        CHECK(w.step(core) == V::Running);  // b 1
        CHECK(w.step(core) == V::Win);      // b 2
    }
    // O reset para no ADD_HITS: Z:x_C:a_b=1.2. zera so o a.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 0, Z),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 1, 0, ChainFlag::ADD_HITS),
                            cond(3, ValueType::UINT8, CompareOp::EQUALS, 1, 2)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        w.arm(core);
        core.le[3] = 1;
        core.le[1] = 1;
        CHECK(w.step(core) == V::Running);  // a zerado, b 1
        CHECK(w.step(core) == V::Win);      // b 2 (nao foi zerado)
    }
    // Pausado nao conta nem zera.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 0, Z),
                            cond(2, ValueType::UINT8, CompareOp::EQUALS, 1, 2)};
        r.pause_conditions = {cond(5, ValueType::UINT8, CompareOp::EQUALS, 1)};
        MemoryWatcher w;
        CHECK(w.compile(r, core, &err));
        w.arm(core);
        core.le[2] = 1;
        CHECK(w.step(core) == V::Running);  // 1
        core.le[5] = core.le[1] = 1;
        CHECK(w.step(core) == V::Paused);
        core.le[5] = core.le[1] = 0;
        CHECK(w.step(core) == V::Win);      // 2: o reset em pausa nao valeu
    }
    // Lista terminando em RESET_NEXT_IF e recusada.
    {
        RamCore core;
        Rules r;
        r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 0, Z)};
        MemoryWatcher w;
        CHECK(!w.compile(r, core, &err));
    }
}

// rcheevos soma fontes em 32 bits sem sinal: B:131 seguido de pose<=1 so vale
// para as poses 131 e 132 (wall jump no Super Metroid), nunca para pose < 131.
void test_unsigned_accumulator() {
    std::string err;
    RamCore core;
    Rules r;
    Condition k;
    k.lhs.kind = OperandKind::VALUE;
    k.lhs.value = 131;
    k.flag = ChainFlag::SUB_SOURCE;
    k.op = CompareOp::NONE;
    r.win_conditions = {k, cond(7, ValueType::UINT8, CompareOp::LESS_EQ, 1)};
    MemoryWatcher w;
    CHECK(w.compile(r, core, &err));
    w.arm(core);
    for (uint32_t pose : {0u, 1u, 9u, 130u, 133u, 255u}) {
        core.le[7] = static_cast<uint8_t>(pose);
        CHECK(w.step(core) == V::Running);
    }
    core.le[7] = 131;
    CHECK(w.step(core) == V::Win);
    core.le[7] = 132;
    CHECK(w.step(core) == V::Win);
}

// Hits num elo (caso real Hand Breaker, SM64): N:a=1.1._b=1 -> depois do
// primeiro quadro com a, o elo fica verdadeiro e basta b.
void test_hits_on_chain_link() {
    std::string err;
    RamCore core;
    Rules r;
    r.win_conditions = {cond(1, ValueType::UINT8, CompareOp::EQUALS, 1, 1, ChainFlag::AND_NEXT),
                        cond(2, ValueType::UINT8, CompareOp::EQUALS, 1)};
    MemoryWatcher w;
    CHECK(w.compile(r, core, &err));
    w.arm(core);
    core.le[2] = 1;
    CHECK(w.step(core) == V::Running);  // b sem o elo
    core.le[2] = 0;
    core.le[1] = 1;
    CHECK(w.step(core) == V::Running);  // elo trava
    core.le[1] = 0;
    core.le[2] = 1;
    CHECK(w.step(core) == V::Win);      // a ja passou: basta b
}

void test_pointer_compile_errors() {
    std::string err;
    RamCore core;
    MemoryWatcher w;
    Rules r;
    Condition with_hits = src(0x40, ValueType::UINT8, ChainFlag::ADD_ADDRESS);
    with_hits.hits = 2;
    r.win_conditions = {with_hits, cond(0, ValueType::UINT8, CompareOp::EQUALS, 0)};
    CHECK(!w.compile(r, core, &err));
    r.win_conditions = {src(0x40, ValueType::UINT8, ChainFlag::ADD_ADDRESS, CompareOp::EQUALS, 1),
                        cond(0, ValueType::UINT8, CompareOp::EQUALS, 0)};
    CHECK(!w.compile(r, core, &err));  // comparacao em ADD_ADDRESS
    r.win_conditions = {cond(0, ValueType::UINT8, CompareOp::MULTIPLY, 2)};
    CHECK(!w.compile(r, core, &err));  // aritmetica numa condicao final
    r.win_conditions = {src(0x40, ValueType::UINT8, ChainFlag::ADD_ADDRESS)};
    CHECK(!w.compile(r, core, &err));  // ponteiro sem condicao seguinte
    // Offset fora das regioes e aceito (o endereco final so existe em execucao).
    r.win_conditions = {src(0x40, ValueType::UINT8, ChainFlag::ADD_ADDRESS),
                        cond(0x5000, ValueType::UINT8, CompareOp::EQUALS, 0)};
    CHECK(w.compile(r, core, &err));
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
    test_pointers();
    test_arithmetic_sources();
    test_pointer_compile_errors();
    test_add_hits();
    test_reset_next_if();
    test_unsigned_accumulator();
    test_hits_on_chain_link();
    return finish("memory_watcher");
}
