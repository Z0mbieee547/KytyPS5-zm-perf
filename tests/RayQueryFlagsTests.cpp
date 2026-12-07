#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "common/shaderEnv.h"
#include "graphics/shader/recompiler/backend/spirv/SpirvBuilder.h"
#include "graphics/shader/recompiler/backend/spirv/spirvEmitterRayQueryShared.h"

#include <spirv/unified1/spirv.hpp>

#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <vector>

namespace {

using namespace Libs::Graphics::ShaderRecompiler::Spirv;
using namespace Libs::Graphics::ShaderRecompiler::Spirv::Emitter::RayQueryEmit;

int g_failures = 0;

void Check(bool cond, const char* expr, int line) {
	if (!cond) {
		std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
		g_failures++;
	}
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

void SetEnvVar(const char* name, const char* value) {
#ifdef _WIN32
	_putenv_s(name, value != nullptr ? value : "");
#else
	if (value != nullptr && value[0] != '\0') setenv(name, value, 1);
	else unsetenv(name);
#endif
}

struct DecodedInst {
	uint16_t              opcode = 0;
	std::vector<uint32_t> words;
};

std::vector<DecodedInst> DecodeSpirv(const std::vector<uint32_t>& spv) {
	std::vector<DecodedInst> out;
	for (size_t i = 5; i < spv.size();) {
		const uint32_t head  = spv[i];
		const uint16_t count = static_cast<uint16_t>(head >> 16u);
		const uint16_t op    = static_cast<uint16_t>(head & 0xffffu);
		if (count == 0 || i + count > spv.size()) break;
		out.push_back({op, {spv.begin() + static_cast<std::ptrdiff_t>(i),
		                    spv.begin() + static_cast<std::ptrdiff_t>(i + count)}});
		i += count;
	}
	return out;
}

void TestEnvRegistrationAndToggle() {
	SetEnvVar("KYTY_RT_SKIP_AABBS", "");
	CHECK(RayFlagSkipAABBs == static_cast<uint32_t>(spv::RayFlagsSkipAABBsKHRMask));
	CHECK(RayFlagSkipAABBs == 0x200u);
	CHECK(!RayQuerySkipAABBsEnabled());
	CHECK(RayQuerySkipAABBsFlag() == 0u);

	SetEnvVar("KYTY_RT_SKIP_AABBS", "0");
	CHECK(!RayQuerySkipAABBsEnabled());
	CHECK(RayQuerySkipAABBsFlag() == 0u);

	SetEnvVar("KYTY_RT_SKIP_AABBS", "1");
	CHECK(RayQuerySkipAABBsEnabled());
	CHECK(RayQuerySkipAABBsFlag() == 0x200u);
	CHECK((RayFlagNoOpaque | RayQuerySkipAABBsFlag()) == (0x2u | 0x200u));
	CHECK((RayFlagCullBackFacing | RayFlagOpaque | RayQuerySkipAABBsFlag()) == (0x10u | 0x1u | 0x200u));

	SetEnvVar("KYTY_RT_SKIP_AABBS", "");
	CHECK(!RayQuerySkipAABBsEnabled());
}

std::vector<uint32_t> BuildGuardedRayQuerySpirv(uint32_t base_flags) {
	Builder b;
	b.RequireCapability(spv::CapabilityShader);
	b.RequireCapability(spv::CapabilityInt64);
	b.RequireCapability(spv::CapabilityRayQueryKHR);
	b.RequireExtension("SPV_KHR_ray_query");

	const uint32_t void_t = b.Type(spv::OpTypeVoid);
	const uint32_t fn_t   = b.Type(spv::OpTypeFunction, void_t);
	const uint32_t bool_t = b.Type(spv::OpTypeBool);
	const uint32_t u32_t  = b.Type(spv::OpTypeInt, 32u, 0u);
	const uint32_t u64_t  = b.Type(spv::OpTypeInt, 64u, 0u);
	const uint32_t f32_t  = b.Type(spv::OpTypeFloat, 32u);
	const uint32_t v3f_t  = b.Type(spv::OpTypeVector, f32_t, 3u);
	const uint32_t as_t   = b.Type(spv::OpTypeAccelerationStructureKHR);
	const uint32_t rq_t   = b.Type(spv::OpTypeRayQueryKHR);
	const uint32_t rqp_t  = b.Type(spv::OpTypePointer, spv::StorageClassFunction, rq_t);

	const uint32_t c_u64_0  = b.Constant(spv::OpConstant, u64_t, 0u, 0u);
	const uint32_t c_tlas   = b.Constant(spv::OpConstant, u64_t, 0x1000u, 0u);
	const uint32_t c_flags  = b.Constant(spv::OpConstant, u32_t, base_flags | RayQuerySkipAABBsFlag());
	const uint32_t c_mask   = b.Constant(spv::OpConstant, u32_t, 0xffu);
	const uint32_t c_f0     = b.Constant(spv::OpConstant, f32_t, 0u);
	const uint32_t c_f1     = b.Constant(spv::OpConstant, f32_t, 0x3f800000u);
	const uint32_t c_origin = b.Constant(spv::OpConstantComposite, v3f_t, c_f0, c_f0, c_f0);
	const uint32_t c_dir    = b.Constant(spv::OpConstantComposite, v3f_t, c_f0, c_f0, c_f1);

	const uint32_t fn_id = b.AllocateId();
	b.AddFunction(spv::OpFunction, void_t, fn_id, spv::FunctionControlMaskNone, fn_t);
	b.AddFunction(spv::OpLabel, b.AllocateId());
	const uint32_t rq_var = b.AllocateId();
	b.AddFunction(spv::OpVariable, rqp_t, rq_var, spv::StorageClassFunction);

	const uint32_t tlas_ok = b.AllocateId();
	b.AddFunction(spv::OpINotEqual, bool_t, tlas_ok, c_tlas, c_u64_0);
	const uint32_t then_lbl = b.AllocateId(), merge_lbl = b.AllocateId();
	b.AddFunction(spv::OpSelectionMerge, merge_lbl, spv::SelectionControlMaskNone);
	b.AddFunction(spv::OpBranchConditional, tlas_ok, then_lbl, merge_lbl);

	b.AddFunction(spv::OpLabel, then_lbl);
	const uint32_t structure = b.AllocateId();
	b.AddFunction(spv::OpConvertUToAccelerationStructureKHR, as_t, structure, c_tlas);
	b.AddFunction(spv::OpRayQueryInitializeKHR, rq_var, structure, c_flags, c_mask, c_origin, c_f0, c_dir, c_f1);
	b.AddFunction(spv::OpBranch, merge_lbl);

	b.AddFunction(spv::OpLabel, merge_lbl);
	b.AddFunction(spv::OpReturn);
	b.AddFunction(spv::OpFunctionEnd);
	return b.Build();
}

void VerifySpirvFlagsAndNullGuard(uint32_t base_flags, bool skip_aabbs) {
	SetEnvVar("KYTY_RT_SKIP_AABBS", skip_aabbs ? "1" : "0");
	const auto insts = DecodeSpirv(BuildGuardedRayQuerySpirv(base_flags));
	std::unordered_map<uint32_t, uint32_t> u32_consts;
	uint32_t tlas_ne_id = 0, emitted_flags = 0xffffffffu;
	bool saw_branch = false, saw_convert = false, saw_init = false;
	for (const auto& inst: insts) {
		if (inst.opcode == spv::OpConstant && inst.words.size() == 4) {
			u32_consts[inst.words[2]] = inst.words[3];
		} else if (inst.opcode == spv::OpINotEqual && inst.words.size() == 5) {
			tlas_ne_id = inst.words[2];
		} else if (inst.opcode == spv::OpBranchConditional && inst.words.size() == 4 && inst.words[1] == tlas_ne_id && tlas_ne_id != 0) {
			saw_branch = true;
		} else if (inst.opcode == spv::OpConvertUToAccelerationStructureKHR) {
			CHECK(saw_branch);
			saw_convert = true;
		} else if (inst.opcode == spv::OpRayQueryInitializeKHR && inst.words.size() == 9) {
			CHECK(saw_branch && saw_convert);
			saw_init = true;
			CHECK(u32_consts.contains(inst.words[3]));
			if (u32_consts.contains(inst.words[3])) emitted_flags = u32_consts[inst.words[3]];
		}
	}
	CHECK(saw_branch && saw_convert && saw_init);
	CHECK(emitted_flags == (base_flags | (skip_aabbs ? 0x200u : 0u)));
}

} // namespace

int main() {
	TestEnvRegistrationAndToggle();
	VerifySpirvFlagsAndNullGuard(0u, false);
	VerifySpirvFlagsAndNullGuard(0u, true);
	VerifySpirvFlagsAndNullGuard(RayFlagNoOpaque, false);
	VerifySpirvFlagsAndNullGuard(RayFlagNoOpaque, true);
	VerifySpirvFlagsAndNullGuard(RayFlagCullBackFacing | RayFlagCullNoOpaque, false);
	VerifySpirvFlagsAndNullGuard(RayFlagCullBackFacing | RayFlagCullNoOpaque, true);
	SetEnvVar("KYTY_RT_SKIP_AABBS", "");
	if (g_failures != 0) {
		std::fprintf(stderr, "RayQueryFlagsTests: %d failure(s)\n", g_failures);
		return 1;
	}
	std::printf("RayQueryFlagsTests: ALL PASSED\n");
	return 0;
}