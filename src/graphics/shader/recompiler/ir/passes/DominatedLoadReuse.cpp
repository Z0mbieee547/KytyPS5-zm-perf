#include "graphics/shader/recompiler/ir/passes/DominatedLoadReuse.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Libs::Graphics::ShaderRecompiler::IR {
namespace {

struct ValKey {
	uint32_t type = 0;
	uint64_t bits = 0;
	bool operator==(const ValKey&) const = default;
};

struct ValKeyHash {
	size_t operator()(const ValKey& k) const noexcept {
		uint64_t h = (uint64_t {k.type} * 0x9e3779b97f4a7c15ull) ^ k.bits;
		h ^= h >> 30u;
		h *= 0xbf58476d1ce4e5b9ull;
		h ^= h >> 27u;
		return static_cast<size_t>(h);
	}
};

ValKey MakeValKey(Value v) {
	v = v.Resolve();
	if (auto* inst = v.TryInstruction(); inst != nullptr) {
		return ValKey {static_cast<uint32_t>(Type::Opaque), reinterpret_cast<uintptr_t>(inst)};
	}
	return ValKey {static_cast<uint32_t>(v.RawType()), v.IsEmpty() ? 0ull : v.ImmediateBits()};
}

struct BufferDescKey {
	bool                  is_desc_inst = false;
	uint64_t              flags_or_ptr = 0;
	std::array<ValKey, 4> words {};
	bool operator==(const BufferDescKey&) const = default;
};

struct BufferDescKeyHash {
	size_t operator()(const BufferDescKey& k) const noexcept {
		uint64_t h = k.flags_or_ptr ^ (k.is_desc_inst ? 0x517cc1b727220a95ull : 0ull);
		for (const auto& w: k.words) {
			h ^= ValKeyHash {}(w) + 0x9e3779b97f4a7c15ull + (h << 6u) + (h >> 2u);
		}
		return static_cast<size_t>(h);
	}
};

BufferDescKey MakeBufferDescKey(Value buf_val) {
	buf_val = buf_val.Resolve();
	auto* inst = buf_val.TryInstruction();
	if (inst != nullptr && inst->GetOpcode() == ValueOpcode::GetBufferResource && inst->NumArgs() == 4u) {
		BufferDescKey key {};
		key.is_desc_inst = true;
		key.flags_or_ptr = inst->Flags<uint64_t>();
		for (size_t i = 0; i < 4u; ++i) key.words[i] = MakeValKey(inst->Arg(i));
		return key;
	}
	BufferDescKey key {};
	key.is_desc_inst = false;
	key.flags_or_ptr = inst != nullptr ? reinterpret_cast<uintptr_t>(inst) : buf_val.ImmediateBits();
	return key;
}

struct LoadKey {
	uint32_t              opcode = 0;
	BufferDescKey         buffer {};
	std::array<ValKey, 4> args {};
	uint32_t              kind = 0, offset = 0, secondary_offset = 0, dmask = 0;
	uint32_t              data_dwords = 0, data_bits = 0, component_index = 0, component_count = 0;
	uint32_t              data_format = 0, number_format = 0;
	uint8_t               flags_bits = 0;
	bool operator==(const LoadKey&) const = default;
};

struct LoadKeyHash {
	size_t operator()(const LoadKey& k) const noexcept {
		uint64_t h = (uint64_t {k.opcode} << 32u) ^ BufferDescKeyHash {}(k.buffer);
		auto mix = [&](uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6u) + (h >> 2u); };
		for (const auto& a: k.args) mix(ValKeyHash {}(a));
		mix((uint64_t {k.kind} << 32u) | k.offset);
		mix((uint64_t {k.secondary_offset} << 32u) | k.dmask);
		mix((uint64_t {k.data_dwords} << 32u) | k.data_bits);
		mix((uint64_t {k.component_index} << 32u) | k.component_count);
		mix((uint64_t {k.data_format} << 32u) | k.number_format);
		mix(k.flags_bits);
		return static_cast<size_t>(h);
	}
};

