#include "graphics/shader/recompiler/ir/passes/SsaRewrite.h"
#include "common/envRead.h"
#include "common/shaderEnv.h"

#include <algorithm>
#include <map>
#include <unordered_map>
#include <cstdint>
#include <cstdlib>
#include <type_traits>
#include <variant>

namespace Libs::Graphics::ShaderRecompiler::IR {
namespace {

struct SccTag {
	auto operator<=>(const SccTag&) const = default;
};
struct ThreadBitScalarReg {
	ScalarReg reg {};
	auto      operator<=>(const ThreadBitScalarReg&) const = default;
};
struct ScalarMaskTag {
	ScalarReg reg {};
	auto      operator<=>(const ScalarMaskTag&) const = default;
};
struct ExecTag {
	auto operator<=>(const ExecTag&) const = default;
};
struct ExecLoTag {
	auto operator<=>(const ExecLoTag&) const = default;
};
struct ExecHiTag {
	auto operator<=>(const ExecHiTag&) const = default;
};
struct VccTag {
	auto operator<=>(const VccTag&) const = default;
};
struct VccLoTag {
	auto operator<=>(const VccLoTag&) const = default;
};
struct VccHiTag {
	auto operator<=>(const VccHiTag&) const = default;
};
struct M0Tag {
	auto operator<=>(const M0Tag&) const = default;
};
struct GotoVariable {
	uint32_t index                                  = 0;
	auto     operator<=>(const GotoVariable&) const = default;
};

using Variable =
    std::variant<ScalarReg, ThreadBitScalarReg, ScalarMaskTag, VectorReg, GotoVariable, SccTag,
                 ExecTag, ExecLoTag, ExecHiTag, VccTag, VccLoTag, VccHiTag, M0Tag>;
struct DefTable {
	explicit DefTable(size_t num_blocks)
	    : block_count(num_blocks), scc(num_blocks), exec(num_blocks), exec_lo(num_blocks),
	      exec_hi(num_blocks), vcc(num_blocks), vcc_lo(num_blocks), vcc_hi(num_blocks),
	      m0(num_blocks) {}
	const Value& Get(Block* block, ScalarReg reg) {
		if (RegIndex(reg) >= NumScalarRegs) {
			EXIT("SSA scalar read index is out of range: %u", RegIndex(reg));
		}
		return block->ssa_sreg_values[RegIndex(reg)];
	}
	void Set(Block* block, ScalarReg reg, Value value) {
		if (RegIndex(reg) >= NumScalarRegs) {
			EXIT("SSA scalar write index is out of range: %u", RegIndex(reg));
		}
		block->ssa_sreg_values[RegIndex(reg)] = value;
	}
	const Value& Get(Block* block, ThreadBitScalarReg value) {
		EXIT_IF(RegIndex(value.reg) >= NumScalarRegs);
		return block->ssa_thread_bit_sreg_values[RegIndex(value.reg)];
	}
	void Set(Block* block, ThreadBitScalarReg value, Value definition) {
		EXIT_IF(RegIndex(value.reg) >= NumScalarRegs);
		block->ssa_thread_bit_sreg_values[RegIndex(value.reg)] = definition;
	}
	const Value& Get(Block* block, ScalarMaskTag value) {
		EXIT_IF(RegIndex(value.reg) >= NumScalarRegs);
		return block->ssa_sreg_mask_tags[RegIndex(value.reg)];
	}
	void Set(Block* block, ScalarMaskTag value, Value definition) {
		EXIT_IF(RegIndex(value.reg) >= NumScalarRegs);
		block->ssa_sreg_mask_tags[RegIndex(value.reg)] = definition;
	}

	const Value& Get(Block* block, VectorReg reg) {
		EXIT_IF(RegIndex(reg) >= NumVectorRegs);
		return block->ssa_vreg_values[RegIndex(reg)];
	}
	void Set(Block* block, VectorReg reg, Value value) {
		EXIT_IF(RegIndex(reg) >= NumVectorRegs);
		block->ssa_vreg_values[RegIndex(reg)] = value;
	}
	const Value& Get(Block* block, GotoVariable value) {
		auto& row = goto_variables[value.index];
		if (row.empty()) row.resize(block_count);
		return row[block->Definition()];
	}
	void Set(Block* block, GotoVariable value, Value definition) {
		auto& row = goto_variables[value.index];
		if (row.empty()) row.resize(block_count);
		row[block->Definition()] = definition;
	}

