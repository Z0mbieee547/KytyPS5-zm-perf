# Subsystem Context: RDNA2 Shader Recompiler, IR & SPIR-V

> Check root `Tried_Tested.md` before adding IR passes or changing SPIR-V emission.

## Key Files
- `ShaderRecompiler.cpp` — Top-level IR pass pipeline registration.
- `ir/passes/` — `ConstantPropagation.cpp`, `DeadCodeElimination.cpp`, `ReadLaneElimination.cpp`, `DominatedLoadReuse.cpp`, `ShaderInfoCollection.cpp`, `RayQueryTraversal.cpp`.
- `backend/spirv/SpirvEmitter.cpp`, `spirvEmitterAnalysis.cpp`, `spirvEmitterImage.cpp`, `spirvEmitterAluHelpers.cpp`, `spirvEmitterFlow.cpp`, `spirvEmitterMemoryHelpers.cpp`.
- `src/common/shaderEnv.h` — Environment variables included in the shader cache key.

## Hard Invariants (Verify All Callers Before Editing)
1. **Cache key isolation:** Any new opt-in IR or SPIR-V optimization MUST be registered in `src/common/shaderEnv.h` so toggling it never pollutes the default `_PipelineCache\PPSA26344.bin`.
2. **Static vs. dynamic samplers (`spirvEmitterAnalysis.cpp`):** Only `LoadSamplerDescriptor` may cache entry-block static samplers; leave `LoadSamplerDescriptorAt` untouched with `DecorationNonUniform`.
3. **Never enable `DenormFlushToZero` (`spirvEmitterAluHelpers.cpp`):** Turns Atsu's kimono, NPC hats, and saddle parts black in Ghost of Yotei.
4. **Never force Early-Z globally (`8f2b10b` reverted):** Only safe if strictly gated on PS5's `DEPTH_BEFORE_SHADER` register bit.
5. **Do NOT extend `DominatedLoadReuse` to cheap integer ALU (`IAdd32`/`IMul32`/`BitfieldExtract`):** Extends VGPR live ranges on RTX 5070 and hurts occupancy.
6. **Note:** `GetShaderOptimizationType()` (`emulatorConfig.cpp`) has zero callers in `src/graphics/shader/`.