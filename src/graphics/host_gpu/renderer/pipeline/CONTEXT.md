# Subsystem Context: Pipeline Cache, Fast-First & Precompile

> Check root `Tried_Tested.md` before modifying pipeline lookup, eviction, disk caching, or shutdown order.

## Key Files
- `pipelineCache.h` / `.cpp` — `GetComputePipeline`, `PipelineHousekeeping`, `EvictIdlePipelines`, `SaveIfDue` / mmap `PPSA26344.bin` writer, `~PipelineCache()`.
- `shaders.cpp` — `CreatePipelineInternal`, `CreateComputeOptimizedPipelineBackground`.
- `pipelineFastFirst.h` — NVIDIA `KYTY_PIPELINE_FAST_FIRST_COMPUTE=1` (fast `eDisableOptimization` build + 2 E-core background optimized swap + 60 s retire list).
- `pipelineBinaryCache.h` — `TryLoadCompute`, `SaveCompute` (`AsyncWriter` with `.tmp.<seq>` atomic rename), `Flush()`.
- `shaderPrecompile.cpp` / `reuseDisk.cpp` — Background precompile workers, `.warm` list, `PPSA26344.reuse`, and `TempSsdCache` `shader_spill.bin`.

## Hard Invariants (Verify All Callers Before Editing)
1. **Never replace `std::unique_ptr<Pipeline>` in `m_compute_pipelines`:** `m_compute_fast[256]` (`pipelineCache.h`) holds raw `Pipeline*` pointers. Always swap ONLY `found.pipeline` (`vk::Pipeline`) in place on the GPU thread inside `PipelineHousekeeping()`, and retire the old handle for 60 s.
2. **Shutdown order in `~PipelineCache()` is strict:**
   1. `m_fast_first_compute.reset()` and `m_gpl_upgrade.reset()` (joins workers while `VkShaderModule`s and `VkPipelineLayout`s are alive)
   2. `m_precompiler.reset()` (closes `shader_spill.bin` handle)
   3. `PipelineBinaryCache::Flush()`
   4. `Save()` + `m_save_thread.join()`
   5. `Common::TempSsdCache::Shutdown()` (MUST run AFTER `m_precompiler.reset()` and `m_save_thread.join()`)
3. **Vulkan spec rule (`VK_KHR_pipeline_binary`):** Never pass both a non-null `driver_cache` and `eCaptureDataKHR` to `vkCreateComputePipelines`.
4. **Warm-list staleness:** Any SPIR-V emitter change must bump the warm-list version or clear `.warm` so `--precompile-only` doesn't skip stale entries.