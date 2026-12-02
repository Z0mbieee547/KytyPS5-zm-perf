#pragma once

#include "graphics/shader/recompiler/ir/ShaderIR.h"

#include <cstdint>

namespace Libs::Graphics::ShaderRecompiler::IR {

struct DominatedLoadReuseStats {
	uint32_t reused_loads     = 0;
	uint32_t candidate_loads  = 0;
	uint32_t skipped_writable = 0;
	uint32_t invalidations    = 0;
};

// Opt-in toggle: KYTY_PERF_IR_DOM_LOADS=1 (default OFF).
[[nodiscard]] bool DominatedLoadReuseEnabled();

// Cross-block dominated read-only buffer load CSE pass.
// Only reuses identical non-coherent read-only Buffer/ScalarBuffer loads across dominated blocks,
// invalidating on any store, atomic, barrier, data-cache invalidate, or loop header back-edge.
DominatedLoadReuseStats EliminateDominatedLoads(Program& program);

} // namespace Libs::Graphics::ShaderRecompiler::IR
