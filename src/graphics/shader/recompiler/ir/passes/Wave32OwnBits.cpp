#include "graphics/shader/recompiler/ir/passes/Wave32OwnBits.h"
#include "common/shaderEnv.h"

#include <algorithm>
#include <atomic>
#include <queue>
#include <unordered_set>
#include <vector>

namespace Libs::Graphics::ShaderRecompiler::IR {

namespace {

std::atomic_int g_wave32_own_bits_override {-1};

bool IsImmediateU32(Value v, uint32_t expected) {
	v = v.Resolve();
	return v.IsImmediate() && v.GetType() == Type::U32 && v.U32() == expected;
}

bool SameValue(Value a, Value b) {
	return a.Resolve() == b.Resolve();
}

bool IsOneShlBit(Value v, const Inst* bit_inst) {
	const auto* inst = v.Resolve().TryInstruction();
	if (inst == nullptr || inst->GetOpcode() != ValueOpcode::ShiftLeftLogical32 || inst->NumArgs() < 2u) {
		return false;
	}
	return IsImmediateU32(inst->Arg(0), 1u) && inst->Arg(1).Resolve().TryInstruction() == bit_inst;
}

bool IsBitClearOf(const Inst& inst, const std::unordered_set<const Inst*>& merged_set, const Inst* bit_inst) {
	const auto op = inst.GetOpcode();
	if (inst.NumArgs() < 2u) return false;
	const Value a = inst.Arg(0).Resolve();
	const Value b = inst.Arg(1).Resolve();
	if (op == ValueOpcode::BitwiseXor32 && bit_inst != nullptr) {
		if (merged_set.contains(a.TryInstruction()) && IsOneShlBit(b, bit_inst)) return true;
		if (merged_set.contains(b.TryInstruction()) && IsOneShlBit(a, bit_inst)) return true;
	}
	if (op == ValueOpcode::BitwiseAnd32) {
		auto is_not_one_shl = [&](Value x) {
			const auto* n = x.TryInstruction();
			return n != nullptr && n->GetOpcode() == ValueOpcode::BitwiseNot32 && n->NumArgs() >= 1u &&
			       bit_inst != nullptr && IsOneShlBit(n->Arg(0), bit_inst);
		};
		auto is_sub_one = [&](Value x, const Inst* m) {
			const auto* s = x.TryInstruction();
			return s != nullptr && s->GetOpcode() == ValueOpcode::ISub32 && s->NumArgs() >= 2u &&
			       s->Arg(0).Resolve().TryInstruction() == m && IsImmediateU32(s->Arg(1), 1u);
		};
		if (const auto* ma = a.TryInstruction(); ma != nullptr && merged_set.contains(ma)) {
			if (is_not_one_shl(b) || is_sub_one(b, ma)) return true;
		}
		if (const auto* mb = b.TryInstruction(); mb != nullptr && merged_set.contains(mb)) {
			if (is_not_one_shl(a) || is_sub_one(a, mb)) return true;
		}
	}
	return false;
}

bool IsEmptyTestOn(const Inst& inst, const std::unordered_set<const Inst*>& merged_set, bool& is_eq_zero) {
	const auto op = inst.GetOpcode();
	if ((op != ValueOpcode::INotEqual32 && op != ValueOpcode::IEqual32) || inst.NumArgs() < 2u) {
		return false;
	}
	const Value a = inst.Arg(0).Resolve();
	const Value b = inst.Arg(1).Resolve();
	const bool  hit = (merged_set.contains(a.TryInstruction()) && IsImmediateU32(b, 0u)) ||
	                  (merged_set.contains(b.TryInstruction()) && IsImmediateU32(a, 0u));
	if (!hit) return false;
	is_eq_zero = (op == ValueOpcode::IEqual32);
	return true;
}

bool IsOwnBitTest(const Inst& inst, Value mask_val, const Inst* bit_inst, bool& inverted) {
	const auto op = inst.GetOpcode();
	if ((op != ValueOpcode::INotEqual32 && op != ValueOpcode::IEqual32) || inst.NumArgs() < 2u) {
		return false;
	}
	const Value a = inst.Arg(0).Resolve();
	const Value b = inst.Arg(1).Resolve();
	Value       lhs {};
	if (IsImmediateU32(b, 0u)) {
		lhs = a;
	} else if (IsImmediateU32(a, 0u)) {
		lhs = b;
	} else {
		return false;
	}
	const auto* expr = lhs.TryInstruction();
	if (expr == nullptr) return false;
	bool matched = false;
	if (expr->GetOpcode() == ValueOpcode::BitwiseAnd32 && expr->NumArgs() >= 2u) {
		const Value x = expr->Arg(0).Resolve();
		const Value y = expr->Arg(1).Resolve();
		if ((SameValue(x, mask_val) && IsOneShlBit(y, bit_inst)) ||
		    (SameValue(y, mask_val) && IsOneShlBit(x, bit_inst))) {
			matched = true;
		}
		auto is_shr_mask = [&](Value v) {
			const auto* s = v.TryInstruction();
			return s != nullptr && s->GetOpcode() == ValueOpcode::ShiftRightLogical32 && s->NumArgs() >= 2u &&
			       SameValue(s->Arg(0), mask_val) && s->Arg(1).Resolve().TryInstruction() == bit_inst;
		};
		if ((is_shr_mask(x) && IsImmediateU32(y, 1u)) || (is_shr_mask(y) && IsImmediateU32(x, 1u))) {
			matched = true;
		}
	} else if (expr->GetOpcode() == ValueOpcode::BitFieldUExtract && expr->NumArgs() >= 3u) {
		if (SameValue(expr->Arg(0), mask_val) && expr->Arg(1).Resolve().TryInstruction() == bit_inst &&
		    IsImmediateU32(expr->Arg(2), 1u)) {
			matched = true;
		}
	}
	if (!matched) return false;
	inverted = (op == ValueOpcode::IEqual32);
	return true;
}

bool IsCrossLaneOpcode(ValueOpcode op) {
	switch (op) {
		case ValueOpcode::Ballot:
		case ValueOpcode::LiveMask:
		case ValueOpcode::ReadFirstLane:
		case ValueOpcode::ReadLane:
		case ValueOpcode::WriteLane:
		case ValueOpcode::SubgroupUMinU32:
		case ValueOpcode::SubgroupUMaxU32:
		case ValueOpcode::SubgroupOrU32:
		case ValueOpcode::DppMoveU32:
		case ValueOpcode::DppUpdateU32:
		case ValueOpcode::Permlane16U32:
		case ValueOpcode::PermuteU32:
		case ValueOpcode::BpermuteU32:
		case ValueOpcode::SwizzleU32:
		case ValueOpcode::DataAppend:
		case ValueOpcode::DataConsume:
		case ValueOpcode::Barrier:
		case ValueOpcode::WaterfallRecord0Census: return true;
		default: return false;
	}
}

bool IsSelectOpcode(ValueOpcode op) {
	switch (op) {
		case ValueOpcode::SelectU1:
		case ValueOpcode::SelectU32:
		case ValueOpcode::SelectF32:
		case ValueOpcode::SelectF64: return true;
		default: return false;
	}
}

std::unordered_set<const Block*> ComputeReachable(const Block* start) {
	std::unordered_set<const Block*> seen;
	std::queue<const Block*>         q;
	if (start != nullptr) { seen.insert(start); q.push(start); }
	while (!q.empty()) {
		const Block* b = q.front(); q.pop();
		for (const Block* succ: b->ImmSuccessors()) {
			if (succ != nullptr && seen.insert(succ).second) q.push(succ);
		}
	}
	return seen;
}

std::unordered_set<const Block*> ComputeNaturalLoop(const Block* header,
                                                    const std::unordered_set<const Block*>& reach) {
	std::unordered_set<const Block*> loop_blocks;
	loop_blocks.insert(header);
	std::queue<const Block*> wl;
	for (const Block* pred: header->ImmPredecessors()) {
		if (reach.contains(pred) && loop_blocks.insert(pred).second) wl.push(pred);
	}
	if (loop_blocks.size() == 1u) {
		bool self_loop = false;
		for (const Block* pred: header->ImmPredecessors()) {
			if (pred == header) { self_loop = true; break; }
		}
		if (!self_loop) return {};
	}
	while (!wl.empty()) {
		const Block* cur = wl.front(); wl.pop();
		for (const Block* pred: cur->ImmPredecessors()) {
			if (loop_blocks.insert(pred).second) wl.push(pred);
		}
	}
	return loop_blocks;
}

const Inst* UnwrapCondition(Value cond, bool& flipped) {
	flipped = false;
	Value cur = cond.Resolve();
	for (int depth = 0; depth < 8; ++depth) {
		const auto* inst = cur.TryInstruction();
		if (inst == nullptr) return nullptr;
		if (inst->GetOpcode() == ValueOpcode::ConditionRef && inst->NumArgs() >= 1u) {
			cur = inst->Arg(0).Resolve();
			continue;
		}
		if (inst->GetOpcode() == ValueOpcode::LogicalNot && inst->NumArgs() >= 1u) {
			flipped = !flipped;
			cur     = inst->Arg(0).Resolve();
			continue;
		}
		return inst;
	}
	return nullptr;
}

bool DominatedByInLoop(const Block* header, const Block* dom, const Block* target,
                       const std::unordered_set<const Block*>& loop_blocks) {
	if (target == dom) return true;
	if (target == header) return false;
	std::unordered_set<const Block*> visited;
	std::queue<const Block*>         q;
	visited.insert(header); q.push(header);
	while (!q.empty()) {
		const Block* cur = q.front(); q.pop();
		if (cur == dom) continue;
		if (cur == target) return false;
		for (const Block* succ: cur->ImmSuccessors()) {
			if (succ != nullptr && loop_blocks.contains(succ) && visited.insert(succ).second) q.push(succ);
		}
	}
	return true;
}
bool ProveOwnBitsLoop(const Program& program, const Inst& or_inst,
                      std::unordered_set<const Inst*>& out_alike) {
	if (or_inst.NumArgs() < 1u) return false;
	const Value mask_val = or_inst.Arg(0).Resolve();

	const Block* header     = nullptr;
	const Inst*  header_phi = nullptr;
	const Inst*  bit_inst   = nullptr;
	std::unordered_set<const Inst*> merged_set;
	std::unordered_set<const Inst*> alike_candidates;
	merged_set.insert(&or_inst);

	{
		std::queue<const Inst*> q;
		q.push(&or_inst);
		while (!q.empty()) {
			const Inst* cur = q.front(); q.pop();
			for (const auto& u: cur->Uses()) {
				const Inst* user = u.user;
				if (user == nullptr) continue;
				const auto op = user->GetOpcode();
				if (op == ValueOpcode::Identity || op == ValueOpcode::ReadFirstLane) {
					if (merged_set.insert(user).second) {
						if (op == ValueOpcode::ReadFirstLane) alike_candidates.insert(user);
						q.push(user);
					}
				} else if (op == ValueOpcode::Phi) {
					const Block* pb = user->Parent();
					if (pb != nullptr) {
						const auto reach = ComputeReachable(pb);
						const auto loop  = ComputeNaturalLoop(pb, reach);
						if (!loop.empty()) {
							if (header == nullptr) {
								header     = pb;
								header_phi = user;
								merged_set.insert(user);
								q.push(user);
							} else if (header != pb) {
								return false;
							}
						}
					}
				}
			}
		}
	}

	if (header == nullptr || header_phi == nullptr) return false;
	const auto reach_from_header = ComputeReachable(header);
	const auto loop_blocks       = ComputeNaturalLoop(header, reach_from_header);
	if (loop_blocks.empty()) return false;

	for (const Block* b: loop_blocks) {
		for (const auto& inst: *b) {
			if (inst.GetOpcode() == ValueOpcode::FindILsb32 && inst.NumArgs() >= 1u &&
			    merged_set.contains(inst.Arg(0).Resolve().TryInstruction())) {
				if (bit_inst != nullptr && bit_inst != &inst) return false;
				bit_inst = &inst;
			}
		}
	}
	if (bit_inst == nullptr) return false;

	bool changed = true;
	while (changed) {
		changed = false;
		for (const Block* b: loop_blocks) {
			for (const auto& inst: *b) {
				if (merged_set.contains(&inst)) continue;
				const auto op = inst.GetOpcode();
				if ((op == ValueOpcode::Identity || op == ValueOpcode::ReadFirstLane) && inst.NumArgs() >= 1u &&
				    merged_set.contains(inst.Arg(0).Resolve().TryInstruction())) {
					merged_set.insert(&inst);
					if (op == ValueOpcode::ReadFirstLane) alike_candidates.insert(&inst);
					changed = true;
				} else if (IsBitClearOf(inst, merged_set, bit_inst)) {
					merged_set.insert(&inst);
					changed = true;
				}
			}
		}
	}

	bool saw_entry_edge = false;
	bool saw_back_edge  = false;
	for (size_t i = 0; i < header_phi->NumArgs(); ++i) {
		const Block* pred = header_phi->PhiBlock(i);
		const Inst*  val  = header_phi->Arg(i).Resolve().TryInstruction();
		if (pred == nullptr || val == nullptr || !merged_set.contains(val)) return false;
		if (loop_blocks.contains(pred)) {
			if (!IsBitClearOf(*val, merged_set, bit_inst) && val->GetOpcode() != ValueOpcode::Identity) return false;
			saw_back_edge = true;
		} else {
			saw_entry_edge = true;
		}
	}
	if (!saw_entry_edge || !saw_back_edge) return false;

	// Rule 1: `merged_set` only read by empty-test, FindILsb32, bit-clear, and exit test.
	std::unordered_set<const Inst*> empty_tests;
	for (const Inst* m: merged_set) {
		for (const auto& u: m->Uses()) {
			const Inst* user = u.user;
			if (user == nullptr || merged_set.contains(user) || user == bit_inst) continue;
			if (user->GetOpcode() == ValueOpcode::ISub32 && user->NumArgs() >= 2u &&
			    user->Arg(0).Resolve().TryInstruction() == m && IsImmediateU32(user->Arg(1), 1u)) {
				bool ok = !user->Uses().empty();
				for (const auto& su: user->Uses()) {
					if (su.user == nullptr || !merged_set.contains(su.user)) { ok = false; break; }
				}
				if (ok) continue;
			}
			bool is_eq_zero = false;
			if (IsEmptyTestOn(*user, merged_set, is_eq_zero)) {
				bool only_branch = true;
				std::queue<const Inst*> bq;
				bq.push(user);
				while (!bq.empty() && only_branch) {
					const Inst* c = bq.front(); bq.pop();
					for (const auto& cu: c->Uses()) {
						const Inst* cuser = cu.user;
						if (cuser == nullptr) continue;
						const auto cop = cuser->GetOpcode();
						if (cop == ValueOpcode::ConditionRef || cop == ValueOpcode::LogicalNot ||
						    cop == ValueOpcode::Identity) {
							bq.push(cuser);
						} else {
							only_branch = false;
							break;
						}
					}
				}
				if (only_branch) { empty_tests.insert(user); continue; }
			}
			return false;
		}
	}
	for (const Block* b: program.blocks) {
		if (b->condition.IsEmpty()) continue;
		const Inst* raw = b->condition.Resolve().TryInstruction();
		if (raw != nullptr && merged_set.contains(raw)) return false;
	}

	// Rule 2: Own-bit guard `(mask & (1 << bit)) != 0` and strictly-dominated guarded body.
	const Inst* guard_test     = nullptr;
	bool        guard_inverted = false;
	for (const Block* b: loop_blocks) {
		for (const auto& inst: *b) {
			bool inv = false;
			if (IsOwnBitTest(inst, mask_val, bit_inst, inv)) {
				if (guard_test != nullptr && guard_test != &inst) return false;
				guard_test     = &inst;
				guard_inverted = inv;
			}
		}
	}
	if (guard_test == nullptr) return false;

	std::unordered_set<const Block*> body_blocks;
	for (const Block* b: loop_blocks) {
		if (b->terminator.kind != CFG::TerminatorKind::ConditionalBranch || b->condition.IsEmpty()) continue;
		bool        flipped = false;
		const Inst* cond    = UnwrapCondition(b->condition, flipped);
		if (cond != guard_test) continue;
		const bool   true_means_has_bit = !(guard_inverted ^ flipped);
		const Block* true_entry         = true_means_has_bit ? b->terminator.true_block : b->terminator.false_block;
		const Block* false_entry        = true_means_has_bit ? b->terminator.false_block : b->terminator.true_block;
		if (true_entry == nullptr || !loop_blocks.contains(true_entry) || true_entry == false_entry) continue;
		for (const Block* cand: loop_blocks) {
			if (cand != b && cand != false_entry && DominatedByInLoop(header, true_entry, cand, loop_blocks)) {
				body_blocks.insert(cand);
			}
		}
	}
	std::unordered_set<const Inst*> header_state_phis;
	for (const auto& inst: *header) {
		if (inst.GetOpcode() == ValueOpcode::Phi && !merged_set.contains(&inst)) {
			header_state_phis.insert(&inst);
		}
	}

	// Rule 3: Outside guarded body, no side effects, no other cross-lane ops, no live-out writes, only empty-test exits.
	bool saw_empty_exit = false;
	for (const Block* b: loop_blocks) {
		const bool in_body = body_blocks.contains(b);

		bool exits_loop = false;
		for (const Block* succ: b->ImmSuccessors()) {
			if (succ != nullptr && !loop_blocks.contains(succ)) { exits_loop = true; break; }
		}
		if (exits_loop) {
			if (in_body) return false;
			if (b->terminator.kind != CFG::TerminatorKind::ConditionalBranch || b->condition.IsEmpty()) return false;
			bool        flipped = false;
			const Inst* cond    = UnwrapCondition(b->condition, flipped);
			if (cond == nullptr || !empty_tests.contains(cond)) return false;
			saw_empty_exit = true;
		}
		if (in_body) continue;

		for (const auto& inst: *b) {
			const auto op = inst.GetOpcode();
			if (inst.MayHaveSideEffects()) return false;
			if (IsCrossLaneOpcode(op)) {
				if (!(op == ValueOpcode::ReadFirstLane && alike_candidates.contains(&inst))) return false;
			}
			if (op == ValueOpcode::ConditionRef) {
				const auto br_kind = inst.Flags<CFG::BranchCondition>();
				if (br_kind != CFG::BranchCondition::ScalarInstruction) {
					bool        flipped = false;
					const Inst* base    = UnwrapCondition(Value(const_cast<Inst*>(&inst)), flipped);
					if (base != guard_test && !empty_tests.contains(base)) return false;
				}
			}

			if (merged_set.contains(&inst) || header_state_phis.contains(&inst)) continue;
			bool escapes_or_carries = false;
			for (const auto& u: inst.Uses()) {
				const Inst* user = u.user;
				if (user == nullptr) continue;
				const Block* ub = user->Parent();
				if (ub == nullptr || !loop_blocks.contains(ub)) { escapes_or_carries = true; break; }
				if (ub == header && user->GetOpcode() == ValueOpcode::Phi) { escapes_or_carries = true; break; }
			}
			if (!escapes_or_carries) continue;

			if (op == ValueOpcode::Phi) {
				bool valid_merge            = false;
				bool all_non_body_unchanged = true;
				for (size_t i = 0; i < inst.NumArgs(); ++i) {
					const Block* pred = inst.PhiBlock(i);
					const Value  v    = inst.Arg(i).Resolve();
					if (pred != nullptr && body_blocks.contains(pred)) {
						valid_merge = true;
					} else {
						const Inst* vi = v.TryInstruction();
						if (vi != nullptr && loop_blocks.contains(vi->Parent()) && !header_state_phis.contains(vi)) {
							all_non_body_unchanged = false;
						}
					}
				}
				if (valid_merge && all_non_body_unchanged) continue;
			} else if (IsSelectOpcode(op) && inst.NumArgs() >= 3u) {
				bool        flipped = false;
				const Inst* cond    = UnwrapCondition(inst.Arg(0), flipped);
				if (cond == guard_test) {
					const bool  true_means_has_bit = !(guard_inverted ^ flipped);
					const Value false_val          = (true_means_has_bit ? inst.Arg(2) : inst.Arg(1)).Resolve();
					const Inst* fvi                = false_val.TryInstruction();
					if (fvi == nullptr || !loop_blocks.contains(fvi->Parent()) || header_state_phis.contains(fvi)) {
						continue;
					}
				}
			}
			return false;
		}
	}
	if (!saw_empty_exit) return false;

	// Rule 4: No lane mask / boolean derived from `guard_test` escapes the iteration.
	{
		std::unordered_set<const Inst*> visited;
		std::queue<const Inst*>         q;
		visited.insert(guard_test);
		q.push(guard_test);
		while (!q.empty()) {
			const Inst* cur = q.front(); q.pop();
			for (const auto& u: cur->Uses()) {
				const Inst* user = u.user;
				if (user == nullptr) continue;
				const Block* ub = user->Parent();
				if (ub == nullptr || !loop_blocks.contains(ub)) return false;
				if (ub == header && user->GetOpcode() == ValueOpcode::Phi) return false;
				const auto uop = user->GetOpcode();
				if (uop == ValueOpcode::Ballot || uop == ValueOpcode::ConditionRef ||
				    uop == ValueOpcode::LogicalNot || uop == ValueOpcode::LogicalAnd ||
				    uop == ValueOpcode::LogicalOr || uop == ValueOpcode::LogicalXor ||
				    uop == ValueOpcode::Identity) {
					if (visited.insert(user).second) q.push(user);
				}
			}
		}
	}

	for (const Inst* a: alike_candidates) {
		out_alike.insert(a);
	}
	return true;
}

} // namespace

bool Wave32OwnBitsEnabled() {
	static const bool environment = [] {
		const char* value = Common::ShaderEnv::Read("KYTY_WAVE32_OWN_BITS");
		return value != nullptr && value[0] == '1';
	}();
	const int forced = g_wave32_own_bits_override.load(std::memory_order_relaxed);
	return forced < 0 ? environment : forced != 0;
}

void SetWave32OwnBitsOverride(std::optional<bool> enabled) {
	g_wave32_own_bits_override.store(enabled.has_value() ? (*enabled ? 1 : 0) : -1, std::memory_order_relaxed);
}

Wave32OwnBitsStats AnalyzeWave32OwnBits(Program& program) {
	Wave32OwnBitsStats stats {};
	program.wave32_own_bits_ors.clear();
	program.wave32_own_bits_alike.clear();

	for (const Block* block: program.blocks) {
		for (const auto& inst: *block) {
			if (inst.GetOpcode() != ValueOpcode::SubgroupOrU32) continue;
			stats.total_ors++;
			std::unordered_set<const Inst*> alike;
			if (ProveOwnBitsLoop(program, inst, alike)) {
				program.wave32_own_bits_ors.insert(&inst);
				for (const Inst* a: alike) {
					if (program.wave32_own_bits_alike.insert(a).second) {
						stats.proven_alike++;
					}
				}
				stats.proven_ors++;
			}
		}
	}
	return stats;
}

} // namespace Libs::Graphics::ShaderRecompiler::IR