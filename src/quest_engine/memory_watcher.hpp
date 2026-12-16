#pragma once
// Avaliador das regras de uma etapa, quadro a quadro, sobre a RAM do core.
//
// compile() valida e prepara tudo (aloca aqui); arm() e step() nao alocam.
// Ordem por quadro: o core roda o quadro, step() le a memoria, avalia pausa,
// falha e vitoria, e por ultimo reaplica os memory_locks para o proximo quadro.
#include <string>
#include <vector>

#include "core_abi/iretro_core.hpp"
#include "quest_engine/rules.hpp"

namespace retrox {

class MemoryWatcher {
public:
    enum class Verdict { Running, Paused, Win, Fail };

    // Valida enderecos contra as regioes do core e resolve UINT16/UINT32 sem
    // sufixo para a ordem nativa da regiao. false + erro legivel se invalido.
    bool compile(const Rules& rules, const IRetroCore& core, std::string* error);

    // Zera hits, fotografa a memoria atual como delta/prior e aplica os locks.
    // Chamar no inicio da etapa e a cada retry.
    void arm(IRetroCore& core);

    Verdict step(IRetroCore& core);

    // Indice da condicao logica de falha que disparou no ultimo Fail (-1 se nenhuma).
    int last_fail_index() const { return last_fail_; }
    size_t memory_slots() const { return slots_.size(); }

private:
    struct CompiledOperand {
        OperandKind kind = OperandKind::VALUE;
        ValueType type = ValueType::UINT8;
        bool bcd = false, invert = false;
        uint32_t value = 0;
        int slot = -1;
    };
    struct CompiledCondition {
        CompiledOperand lhs, rhs;
        CompareOp op = CompareOp::EQUALS;
        ChainFlag flag = ChainFlag::NONE;
        uint32_t hits = 0;
        int hit_index = -1;  // so nas terminais
    };
    using List = std::vector<CompiledCondition>;
    struct Slot {
        uint32_t address;
        ValueType type;  // ja resolvido (com endianness)
        uint32_t cur, delta, prior;
    };
    struct Lock {
        uint32_t address;
        uint32_t bytes;
        bool big_endian;
        uint32_t value;
    };

    bool compile_list(const std::vector<Condition>& in, const IRetroCore& core, List& out,
                      const std::string& where, std::string* error);
    bool compile_operand(const Operand& in, const IRetroCore& core, CompiledOperand& out,
                         const std::string& where, std::string* error);
    int slot_for(uint32_t address, ValueType type);

    uint32_t read_raw(const IRetroCore& core, uint32_t address, ValueType type) const;
    uint32_t operand_value(const CompiledOperand& op) const;
    // Avalia uma lista e devolve, por condicao logica, o resultado (no buffer).
    void eval_list(const List& list, std::vector<uint8_t>& results);

    std::vector<Slot> slots_;
    List win_, fail_, pause_;
    std::vector<List> alts_;
    std::vector<Lock> locks_;
    std::vector<uint32_t> hit_counts_;
    // Buffers de resultado pre-alocados (um por lista).
    std::vector<uint8_t> win_res_, fail_res_, pause_res_;
    std::vector<std::vector<uint8_t>> alt_res_;
    int last_fail_ = -1;
};

} // namespace retrox