bool IsMemoryClobber(ValueOpcode op) {
	const auto buf = BufferAccessOf(op);
	if (buf == BufferAccess::Write || buf == BufferAccess::Atomic) return true;
	if (AddressOpcodeInfoOf(op).access == AddressAccess::Write) return true;
	const auto img = ImageOpcodeInfoOf(op).access;
	if (img == ImageAccess::Write || img == ImageAccess::Atomic) return true;
	switch (op) {
		case ValueOpcode::Barrier:
		case ValueOpcode::DataCacheInvalidate:
		case ValueOpcode::StoreCompletion: return true;
		default: return false;
	}
}

bool IsEligibleReadOnlyBufferLoad(const Program& program, const Inst& inst,
                                  const std::unordered_set<BufferDescKey, BufferDescKeyHash>& writable_buffers,
                                  DominatedLoadReuseStats& stats) {
	const auto op = inst.GetOpcode();
	if (BufferAccessOf(op) != BufferAccess::Read) return false;
	const uint32_t mem_idx = inst.Flags<MemoryFlags>().index;
	if (mem_idx >= program.memory_info.size()) return false;
	const auto& mi = program.memory_info[mem_idx];
	if (mi.kind != ResourceKind::Buffer && mi.kind != ResourceKind::ScalarBuffer) return false;
	if (mi.coherent || mi.planning_only || mi.record_keyed) return false;
	if (inst.NumArgs() < 2u) return false;
	if (writable_buffers.find(MakeBufferDescKey(inst.Arg(0))) != writable_buffers.end()) {
		stats.skipped_writable++;
		return false;
	}
	return true;
}

LoadKey MakeLoadKey(const Program& program, const Inst& inst) {
	const auto& mi = program.memory_info[inst.Flags<MemoryFlags>().index];
	LoadKey     key {};
	key.opcode = static_cast<uint32_t>(inst.GetOpcode());
	key.buffer = MakeBufferDescKey(inst.Arg(0));
	const size_t nargs = std::min<size_t>(inst.NumArgs() - 1u, key.args.size());
	for (size_t i = 0; i < nargs; ++i) key.args[i] = MakeValKey(inst.Arg(i + 1u));
	key.kind             = static_cast<uint32_t>(mi.kind);
	key.offset           = mi.offset;
	key.secondary_offset = mi.secondary_offset;
	key.dmask            = mi.dmask;
	key.data_dwords      = mi.data_dwords;
	key.data_bits        = mi.data_bits;
	key.component_index  = mi.component_index;
	key.component_count  = mi.component_count;
	key.data_format      = mi.data_format;
	key.number_format    = mi.number_format;
	key.flags_bits       = static_cast<uint8_t>((mi.data_signed ? 1u : 0u) | (mi.typed ? 2u : 0u) |
	                                            (mi.formatted ? 4u : 0u) | (mi.idxen ? 8u : 0u) |
	                                            (mi.offen ? 16u : 0u));
	return key;
}

} // namespace

bool DominatedLoadReuseEnabled() {
	static const bool enabled = [] {
		const char* value = std::getenv("KYTY_PERF_IR_DOM_LOADS");
		return value != nullptr && value[0] == '1';
	}();
	return enabled;
}

