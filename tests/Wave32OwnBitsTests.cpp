#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "graphics/shader/recompiler/ir/passes/Wave32OwnBits.h"

#include <cstdio>
#include <cstring>
#include <memory>

namespace {
using namespace Libs::Graphics::ShaderRecompiler::IR;
using namespace Libs::Graphics::ShaderRecompiler::CFG;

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

uint64_t AddMemInfo(Program& prog) {
	MemoryInfo mi {};
	mi.kind = ResourceKind::Buffer; mi.data_bits = 32u; mi.data_dwords = 1u;
	const uint32_t idx = static_cast<uint32_t>(prog.memory_info.size());
	prog.memory_info.push_back(mi);
	MemoryFlags mf {}; mf.index = idx;
	uint64_t raw = 0; std::memcpy(&raw, &mf, sizeof(mf));
	return raw;
}

struct LightLoopFixture {
	Program  prog;
	Block*   entry = nullptr;
	Block*   hdr   = nullptr;
	Block*   guard = nullptr;
	Block*   body  = nullptr;
	Block*   latch = nullptr;
	Block*   exit  = nullptr;
	Inst*    buf   = nullptr;
	Inst*    mask  = nullptr;
	Inst*    sg_or = nullptr;
	Inst*    m_phi = nullptr;
	Inst*    rfl   = nullptr;
	Inst*    bit   = nullptr;
	Inst*    gcond = nullptr;
	uint64_t mi    = 0;

	void Build(bool wrong_mask = false) {
		entry = AddBlock(prog); hdr = AddBlock(prog); guard = AddBlock(prog);
		body  = AddBlock(prog); latch = AddBlock(prog); exit = AddBlock(prog);
		mi    = AddMemInfo(prog);

		entry->AddBranch(hdr); entry->terminator.kind = TerminatorKind::Branch;

		hdr->AddBranch(guard); hdr->AddBranch(exit);
		hdr->terminator.kind = TerminatorKind::ConditionalBranch;
		hdr->terminator.true_block = guard; hdr->terminator.false_block = exit;
		hdr->terminator.loop_header = true;

		guard->AddBranch(body); guard->AddBranch(latch);
		guard->terminator.kind = TerminatorKind::ConditionalBranch;
		guard->terminator.true_block = body; guard->terminator.false_block = latch;

		body->AddBranch(latch); body->terminator.kind = TerminatorKind::Branch;
		latch->AddBranch(hdr);  latch->terminator.kind = TerminatorKind::Branch;
		exit->terminator.kind = TerminatorKind::Return;

		buf  = &entry->AppendNewInst(ValueOpcode::GetBufferResource, {Value(1u), Value(2u), Value(3u), Value(4u)});
		mask = &entry->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(buf), Value(0u), Value(0u), Value(0u), Value(true)}, mi);
		Inst* other_mask = &entry->AppendNewInst(ValueOpcode::LoadBufferU32, {Value(buf), Value(0u), Value(4u), Value(0u), Value(true)}, mi);
		sg_or = &entry->AppendNewInst(ValueOpcode::SubgroupOrU32, {Value(mask)});

		m_phi = &hdr->AppendNewInst(ValueOpcode::Phi);
		Inst& acc_phi = hdr->AppendNewInst(ValueOpcode::Phi);
		Inst& ne0     = hdr->AppendNewInst(ValueOpcode::INotEqual32, {Value(m_phi), Value(0u)});
		Inst& cref    = hdr->AppendNewInst(ValueOpcode::ConditionRef, {Value(&ne0)},
		                                   static_cast<uint64_t>(BranchCondition::ScalarInstruction));
		hdr->condition = Value(&cref);

		rfl = &guard->AppendNewInst(ValueOpcode::ReadFirstLane, {Value(m_phi), Value(true)});
		bit = &guard->AppendNewInst(ValueOpcode::FindILsb32, {Value(rfl)});
		Inst& one_shl = guard->AppendNewInst(ValueOpcode::ShiftLeftLogical32, {Value(1u), Value(bit)});
		Inst& masked  = guard->AppendNewInst(ValueOpcode::BitwiseAnd32,
		                                     {Value(wrong_mask ? other_mask : mask), Value(&one_shl)});
		gcond = &guard->AppendNewInst(ValueOpcode::INotEqual32, {Value(&masked), Value(0u)});
		guard->condition = Value(gcond);

