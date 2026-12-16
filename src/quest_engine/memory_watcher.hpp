#pragma once
// Avaliador das regras de uma etapa, quadro a quadro, sobre a RAM do core.
//
// compile() valida e prepara tudo (aloca aqui); arm() e step() nao alocam.
// Ordem por quadro: o core roda o quadro e step() faz duas passadas:
//   1. leitura: atualiza todos os valores de memoria (cur, delta, prior),
//      seguindo as cadeias de ponteiros (ADD_ADDRESS). Roda sempre, mesmo em
//      pausa, para o delta nunca ficar velho.
//   2. avaliacao: pausa, falha e vitoria, so com os valores ja lidos.
// Por ultimo reaplica os memory_locks para o proximo quadro.
#include <string>
#include <vector>

#include "core_abi/iretro_core.hpp"
#include "quest_engine/rules.hpp"

namespace retrox {

class MemoryWatcher {
public:
    enum class Verdict { Running, Paused, Win, Fail };

    // Valida enderecos contra as regioes do core e resolve UINT16/UINT32 sem
    // sufixo para a ordem nativa da regiao. Operandos depois de ADD_ADDRESS sao
    // offsets: o endereco final so existe em tempo de execucao (fora das
    // regioes, a leitura da 0). false + erro legivel se invalido.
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
        int hit_index = -1;  // terminais e ADD_HITS/SUB_HITS
    };
    using List = std::vector<CompiledCondition>;
    struct Slot {
        uint32_t address;  // absoluto, ou offset quando indireto
        ValueType type;    // ja resolvido (com endianness)
        bool indirect;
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
    bool compile_operand(const Operand& in, const IRetroCore& core, bool indirect, CompiledOperand& out,
                         const std::string& where, std::string* error);
    int slot_for(uint32_t address, ValueType type, bool indirect);

    uint32_t read_raw(const IRetroCore& core, uint32_t address, ValueType type) const;
    uint32_t operand_value(const CompiledOperand& op) const;
    uint32_t source_value(const CompiledCondition& c) const;  // lado esquerdo com aritmetica
    void refresh_static(const IRetroCore& core);
    void refresh_list(const IRetroCore& core, const List& list);
    void refresh_all(const IRetroCore& core);
    void apply_locks(IRetroCore& core);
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
