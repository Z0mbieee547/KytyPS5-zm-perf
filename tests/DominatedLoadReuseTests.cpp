#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "graphics/shader/recompiler/ir/passes/DeadCodeElimination.h"
#include "graphics/shader/recompiler/ir/passes/DominatedLoadReuse.h"

#include <cstdio>
#include <memory>

namespace {
using namespace Libs::Graphics::ShaderRecompiler::IR;
int g_failures = 0;
void Check(bool cond, const char* expr, int line) {
	if (!cond) { std::fprintf(stderr, "FAIL line %d: %s\n", line, expr); g_failures++; }
}
#define CHECK(expr) Check((expr), #expr, __LINE__)

Block* AddBlock(Program& prog) {
	auto blk = std::make_unique<Block>();
	blk->id  = static_cast<uint32_t>(prog.blocks.size());
	Block* p = blk.get();
	prog.block_storage.push_back(std::move(blk));
	prog.blocks.push_back(p);
	return p;
}

uint64_t AddMemInfo(Program& prog, ResourceKind kind, bool coherent = false, bool record_keyed = false) {
	MemoryInfo mi {};
	mi.kind = kind; mi.coherent = coherent; mi.record_keyed = record_keyed;
	mi.data_bits = 32u; mi.data_dwords = 1u;
	const uint32_t idx = static_cast<uint32_t>(prog.memory_info.size());
	prog.memory_info.push_back(mi);
	MemoryFlags mf {}; mf.index = idx;
	uint64_t raw = 0; std::memcpy(&raw, &mf, sizeof(mf));
	return raw;
}

void TestCrossBlockDominatedReuse() {
	Program prog;
	Block *entry = AddBlock(prog), *then_b = AddBlock(prog), *else_b = AddBlock(prog), *merge = AddBlock(prog);
	entry->AddBranch(then_b); entry->AddBranch(else_b); then_b->AddBranch(merge); else_b->AddBranch(merge);
	const uint64_t mi = AddMemInfo(prog, ResourceKind::Buffer);
	Inst& buf1  = entry->AppendNewInst(ValueOpcode::GetBufferResource, {Value(1u), Value(2u), Value(3u), Value(4u)});
	Inst& load1 = entry->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf1), Value(0u), Value(16u), Value(0u), Value(true)}, mi);
	Inst& buf2  = then_b->AppendNewInst(ValueOpcode::GetBufferResource, {Value(1u), Value(2u), Value(3u), Value(4u)});
	Inst& load2 = then_b->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf2), Value(0u), Value(16u), Value(0u), Value(true)}, mi);
	Inst& use2  = then_b->AppendNewInst(ValueOpcode::IAdd32, {Value(&load2), Value(1u)});
	Inst& load3 = merge->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf1), Value(0u), Value(16u), Value(0u), Value(true)}, mi);
	Inst& use3  = merge->AppendNewInst(ValueOpcode::IAdd32, {Value(&load3), Value(2u)});
	const auto stats = EliminateDominatedLoads(prog);
	CHECK(stats.reused_loads == 2u);
	CHECK(use2.Arg(0).ResolveInstruction() == &load1);
	CHECK(use3.Arg(0).ResolveInstruction() == &load1);
}

void TestWritableAndCoherentNeverReused() {
	Program prog; Block* b = AddBlock(prog);
	const uint64_t mi_ro = AddMemInfo(prog, ResourceKind::Buffer, false, false);
	const uint64_t mi_coh = AddMemInfo(prog, ResourceKind::Buffer, true, false);
	const uint64_t mi_rk = AddMemInfo(prog, ResourceKind::Buffer, false, true);
	Inst& buf_w = b->AppendNewInst(ValueOpcode::GetBufferResource, {Value(10u), Value(20u), Value(30u), Value(40u)});
	b->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf_w), Value(0u), Value(0u), Value(0u), Value(true)}, mi_ro);
	b->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf_w), Value(0u), Value(0u), Value(0u), Value(true)}, mi_ro);
	b->AppendNewInst(ValueOpcode::StoreBufferU32, {Value(&buf_w), Value(0u), Value(0u), Value(0u), Value(99u), Value(true)}, mi_ro);
	Inst& buf_c = b->AppendNewInst(ValueOpcode::GetBufferResource, {Value(50u), Value(60u), Value(70u), Value(80u)});
	b->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf_c), Value(0u), Value(0u), Value(0u), Value(true)}, mi_coh);
	b->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf_c), Value(0u), Value(0u), Value(0u), Value(true)}, mi_coh);
	b->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf_c), Value(0u), Value(4u), Value(0u), Value(true)}, mi_rk);
	b->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf_c), Value(0u), Value(4u), Value(0u), Value(true)}, mi_rk);
	const auto stats = EliminateDominatedLoads(prog);
	CHECK(stats.reused_loads == 0u);
	CHECK(stats.skipped_writable == 2u);
}

void TestBarrierLoopAndExecMask() {
	Program prog;
	Block *entry = AddBlock(prog), *header = AddBlock(prog), *body = AddBlock(prog);
	entry->AddBranch(header); header->AddBranch(body); body->AddBranch(header);
	const uint64_t mi = AddMemInfo(prog, ResourceKind::ScalarBuffer);
	Inst& buf = entry->AppendNewInst(ValueOpcode::GetBufferResource, {Value(7u), Value(8u), Value(9u), Value(10u)});
	entry->AppendNewInst(ValueOpcode::ReadConstBuffer, {Value(&buf), Value(12u)}, mi);
	entry->AppendNewInst(ValueOpcode::Barrier);
	entry->AppendNewInst(ValueOpcode::ReadConstBuffer, {Value(&buf), Value(12u)}, mi);
	Inst& l2 = header->AppendNewInst(ValueOpcode::ReadConstBuffer, {Value(&buf), Value(12u)}, mi);
	Inst& l3 = body->AppendNewInst(ValueOpcode::ReadConstBuffer, {Value(&buf), Value(12u)}, mi);
	Inst& use = body->AppendNewInst(ValueOpcode::IAdd32, {Value(&l3), Value(1u)});
	const uint64_t mi_b = AddMemInfo(prog, ResourceKind::Buffer);
	body->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf), Value(0u), Value(0u), Value(0u), Value(false)}, mi_b);
	body->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(&buf), Value(0u), Value(0u), Value(0u), Value(true)}, mi_b);
	const auto stats = EliminateDominatedLoads(prog);
	CHECK(stats.reused_loads == 1u);
	CHECK(stats.invalidations >= 2u);
	CHECK(use.Arg(0).ResolveInstruction() == &l2);
}
} // namespace

int main() {
	TestCrossBlockDominatedReuse();
	TestWritableAndCoherentNeverReused();
	TestBarrierLoopAndExecMask();
	if (g_failures != 0) { std::fprintf(stderr, "DominatedLoadReuseTests FAILED (%d)\n", g_failures); return 1; }
	std::printf("DominatedLoadReuseTests PASSED\n");
	return 0;
}