DominatedLoadReuseStats EliminateDominatedLoads(Program& program) {
	DominatedLoadReuseStats stats {};
	if (program.blocks.empty()) return stats;

	std::unordered_set<BufferDescKey, BufferDescKeyHash> writable_buffers;
	bool                                                 any_clobber_in_shader = false;
	bool                                                 any_read_load         = false;
	for (const auto* block: program.blocks) {
		for (const auto& inst: *block) {
			const auto op = inst.GetOpcode();
			if (IsMemoryClobber(op)) any_clobber_in_shader = true;
			const auto access = BufferAccessOf(op);
			if (access == BufferAccess::Read) any_read_load = true;
			else if ((access == BufferAccess::Write || access == BufferAccess::Atomic) && inst.NumArgs() >= 1u) {
				writable_buffers.insert(MakeBufferDescKey(inst.Arg(0)));
			}
		}
	}
	if (!any_read_load) return stats;

	const size_t num_blocks = program.blocks.size();
	for (size_t i = 0; i < num_blocks; ++i) program.blocks[i]->SetDefinition(static_cast<uint32_t>(i));
	struct ResetDefs {
		const BlockList& list;
		~ResetDefs() { for (auto* b: list) b->SetDefinition(0u); }
	} reset_defs {program.blocks};

	constexpr uint32_t    kUndef = UINT32_MAX;
	std::vector<uint32_t> rpo_idx(num_blocks, kUndef);
	std::vector<Block*>   postorder;
	postorder.reserve(num_blocks);
	std::vector<uint8_t>  visited(num_blocks, 0u);
	{
		struct Frame { Block* block; size_t next_succ; };
		std::vector<Frame> stack;
		stack.reserve(num_blocks);
		visited[program.blocks[0]->Definition()] = 1u;
		stack.push_back({program.blocks[0], 0u});
		while (!stack.empty()) {
			auto& top   = stack.back();
			auto  succs = top.block->ImmSuccessors();
			if (top.next_succ < succs.size()) {
				Block* next = succs[top.next_succ++];
				if (next != nullptr && !visited[next->Definition()]) {
					visited[next->Definition()] = 1u;
					stack.push_back({next, 0u});
				}
			} else {
				postorder.push_back(top.block);
				stack.pop_back();
			}
		}
	}
	std::reverse(postorder.begin(), postorder.end());
	const uint32_t n = static_cast<uint32_t>(postorder.size());
	for (uint32_t i = 0; i < n; ++i) rpo_idx[postorder[i]->Definition()] = i;

	std::vector<uint32_t> idom(n, kUndef);
	idom[0] = 0u;
	auto intersect = [&](uint32_t b1, uint32_t b2) {
		while (b1 != b2) {
			while (b1 > b2) b1 = idom[b1];
			while (b2 > b1) b2 = idom[b2];
		}
		return b1;
	};
	bool changed = true;
	while (changed) {
		changed = false;
		for (uint32_t b = 1u; b < n; ++b) {
			uint32_t new_idom = kUndef;
			for (const Block* pred: postorder[b]->ImmPredecessors()) {
				const uint32_t pidx = rpo_idx[pred->Definition()];
				if (pidx == kUndef || idom[pidx] == kUndef) continue;
				new_idom = (new_idom == kUndef) ? pidx : intersect(pidx, new_idom);
			}
			if (new_idom != kUndef && idom[b] != new_idom) {
				idom[b] = new_idom;
				changed = true;
			}
		}
	}

	std::vector<std::vector<uint32_t>> dom_children(n);
	for (uint32_t b = 1u; b < n; ++b) {
		if (idom[b] != kUndef) dom_children[idom[b]].push_back(b);
	}

	using LoadMap = std::unordered_map<LoadKey, Inst*, LoadKeyHash>;
	auto dfs = [&](auto&& self, uint32_t b, LoadMap active) -> void {
		Block*   block           = postorder[b];
		bool     is_loop_header  = block->terminator.loop_header;
		uint32_t reachable_preds = 0u;
		for (const Block* pred: block->ImmPredecessors()) {
			const uint32_t pidx = rpo_idx[pred->Definition()];
			if (pidx == kUndef) continue;
			reachable_preds++;
			if (pidx >= b) is_loop_header = true;
		}
		if (is_loop_header || (any_clobber_in_shader && reachable_preds > 1u)) {
			if (!active.empty()) stats.invalidations++;
			active.clear();
		}

		for (auto& inst: *block) {
			if (IsMemoryClobber(inst.GetOpcode())) {
				if (!active.empty()) stats.invalidations++;
				active.clear();
				continue;
			}
			if (!IsEligibleReadOnlyBufferLoad(program, inst, writable_buffers, stats)) continue;
			stats.candidate_loads++;
			const auto key = MakeLoadKey(program, inst);
			if (auto it = active.find(key); it != active.end()) {
				inst.ReplaceUsesWith(Value(it->second), true);
				stats.reused_loads++;
			} else {
				active.emplace(key, &inst);
			}
		}

		for (const uint32_t child: dom_children[b]) {
			self(self, child, active);
		}
	};

	dfs(dfs, 0u, LoadMap {});
	return stats;
}

} // namespace Libs::Graphics::ShaderRecompiler::IR
