#include "quest_engine/memory_watcher.hpp"

#include <bit>
#include <cstdio>

namespace retrox {

namespace {

bool is_unsized_wide(ValueType t) { return t == ValueType::UINT16 || t == ValueType::UINT32; }

ValueType resolve_endian(ValueType t, Endian e) {
    if (t == ValueType::UINT16) return e == Endian::Big ? ValueType::UINT16_BE : ValueType::UINT16_LE;
    if (t == ValueType::UINT32) return e == Endian::Big ? ValueType::UINT32_BE : ValueType::UINT32_LE;
    return t;
}

bool is_big(ValueType t) {
    return t == ValueType::UINT16_BE || t == ValueType::UINT24_BE || t == ValueType::UINT32_BE;
}

uint32_t width_mask(ValueType t) {
    switch (t) {
    case ValueType::BIT0: case ValueType::BIT1: case ValueType::BIT2: case ValueType::BIT3:
    case ValueType::BIT4: case ValueType::BIT5: case ValueType::BIT6: case ValueType::BIT7:
        return 0x1;
    case ValueType::LOWER4:
    case ValueType::UPPER4: return 0xF;
    case ValueType::UINT16_LE:
    case ValueType::UINT16_BE: return 0xFFFF;
    case ValueType::UINT24_LE:
    case ValueType::UINT24_BE: return 0xFFFFFF;
    case ValueType::UINT32_LE:
    case ValueType::UINT32_BE: return 0xFFFFFFFF;
    default: return 0xFF;  // UINT8, BITCOUNT (0..8)
    }
}

uint32_t from_bcd(uint32_t v) {
    uint32_t out = 0, mul = 1;
    for (int i = 0; i < 8; ++i) {
        out += (v & 0xF) * mul;
        v >>= 4;
        mul *= 10;
    }
    return out;
}

uint32_t arith(CompareOp op, uint32_t a, uint32_t b) {
    switch (op) {
    case CompareOp::MULTIPLY: return a * b;
    case CompareOp::DIVIDE: return b ? a / b : 0;
    case CompareOp::BITWISE_AND: return a & b;
    case CompareOp::BITWISE_XOR: return a ^ b;
    case CompareOp::MODULO: return b ? a % b : 0;
    case CompareOp::ADD: return a + b;
    case CompareOp::SUBTRACT: return a - b;
    default: return a;
    }
}

bool is_source(ChainFlag f) {
    return f == ChainFlag::ADD_SOURCE || f == ChainFlag::SUB_SOURCE || f == ChainFlag::ADD_ADDRESS;
}

bool is_hit_adder(ChainFlag f) { return f == ChainFlag::ADD_HITS || f == ChainFlag::SUB_HITS; }

// Toda condicao que compara conta hits, inclusive elos AND_NEXT/OR_NEXT
// (rcheevos: N:a.1. fica verdadeira para sempre depois do primeiro hit).
bool has_own_hits(ChainFlag f) { return !is_source(f); }

std::string hex(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%X", v);
    return buf;
}

} // namespace

int MemoryWatcher::slot_for(uint32_t address, ValueType type, bool indirect) {
    if (!indirect) {
        for (size_t i = 0; i < slots_.size(); ++i)
            if (!slots_[i].indirect && slots_[i].address == address && slots_[i].type == type)
                return static_cast<int>(i);
    }
    // Indireto: um slot por operando, porque o endereco final muda com o ponteiro.
    slots_.push_back({address, type, indirect, 0, 0, 0});
    return static_cast<int>(slots_.size() - 1);
}

bool MemoryWatcher::compile_operand(const Operand& in, const IRetroCore& core, bool indirect, CompiledOperand& out,
                                    const std::string& where, std::string* error) {
    out = {};
    out.kind = in.kind;
    out.bcd = in.bcd;
    out.invert = in.invert;
    out.value = in.value;
    if (in.kind == OperandKind::VALUE) return true;
    const uint32_t bytes = value_type_bytes(in.type);
    if (indirect) {
        // Offset de ponteiro: sem regiao fixa. UINT16/UINT32 sem sufixo seguem a
        // regiao do proprio offset quando ele cai numa (senao, little-endian).
        const MemoryRegion* region = core.find_region(in.address, bytes);
        out.type = is_unsized_wide(in.type) ? resolve_endian(in.type, region ? region->endian : Endian::Little) : in.type;
        out.slot = slot_for(in.address, out.type, true);
        return true;
    }
    const MemoryRegion* region = core.find_region(in.address, bytes);
    if (!region) {
        if (error)
            *error = where + ": endereco " + hex(in.address) + " (" + std::to_string(bytes) +
                     " byte(s)) fora das regioes de memoria do core";
        return false;
    }
    out.type = is_unsized_wide(in.type) ? resolve_endian(in.type, region->endian) : in.type;
    out.slot = slot_for(in.address, out.type, false);
    return true;
}

bool MemoryWatcher::compile_list(const std::vector<Condition>& in, const IRetroCore& core, List& out,
                                 const std::string& where, std::string* error) {
    out.clear();
    bool accumulating = false;
    bool indirect = false;  // a condicao anterior foi ADD_ADDRESS
    for (size_t i = 0; i < in.size(); ++i) {
        const Condition& c = in[i];
        const std::string at = where + "[" + std::to_string(i) + "]";
        CompiledCondition cc;
        cc.op = c.op;
        cc.flag = c.flag;
        cc.hits = c.hits;
        if (!compile_operand(c.lhs, core, indirect, cc.lhs, at, error)) return false;

        if (is_source(c.flag)) {
            if (c.hits) {
                if (error) *error = at + ": ADD_SOURCE/SUB_SOURCE/ADD_ADDRESS nao aceitam hits";
                return false;
            }
            if (c.op != CompareOp::NONE && !is_arithmetic(c.op)) {
                if (error) *error = at + ": ADD_SOURCE/SUB_SOURCE/ADD_ADDRESS so aceitam operador aritmetico";
                return false;
            }
            if (is_arithmetic(c.op) && !compile_operand(c.rhs, core, indirect, cc.rhs, at, error)) return false;
            if (c.flag == ChainFlag::ADD_ADDRESS && c.lhs.kind == OperandKind::VALUE) {
                if (error) *error = at + ": ADD_ADDRESS precisa ler memoria";
                return false;
            }
            if (c.flag != ChainFlag::ADD_ADDRESS) accumulating = true;
            indirect = c.flag == ChainFlag::ADD_ADDRESS;
            out.push_back(cc);
            continue;
        }
        if (c.op == CompareOp::NONE || is_arithmetic(c.op)) {
            if (error) *error = at + ": condicao precisa de operador de comparacao";
            return false;
        }
        const bool self_compare = c.op == CompareOp::CHANGED || c.op == CompareOp::INCREASED ||
                                  c.op == CompareOp::DECREASED;
        if (self_compare) {
            if (c.lhs.kind != OperandKind::MEM || accumulating) {
                if (error) *error = at + ": CHANGED/INCREASED/DECREASED exigem um endereco simples a esquerda";
                return false;
            }
        } else if (!compile_operand(c.rhs, core, indirect, cc.rhs, at, error)) {
            return false;
        }
        accumulating = false;
        indirect = false;
        if (has_own_hits(c.flag)) {
            cc.hit_index = static_cast<int>(hit_counts_.size());
            hit_counts_.push_back(0);
        }
        out.push_back(cc);
    }
    if (!out.empty() && out.back().flag != ChainFlag::NONE) {
        if (error) *error = where + ": a lista termina com uma condicao encadeada (flag sem continuacao)";
        return false;
    }
    return true;
}

bool MemoryWatcher::compile(const Rules& rules, const IRetroCore& core, std::string* error) {
    slots_.clear();
    alts_.clear();
    locks_.clear();
    hit_counts_.clear();
    if (rules.win_conditions.empty() && rules.win_alt_groups.empty()) {
        if (error) *error = "rules.win_conditions vazio: a etapa nunca terminaria";
        return false;
    }
    if (!compile_list(rules.win_conditions, core, win_, "win_conditions", error)) return false;
    if (!compile_list(rules.fail_conditions, core, fail_, "fail_conditions", error)) return false;
    if (!compile_list(rules.pause_conditions, core, pause_, "pause_conditions", error)) return false;
    alts_.resize(rules.win_alt_groups.size());
    for (size_t g = 0; g < rules.win_alt_groups.size(); ++g) {
        if (rules.win_alt_groups[g].empty()) {
            if (error) *error = "win_alt_groups[" + std::to_string(g) + "] vazio";
            return false;
        }
        if (!compile_list(rules.win_alt_groups[g], core, alts_[g],
                          "win_alt_groups[" + std::to_string(g) + "]", error))
            return false;
    }
    for (size_t i = 0; i < rules.memory_locks.size(); ++i) {
        const MemoryLock& l = rules.memory_locks[i];
        const std::string at = "memory_locks[" + std::to_string(i) + "]";
        const bool whole_bytes = l.type == ValueType::UINT8 || l.type == ValueType::UINT16 ||
                                 l.type == ValueType::UINT16_LE || l.type == ValueType::UINT16_BE ||
                                 l.type == ValueType::UINT24_LE || l.type == ValueType::UINT24_BE ||
                                 l.type == ValueType::UINT32 || l.type == ValueType::UINT32_LE ||
                                 l.type == ValueType::UINT32_BE;
        if (!whole_bytes) {
            if (error) *error = at + ": lock so aceita tipos de bytes inteiros";
            return false;
        }
        const uint32_t bytes = value_type_bytes(l.type);
        const MemoryRegion* region = core.find_region(l.address, bytes);
        if (!region) {
            if (error) *error = at + ": endereco " + hex(l.address) + " fora das regioes de memoria do core";
            return false;
        }
        const ValueType t = is_unsized_wide(l.type) ? resolve_endian(l.type, region->endian) : l.type;
        locks_.push_back({l.address, bytes, is_big(t), l.value});
    }
    const auto count_terminals = [](const List& l) {
        size_t n = 0;
        for (const auto& c : l) n += c.flag == ChainFlag::NONE;
        return n;
    };
    win_res_.assign(count_terminals(win_), 0);
    fail_res_.assign(count_terminals(fail_), 0);
    pause_res_.assign(count_terminals(pause_), 0);
    alt_res_.resize(alts_.size());
    for (size_t g = 0; g < alts_.size(); ++g) alt_res_[g].assign(count_terminals(alts_[g]), 0);
    return true;
}

uint32_t MemoryWatcher::read_raw(const IRetroCore& core, uint32_t address, ValueType type) const {
    const uint32_t bytes = value_type_bytes(type);
    uint32_t v = 0;
    if (is_big(type)) {
        for (uint32_t i = 0; i < bytes; ++i) v = (v << 8) | core.read_mem8(address + i);
    } else {
        for (uint32_t i = 0; i < bytes; ++i) v |= static_cast<uint32_t>(core.read_mem8(address + i)) << (8 * i);
    }
    return v;
}

uint32_t MemoryWatcher::operand_value(const CompiledOperand& op) const {
    if (op.kind == OperandKind::VALUE) return op.value;
    const Slot& s = slots_[static_cast<size_t>(op.slot)];
    uint32_t raw = op.kind == OperandKind::DELTA ? s.delta : op.kind == OperandKind::PRIOR ? s.prior : s.cur;
    // A inversao vale sobre o byte lido; a extracao de bits vem depois.
    switch (op.type) {
    case ValueType::BIT0: case ValueType::BIT1: case ValueType::BIT2: case ValueType::BIT3:
    case ValueType::BIT4: case ValueType::BIT5: case ValueType::BIT6: case ValueType::BIT7:
        raw = (raw >> (static_cast<int>(op.type) - static_cast<int>(ValueType::BIT0))) & 1;
        break;
    case ValueType::LOWER4: raw &= 0xF; break;
    case ValueType::UPPER4: raw = (raw >> 4) & 0xF; break;
    case ValueType::BITCOUNT:
        return static_cast<uint32_t>(std::popcount(op.invert ? (~raw & 0xFFu) : raw));
    default: break;
    }
    if (op.invert) raw = ~raw & width_mask(op.type);
    if (op.bcd) raw = from_bcd(raw);
    return raw;
}

uint32_t MemoryWatcher::source_value(const CompiledCondition& c) const {
    const uint32_t lhs = operand_value(c.lhs);
    return is_arithmetic(c.op) ? arith(c.op, lhs, operand_value(c.rhs)) : lhs;
}

void MemoryWatcher::refresh_static(const IRetroCore& core) {
    for (auto& s : slots_) {
        if (s.indirect) continue;
        const uint32_t v = read_raw(core, s.address, s.type);
        s.delta = s.cur;
        if (v != s.cur) s.prior = s.cur;
        s.cur = v;
    }
}

void MemoryWatcher::refresh_list(const IRetroCore& core, const List& list) {
    uint32_t pointer = 0;
    for (const CompiledCondition& c : list) {
        for (const CompiledOperand* op : {&c.lhs, &c.rhs}) {
            if (op->slot < 0) continue;
            Slot& s = slots_[static_cast<size_t>(op->slot)];
            if (!s.indirect) continue;
            const uint32_t v = read_raw(core, s.address + pointer, s.type);
            s.delta = s.cur;
            if (v != s.cur) s.prior = s.cur;
            s.cur = v;
        }
        // O valor do ADD_ADDRESS vale so para a condicao seguinte.
        pointer = c.flag == ChainFlag::ADD_ADDRESS ? source_value(c) : 0;
    }
}

void MemoryWatcher::refresh_all(const IRetroCore& core) {
    refresh_static(core);
    refresh_list(core, pause_);
    refresh_list(core, fail_);
    refresh_list(core, win_);
    for (const auto& g : alts_) refresh_list(core, g);
}

void MemoryWatcher::apply_locks(IRetroCore& core) {
    for (auto& l : locks_) {
        for (uint32_t i = 0; i < l.bytes; ++i) {
            const uint32_t shift = l.big_endian ? 8 * (l.bytes - 1 - i) : 8 * i;
            core.write_mem8(l.address + i, static_cast<uint8_t>(l.value >> shift));
        }
    }
}

void MemoryWatcher::eval_list(const List& list, std::vector<uint8_t>& results) {
    // Como no rcheevos (rc_memref.c): a soma de ADD_SOURCE/SUB_SOURCE e um
    // inteiro de 32 bits sem sinal, com volta, e a comparacao tambem e sem
    // sinal. Ex.: B:131 seguido de 0xH0a1c<=1 so vale para 131 e 132.
    uint32_t accum = 0;
    int64_t added_hits = 0;  // acumulador de ADD_HITS/SUB_HITS
    bool reset_next = false; // um RESET_NEXT_IF disparou e ainda nao foi consumido
    bool have_chain = false;
    bool chain_value = false;
    ChainFlag chain_mode = ChainFlag::NONE;
    size_t out = 0;
    for (const CompiledCondition& c : list) {
        if (c.flag == ChainFlag::ADD_ADDRESS) continue;  // ja usado na leitura
        if (c.flag == ChainFlag::ADD_SOURCE) {
            accum += source_value(c);
            continue;
        }
        if (c.flag == ChainFlag::SUB_SOURCE) {
            accum -= source_value(c);
            continue;
        }
        const uint32_t left = accum + operand_value(c.lhs);
        accum = 0;
        bool r = false;
        switch (c.op) {
        case CompareOp::EQUALS: r = left == operand_value(c.rhs); break;
        case CompareOp::NOT_EQUALS: r = left != operand_value(c.rhs); break;
        case CompareOp::GREATER_THAN: r = left > operand_value(c.rhs); break;
        case CompareOp::LESS_THAN: r = left < operand_value(c.rhs); break;
        case CompareOp::GREATER_EQ: r = left >= operand_value(c.rhs); break;
        case CompareOp::LESS_EQ: r = left <= operand_value(c.rhs); break;
        case CompareOp::BIT_SET: r = (left & operand_value(c.rhs)) != 0; break;
        case CompareOp::CHANGED:
        case CompareOp::INCREASED:
        case CompareOp::DECREASED: {
            CompiledOperand prev = c.lhs;
            prev.kind = OperandKind::DELTA;
            const uint32_t before = operand_value(prev);
            r = c.op == CompareOp::CHANGED ? left != before : c.op == CompareOp::INCREASED ? left > before : left < before;
            break;
        }
        default: break;  // NONE e aritmeticos sao recusados no compile
        }
        // Ordem do rcheevos: ResetNextIf pendente zera e derruba a condicao
        // (sem aplicar a cadeia); senao aplica AND_NEXT/OR_NEXT e conta hits.
        uint32_t* n = c.hit_index >= 0 ? &hit_counts_[static_cast<size_t>(c.hit_index)] : nullptr;
        if (reset_next) {
            if (n) *n = 0;
            r = false;
        } else {
            if (have_chain) r = chain_mode == ChainFlag::AND_NEXT ? (chain_value && r) : (chain_value || r);
            // Hits: sem meta conta sempre; com meta conta ate a meta, e a
            // condicao vale enquanto a meta estiver atingida.
            if (n && c.hits) {
                if (r && *n < c.hits) ++*n;
                r = *n >= c.hits;
            } else if (n && r && *n != UINT32_MAX) {
                ++*n;
            }
        }
        have_chain = false;
        if (c.flag == ChainFlag::AND_NEXT || c.flag == ChainFlag::OR_NEXT) {
            have_chain = true;
            chain_value = r;
            chain_mode = c.flag;
            continue;  // o reset pendente segue para a proxima condicao
        }
        if (c.flag == ChainFlag::RESET_NEXT_IF) {
            reset_next = r;
            continue;
        }
        reset_next = false;
        if (c.flag == ChainFlag::ADD_HITS) {
            added_hits += *n;
            continue;
        }
        if (c.flag == ChainFlag::SUB_HITS) {
            added_hits -= *n;
            continue;
        }
        if (c.hits && added_hits != 0) {
            const int64_t total = static_cast<int64_t>(*n) + added_hits;
            r = total >= static_cast<int64_t>(c.hits);
            added_hits = 0;
        }
        results[out++] = r ? 1 : 0;
    }
}

void MemoryWatcher::arm(IRetroCore& core) {
    for (auto& n : hit_counts_) n = 0;
    apply_locks(core);
    refresh_all(core);
    for (auto& s : slots_) s.delta = s.prior = s.cur;
    last_fail_ = -1;
}

MemoryWatcher::Verdict MemoryWatcher::step(IRetroCore& core) {
    refresh_all(core);

    Verdict verdict = Verdict::Running;
    eval_list(pause_, pause_res_);
    bool paused = false;
    for (uint8_t r : pause_res_) paused = paused || r;

    if (paused) {
        verdict = Verdict::Paused;
    } else {
        eval_list(fail_, fail_res_);
        eval_list(win_, win_res_);
        for (size_t g = 0; g < alts_.size(); ++g) eval_list(alts_[g], alt_res_[g]);

        last_fail_ = -1;
        for (size_t i = 0; i < fail_res_.size(); ++i) {
            if (fail_res_[i]) {
                last_fail_ = static_cast<int>(i);
                break;
            }
        }
        bool win = true;
        for (uint8_t r : win_res_) win = win && r;
        if (!alts_.empty()) {
            bool any_alt = false;
            for (const auto& res : alt_res_) {
                bool all = true;
                for (uint8_t r : res) all = all && r;
                any_alt = any_alt || all;
            }
            win = win && any_alt;
        }
        if (last_fail_ >= 0) verdict = Verdict::Fail;
        else if (win) verdict = Verdict::Win;
    }

    apply_locks(core);
    return verdict;
}

} // namespace retrox
