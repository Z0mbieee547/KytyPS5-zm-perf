#ifndef COMMON_INCLUDE_COMMON_LIVECONTROL_H_
#define COMMON_INCLUDE_COMMON_LIVECONTROL_H_

#include <atomic>
#include <cstdint>
#include <string_view>

// Lightweight live control & A/B switch layer (KYTY_LIVE_FILE):
// - Zero overhead when KYTY_LIVE_FILE is unset (no background thread; NotePresent is one relaxed load).
// - LiveSwitch::Find("name", fallback) returns a persistent atomic<int64_t>& initialized from KYTY_<NAME> (if set)
//   or fallback, and can be toggled live mid-game via `set <name> <value>` in KYTY_LIVE_FILE.
// - Commands in KYTY_LIVE_FILE (triggered whenever the first line `id <N>` changes):
//     set <name> <value>           toggle any LiveSwitch live
//     switches                     list all registered LiveSwitch values
//     measure <seconds> [label]    measure clean presented FPS, p50/p95/p99 ms, and render-thread CPU ms/frame
//     profile_measure <sec> [lbl]  same as measure, plus headless FrameProfile per-stage breakdown (Workflow 03 soft A/B)
//     sleep <seconds>              pause between scripted A/B steps
//     pgo <path>                   dump LLVM PGO .profraw profile on demand (when built with PGO-gen)
//     pad_record_start <path>      record live controller state transitions to <path>
//     pad_record_stop              stop live controller recording and flush <path>
//     pad_replay <path>            replay recorded controller inputs from <path> in real time
//     pad_replay_stop              stop active live controller replay
//     shader_bench_start <csv>     start live per-shader microsecond profiling to <csv>
//     shader_bench_stop            stop live per-shader profiling and flush CSV
namespace Common::LiveSwitch {

[[nodiscard]] std::atomic<int64_t>& Find(std::string_view name, int64_t fallback = 0);
bool                                Set(std::string_view name, int64_t value);
void                                DumpAll();

} // namespace Common::LiveSwitch

namespace Common::LiveControl {

struct PadOverride {
	int      lx           = -1;
	int      ly           = -1;
	int      rx           = -1;
	int      ry           = -1;
	int      l2           = -1;
	int      r2           = -1;
	uint32_t buttons      = 0;
	bool     full_replace = false;
};

void RegisterRenderThread();
void NotePresent();
void RecordPadSample(uint32_t buttons, const int axes[6]);
bool GetPadOverride(PadOverride& out);

} // namespace Common::LiveControl

#endif // COMMON_INCLUDE_COMMON_LIVECONTROL_H_