	const Value& Get(Block* block, SccTag) { return scc[block->Definition()]; }
	void         Set(Block* block, SccTag, Value value) { scc[block->Definition()] = value; }
	const Value& Get(Block* block, ExecTag) { return exec[block->Definition()]; }
	void         Set(Block* block, ExecTag, Value value) { exec[block->Definition()] = value; }
	const Value& Get(Block* block, ExecLoTag) { return exec_lo[block->Definition()]; }
	void         Set(Block* block, ExecLoTag, Value value) { exec_lo[block->Definition()] = value; }
	const Value& Get(Block* block, ExecHiTag) { return exec_hi[block->Definition()]; }
	void         Set(Block* block, ExecHiTag, Value value) { exec_hi[block->Definition()] = value; }
	const Value& Get(Block* block, VccTag) { return vcc[block->Definition()]; }
	void         Set(Block* block, VccTag, Value value) { vcc[block->Definition()] = value; }
	const Value& Get(Block* block, VccLoTag) { return vcc_lo[block->Definition()]; }
	void         Set(Block* block, VccLoTag, Value value) { vcc_lo[block->Definition()] = value; }
	const Value& Get(Block* block, VccHiTag) { return vcc_hi[block->Definition()]; }
	void         Set(Block* block, VccHiTag, Value value) { vcc_hi[block->Definition()] = value; }
	const Value& Get(Block* block, M0Tag) { return m0[block->Definition()]; }
	void         Set(Block* block, M0Tag, Value value) { m0[block->Definition()] = value; }

	size_t                                           block_count = 0;
	std::vector<Value>                               scc;
	std::vector<Value>                               exec;
	std::vector<Value>                               exec_lo;
	std::vector<Value>                               exec_hi;
	std::vector<Value>                               vcc;
	std::vector<Value>                               vcc_lo;
	std::vector<Value>                               vcc_hi;
	std::vector<Value>                               m0;
	std::unordered_map<uint32_t, std::vector<Value>> goto_variables;
};

Value InitialValue(ScalarReg) {
	return Value(0u);
}
Value InitialValue(ThreadBitScalarReg) {
	return Value(false);
}
Value InitialValue(ScalarMaskTag) {
	return Value(false);
}
Value InitialValue(VectorReg) {
	return Value(0u);
}
Value InitialValue(GotoVariable) {
	return Value(false);
}
Value InitialValue(SccTag) {
	return Value(false);
}
Value InitialValue(ExecTag) {
	return Value(false);
}
Value InitialValue(ExecLoTag) {
	return Value(0u);
}
Value InitialValue(ExecHiTag) {
	return Value(0u);
}
Value InitialValue(VccTag) {
	return Value(false);
}
Value InitialValue(VccLoTag) {
	return Value(0u);
}
Value InitialValue(VccHiTag) {
	return Value(0u);
}
Value InitialValue(M0Tag) {
	return Value(0u);
}

// KYTY_DIAG_RT_TRIPS (diagnostic, default off): a phi's register goes into the unused high half of its flags (the
// type uses the low half), so a loop watchdog report can name the loop header's values: bit 31 set, kind << 16 |
// index (kind 1 SGPR, 2 VGPR, 3 thread-bit SGPR, 4 SGPR mask, 5 goto variable, 6 SCC, 7 EXEC, 8 EXEC_LO, 9 EXEC_HI,
// 10 VCC, 11 VCC_LO, 12 VCC_HI, 13 M0).
bool PhiRegisterTags() {
	static const bool on = Common::EnvRead::RtTrips() != nullptr;
	return on;
}
template <typename T>
uint32_t PhiRegisterTag(T variable) {
	if constexpr (std::is_same_v<T, ScalarReg>) return (1u << 16u) | RegIndex(variable);
	else if constexpr (std::is_same_v<T, VectorReg>) return (2u << 16u) | RegIndex(variable);
	else if constexpr (std::is_same_v<T, ThreadBitScalarReg>) return (3u << 16u) | RegIndex(variable.reg);
	else if constexpr (std::is_same_v<T, ScalarMaskTag>) return (4u << 16u) | RegIndex(variable.reg);
	else if constexpr (std::is_same_v<T, GotoVariable>) return (5u << 16u) | (variable.index & 0xffffu);
	else if constexpr (std::is_same_v<T, SccTag>) return 6u << 16u;
	else if constexpr (std::is_same_v<T, ExecTag>) return 7u << 16u;
	else if constexpr (std::is_same_v<T, ExecLoTag>) return 8u << 16u;
	else if constexpr (std::is_same_v<T, ExecHiTag>) return 9u << 16u;
	else if constexpr (std::is_same_v<T, VccTag>) return 10u << 16u;
	else if constexpr (std::is_same_v<T, VccLoTag>) return 11u << 16u;
	else if constexpr (std::is_same_v<T, VccHiTag>) return 12u << 16u;
	else return 13u << 16u;
}
template <typename T>
void TagPhi(Inst& phi, T variable) {
	if (!PhiRegisterTags()) return;
	const uint64_t tag = (1u << 31u) | PhiRegisterTag(variable);
	phi.SetFlags(phi.Flags<uint64_t>() | (tag << 32u));
}

enum class ReadStep { Start, SetValue, PushPhiArgument };

struct ReadState {
	Block*   block = nullptr;
	Value    result;
	Inst*    phi  = nullptr;
	size_t   pred = 0;
	ReadStep step = ReadStep::Start;
};

class Pass {
public:
	explicit Pass(size_t num_blocks): incomplete_phis(num_blocks), definitions(num_blocks) {}
	template <typename T>
	void Write(T variable, Block* block, Value value) {
		definitions.Set(block, variable, value);
	}

