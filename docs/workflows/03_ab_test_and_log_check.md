# Workflow 03: Gameplay A/B Test & Log Gate

Before keeping any optimization on `main`:

1. **Warm-cache A/B run:** Test the exact same heavy -> light -> heavy area loop (open grass pan + 4,200-draw inn) with the new switch OFF vs. ON.
2. **Check the latest `_Build\windows\_Logs\kyty-*.log`:**
   - `0` `ErrorDeviceLost` / `0` `FATAL_FRAMES` / `0` `FAULT_PAGE`
   - `Frame rate over 100.00ms` count and `%` <= baseline (`73` / `2.5%` on `3f1dddfb`)
   - VRAM stays safely under driver budget (`< 10.0 GB` on 12 GB RTX 5070), RAM `< 26 GB` on 32 GB PC
   - Zero visual artifacts (no red models, black clothing, missing surfaces, flashes, or stretched polygons)
3. **Record the outcome in `Tried_Tested.md`:** Whether kept or reverted, append a complete entry using the template in `Tried_Tested.md` with the exact log filename, metrics, root cause, and retry condition.