		Inst& acc_new = body->AppendNewInst(ValueOpcode::IAdd32, {Value(&acc_phi), Value(bit)});
		body->AppendNewInst(ValueOpcode::StoreBufferU32, {Value(buf), Value(0u), Value(8u), Value(0u), Value(&acc_new), Value(true)}, mi);

		Inst& acc_merge = latch->AppendNewInst(ValueOpcode::Phi);
		acc_merge.AddPhiOperand(body, Value(&acc_new));
		acc_merge.AddPhiOperand(guard, Value(&acc_phi));
		Inst& m_next = latch->AppendNewInst(ValueOpcode::BitwiseXor32, {Value(rfl), Value(&one_shl)});

		m_phi->AddPhiOperand(entry, Value(sg_or));
		m_phi->AddPhiOperand(latch, Value(&m_next));
		acc_phi.AddPhiOperand(entry, Value(0u));
		acc_phi.AddPhiOperand(latch, Value(&acc_merge));

		exit->AppendNewInst(ValueOpcode::StoreBufferU32, {Value(buf), Value(0u), Value(12u), Value(0u), Value(&acc_phi), Value(true)}, mi);
	}
};

void TestValidScalarizedLightLoop() {
	LightLoopFixture f; f.Build();
	const auto stats = AnalyzeWave32OwnBits(f.prog);
	CHECK(stats.total_ors == 1u);
	CHECK(stats.proven_ors == 1u);
	CHECK(stats.proven_alike == 1u);
	CHECK(f.prog.wave32_own_bits_ors.contains(f.sg_or));
	CHECK(f.prog.wave32_own_bits_alike.contains(f.rfl));
}

void TestEscapingSubgroupOrRejected() {
	LightLoopFixture f; f.Build();
	f.exit->AppendNewInst(ValueOpcode::StoreBufferU32, {Value(f.buf), Value(0u), Value(16u), Value(0u), Value(f.sg_or), Value(true)}, f.mi);
	const auto stats = AnalyzeWave32OwnBits(f.prog);
	CHECK(stats.total_ors == 1u);
	CHECK(stats.proven_ors == 0u);
	CHECK(f.prog.wave32_own_bits_ors.empty());
}

void TestUnguardedSideEffectRejected() {
	LightLoopFixture f; f.Build();
	f.guard->AppendNewInst(ValueOpcode::StoreBufferU32, {Value(f.buf), Value(0u), Value(20u), Value(0u), Value(f.bit), Value(true)}, f.mi);
	const auto stats = AnalyzeWave32OwnBits(f.prog);
	CHECK(stats.proven_ors == 0u);
}

void TestEscapingLaneMaskRejected() {
	LightLoopFixture f; f.Build();
	Inst& b = f.guard->AppendNewInst(ValueOpcode::Ballot, {Value(f.gcond)});
	f.exit->AppendNewInst(ValueOpcode::CompositeExtractU32x4, {Value(&b), Value(0u)});
	const auto stats = AnalyzeWave32OwnBits(f.prog);
	CHECK(stats.proven_ors == 0u);
}

void TestWrongMaskRejected() {
	LightLoopFixture f; f.Build(true);
	const auto stats = AnalyzeWave32OwnBits(f.prog);
	CHECK(stats.proven_ors == 0u);
}
} // namespace

int main() {
	TestValidScalarizedLightLoop();
	TestEscapingSubgroupOrRejected();
	TestUnguardedSideEffectRejected();
	TestEscapingLaneMaskRejected();
	TestWrongMaskRejected();
	if (g_failures != 0) {
		std::fprintf(stderr, "Wave32OwnBitsTests FAILED (%d)\n", g_failures);
		return 1;
	}
	std::printf("Wave32OwnBitsTests PASSED (5/5)\n");
	return 0;
}