	template <typename T>
	Value Read(T variable, Block* root) {
		stack.assign({{}, {.block = root}});
		const auto prepare_phi = [&]() {
			auto&      state        = stack.back();
			const auto predecessors = state.block->ImmPredecessors();
			if (state.pred == predecessors.size()) {
				const auto result = TryRemoveTrivialPhi(*state.phi, InitialValue(variable));
				const auto block  = state.block;
				stack.pop_back();
				stack.back().result = result;
				Write(variable, block, result);
				return;
			}
			state.step = ReadStep::PushPhiArgument;
			stack.push_back({.block = predecessors[state.pred]});
		};

		do {
			auto& state = stack.back();
			auto* block = state.block;
			switch (state.step) {
				case ReadStep::Start: {
					if (const auto& def = definitions.Get(block, variable); !def.IsEmpty()) {
						state.result = def;
					} else if (!block->IsSsaSealed()) {
						auto& phi = *block->PrependNewInst(block->begin(), ValueOpcode::Phi);
						phi.SetFlags(InitialValue(variable).GetType());
						TagPhi(phi, variable); // KYTY_DIAG_RT_TRIPS
						incomplete_phis[block->Definition()][Variable(variable)] = &phi;
						state.result                               = Value(&phi);
					} else if (const auto predecessors = block->ImmPredecessors();
					           predecessors.size() == 1) {
						state.step = ReadStep::SetValue;
						stack.push_back({.block = predecessors.front()});
						break;
					} else {
						auto& phi = *block->PrependNewInst(block->begin(), ValueOpcode::Phi);
						phi.SetFlags(InitialValue(variable).GetType());
						TagPhi(phi, variable); // KYTY_DIAG_RT_TRIPS
						Write(variable, block, Value(&phi));
						state.phi = &phi;
						prepare_phi();
						break;
					}
					[[fallthrough]];
				}
				case ReadStep::SetValue: {
					const auto result = state.result;
					Write(variable, block, result);
					stack.pop_back();
					stack.back().result = result;
					break;
				}
				case ReadStep::PushPhiArgument: {
					const auto predecessors = block->ImmPredecessors();
					state.phi->AddPhiOperand(predecessors[state.pred], state.result);
					state.pred++;
					prepare_phi();
					break;
				}
			}
		} while (stack.size() > 1);
		return stack.back().result;
	}

	void Seal(Block* block) {
		for (auto& [variable, phi]: incomplete_phis[block->Definition()]) {
			std::visit([&](auto value) { AddPhiOperands(value, *phi, block); }, variable);
		}
		block->SsaSeal();
	}

private:
	template <typename T>
	Value AddPhiOperands(T variable, Inst& phi, Block* block) {
		for (auto* predecessor: block->ImmPredecessors()) {
			phi.AddPhiOperand(predecessor, Read(variable, predecessor));
		}
		return TryRemoveTrivialPhi(phi, InitialValue(variable));
	}

	Value TryRemoveTrivialPhi(Inst& phi, Value initial_value) {
		Value same;
		for (size_t index = 0; index < phi.NumArgs(); index++) {
			const auto operand = phi.Arg(index).Resolve();
			if (operand == same.Resolve() || operand == Value(&phi)) {
				continue;
			}
			if (!same.IsEmpty()) {
				return Value(&phi);
			}
			same = operand;
		}
		if (same.IsEmpty()) {
			same = initial_value;
		}
		const auto users = phi.Uses();
		phi.ReplaceUsesWith(same);
		for (const auto& use: users) {
			if (use.user->GetOpcode() == ValueOpcode::Phi) {
				TryRemoveTrivialPhi(*use.user, initial_value);
			}
		}
		return same;
	}

