#pragma once

#include "graphics/shader/recompiler/ir/ShaderIR.h"

#include <cstdint>
#include <optional>

namespace Libs::Graphics::ShaderRecompiler::IR {

struct Wave32OwnBitsStats {
	uint32_t total_ors    = 0;
	uint32_t proven_ors   = 0;
	uint32_t proven_alike = 0;
};

// Opt-in toggle: KYTY_WAVE32_OWN_BITS=1 (default OFF).
[[nodiscard]] bool Wave32OwnBitsEnabled();
void               SetWave32OwnBitsOverride(std::optional<bool> enabled);

// Proves which SubgroupOrU32(mask) instructions only steer a scalarized loop over each lane's
// own bits, allowing native Wave32 execution without cross-wave LDS/barrier emulation.
// Populates program.wave32_own_bits_ors and program.wave32_own_bits_alike.
Wave32OwnBitsStats AnalyzeWave32OwnBits(Program& program);

} // namespace Libs::Graphics::ShaderRecompiler::IR