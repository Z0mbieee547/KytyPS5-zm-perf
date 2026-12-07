# Workflow 01: Pre-Edit Reference & Invariant Audit

Run this checklist BEFORE editing any C++ file in `KytyPS5-zm-perf`:

1. **Check `Tried_Tested.md`:** Search by subsystem tag (`[VMA]`, `[VRAM]`, `[PIPELINE]`, `[SPIRV]`, etc.) and function name to verify this idea (or a close variant) has not already been ruled out.
2. **Read the local `CONTEXT.md`:** Open the `CONTEXT.md` inside the target subsystem folder under `src/`.
3. **Grep ALL references:** Run `git grep -n "<FunctionOrStructName>" -- src/` to list every caller, hook, destructor, and cache pointing to the target.
4. **Check cross-cutting traps:**
   - Does it touch `graphicContext.h` or `CMakeLists.txt`? -> Plan a clean ThinLTO relink (`02_build_and_sync.md`).
   - Does it alter emitted SPIR-V? -> Gate behind `shaderEnv.h` and note warm-list invalidation.
   - Does it touch `pipelineBarrier` / `pipelineBarrier2`? -> Keep `textureMove.cpp` and `commandRecorder.cpp` hooks intact.
   - Does it touch disk I/O? -> Enforce session write cap, error circuit-breaker, and shutdown ordering.
5. **Gate experimental changes:** Put new performance changes behind an opt-in or opt-out `KYTY_*` env switch so A/B testing requires zero code edits.