	std::vector<std::map<Variable, Inst*>>                incomplete_phis;
	DefTable                                              definitions;
	std::vector<ReadState>                               stack;
};

void VisitInstruction(Pass& pass, Block* block, Inst& inst) {
	switch (inst.GetOpcode()) {
		case ValueOpcode::SetScalarRegister:
			pass.Write(inst.Arg(0).ScalarRegister(), block, inst.Arg(1));
			break;
		case ValueOpcode::SetThreadBitScalarRegister:
			pass.Write(ThreadBitScalarReg {inst.Arg(0).ScalarRegister()}, block, inst.Arg(1));
			break;
		case ValueOpcode::SetScalarMaskTag:
			pass.Write(ScalarMaskTag {inst.Arg(0).ScalarRegister()}, block, inst.Arg(1));
			break;
		case ValueOpcode::SetVectorRegister:
			pass.Write(inst.Arg(0).VectorRegister(), block, inst.Arg(1));
			break;
		case ValueOpcode::SetGotoVariable:
			pass.Write(GotoVariable {inst.Arg(0).U32()}, block, inst.Arg(1));
			break;
		case ValueOpcode::SetScc: pass.Write(SccTag {}, block, inst.Arg(0)); break;
		case ValueOpcode::SetExec: pass.Write(ExecTag {}, block, inst.Arg(0)); break;
		case ValueOpcode::SetExecLo: pass.Write(ExecLoTag {}, block, inst.Arg(0)); break;
		case ValueOpcode::SetExecHi: pass.Write(ExecHiTag {}, block, inst.Arg(0)); break;
		case ValueOpcode::SetVcc: pass.Write(VccTag {}, block, inst.Arg(0)); break;
		case ValueOpcode::SetVccLo: pass.Write(VccLoTag {}, block, inst.Arg(0)); break;
		case ValueOpcode::SetVccHi: pass.Write(VccHiTag {}, block, inst.Arg(0)); break;
		case ValueOpcode::SetM0: pass.Write(M0Tag {}, block, inst.Arg(0)); break;
		case ValueOpcode::GetScalarRegister:
			inst.ReplaceUsesWith(pass.Read(inst.Arg(0).ScalarRegister(), block));
			break;
		case ValueOpcode::GetThreadBitScalarRegister:
			inst.ReplaceUsesWith(
			    pass.Read(ThreadBitScalarReg {inst.Arg(0).ScalarRegister()}, block));
			break;
		case ValueOpcode::GetScalarMaskTag:
			inst.ReplaceUsesWith(pass.Read(ScalarMaskTag {inst.Arg(0).ScalarRegister()}, block));
			break;
		case ValueOpcode::GetVectorRegister:
			inst.ReplaceUsesWith(pass.Read(inst.Arg(0).VectorRegister(), block));
			break;
		case ValueOpcode::GetGotoVariable:
			inst.ReplaceUsesWith(pass.Read(GotoVariable {inst.Arg(0).U32()}, block));
			break;
		case ValueOpcode::GetScc: inst.ReplaceUsesWith(pass.Read(SccTag {}, block)); break;
		case ValueOpcode::GetExec: inst.ReplaceUsesWith(pass.Read(ExecTag {}, block)); break;
		case ValueOpcode::GetExecLo: inst.ReplaceUsesWith(pass.Read(ExecLoTag {}, block)); break;
		case ValueOpcode::GetExecHi: inst.ReplaceUsesWith(pass.Read(ExecHiTag {}, block)); break;
		case ValueOpcode::GetVcc: inst.ReplaceUsesWith(pass.Read(VccTag {}, block)); break;
		case ValueOpcode::GetVccLo: inst.ReplaceUsesWith(pass.Read(VccLoTag {}, block)); break;
		case ValueOpcode::GetVccHi: inst.ReplaceUsesWith(pass.Read(VccHiTag {}, block)); break;
		case ValueOpcode::GetM0: inst.ReplaceUsesWith(pass.Read(M0Tag {}, block)); break;
		default: break;
	}
}

} // namespace

void RewriteToSsa(const BlockList& blocks) {
	const size_t n = blocks.size();
	for (size_t i = 0; i < n; ++i) {
		blocks[i]->SetDefinition(static_cast<uint32_t>(i));
	}
	struct ResetDefs {
		const BlockList& list;
		~ResetDefs() {
			for (auto* b: list) b->SetDefinition(0u);
		}
	} reset_defs {blocks};
	Pass                pass(n);
	std::vector<size_t> filled_predecessors(n, 0u);
	for (auto* block: blocks) {
		if (block->ImmPredecessors().empty()) {
			pass.Seal(block);
		}
		for (auto& inst: *block) {
			VisitInstruction(pass, block, inst);
		}
		for (auto* successor: block->ImmSuccessors()) {
			if (++filled_predecessors[successor->Definition()] == successor->ImmPredecessors().size()) {
				pass.Seal(successor);
			}
		}
	}
}

} // namespace Libs::Graphics::ShaderRecompiler::IR
