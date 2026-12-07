# Subsystem Context: Guest Memory, Address Space & Protection

> Check root `Tried_Tested.md` before changing virtual memory mapping or `VirtualProtect` behavior.

## Key Files
- `memoryAddressSpace.h` / `memoryAddressSpace.inc` — Guest direct/flexible memory mappings (`CreateFileMappingA` + `MapViewOfFile3`), `Protect`, `ProtectTransient`, `ProtectMappedUnlocked` thread-local cache (`a1df7cbd`).
- `memory.cpp` — `DirectRangeQuiet` and page-fault coordination with `BufferCache`.

## Hard Invariants (Verify All Callers Before Editing)
1. **`m_mapped_generation`:** Every mutation to `m_mapped` (`emplace`, `erase`, or any future `clear`) MUST happen under exclusive `m_mutex` and increment `m_mapped_generation` so the thread-local cache in `ProtectMappedUnlocked` never serves a stale mapping.
2. **Never skip `VirtualProtect` blindly on hot pages (`c63adc3` reverted):** Causes stale-memory visual/data corruption.
3. **No `MEM_WRITE_WATCH` on section views:** Windows `MEM_WRITE_WATCH` does not work on `MapViewOfFile3` section views required for PS5 direct-memory aliasing.
4. **No virtual-address grooming hacks (`vkMapMemory` fixed-address tricks):** Breaks `MapViewOfFile3` aliasing and `UnmapDirect`.