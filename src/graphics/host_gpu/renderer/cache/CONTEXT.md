# Subsystem Context: GPU Caches, VMA & Barriers

> Check root `Tried_Tested.md` before changing any allocation, barrier, or host-import path.

## Key Files
- `bufferCache.cpp` — Guest-to-Vulkan buffer cache, BDA fallback imports, `PERF_DIRECT_RANGES` (`0x2010000000–0x2015E00000`), narrowed buffer barriers.
- `textureCache.cpp` — Image cache, `CollectGarbageFixed` (95% -> 90% hysteresis, `min_age=60–96`), `pipelineBarrier2` layout transitions.
- `streamBuffer.cpp` — `Buffer::ImportGuestMemory`, `GuestDirectTag`, staging/ReBAR allocations.
- `textureMove.cpp` — `Wrap_vkCmdPipelineBarrier` and `Wrap_vkCmdPipelineBarrier2` for stale-view tracking.
- `../../vma.cpp` & `../../graphicContext.h` — `vmaCreateAllocator` (`preferredLargeHeapBlockSize = 64 MiB`), `device_buffer_pool`, `GetVramBudgetState`.

## Hard Invariants (Verify All Callers Before Editing)
1. **Never bypass `native.pipelineBarrier` / `native.pipelineBarrier2`:** Both are intercepted by `textureMove.cpp` and `commandRecorder.cpp`.
2. **Never relax `requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT`** in `vma.cpp` or `streamBuffer.cpp` (risks silently placing hot buffers in slow system RAM).
3. **Never switch `Buffer::ImportGuestMemory` (`streamBuffer.cpp`) to `HOST_CACHED` (`memoryTypes[3]`):** Causes red models/flashes on area transitions (`37f05d9c`). Keep `m_coherent = true` paired with coherent uncached memory.
4. **Never re-enable `KYTY_ASYNC_HOST_COPY=1` (`6630d5b3`), deferred texture upload pacing (`41990cb9`), 16 MiB `VMA_SMALL_IMAGE_POOL` (`eb054664`), or 30 ms `GetVramBudgetState` cache (`04befb90`).**
5. **Struct changes in `graphicContext.h`** require deleting `_Build\windows\CMakeFiles\kyty_emulator.dir` for a clean ThinLTO relink.