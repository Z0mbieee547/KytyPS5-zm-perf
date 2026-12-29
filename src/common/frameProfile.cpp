#include "common/frameProfile.h"

#include "common/envRead.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace Common::FrameProfile {

namespace {

constexpr size_t   kMaxThreadSlots = 64;
constexpr uint32_t kMaxStackDepth  = 16;

constexpr std::array<BucketMeta, kBucketCount> kMeta {{
    {"exec_bind", "Execution thread: binding resources", Bucket::Count, false},
    {"exec_bind_draw", "a draw's buffers and images", Bucket::ExecBindResources, false},
    {"exec_bind_dispatch", "a dispatch's buffers and images", Bucket::ExecBindResources, false},
    {"exec_write_desc", "writing descriptors, image transitions", Bucket::ExecBindResources, false},
    {"exec_stage_res", "a program stage's images, buffers and samplers", Bucket::ExecBindResources, false},

    {"cp_work", "Command processor: work", Bucket::Count, false},

    {"gpu_cmdbufs", "GPU graphics: running command buffers", Bucket::Count, false},
    {"gpu_compute", "game compute dispatches", Bucket::GpuRunningCmdBufs, false},
    {"gpu_draws", "game draws", Bucket::GpuRunningCmdBufs, false},
    {"gpu_emu_cb", "emulator: callbacks, uploads & marks", Bucket::GpuRunningCmdBufs, false},
    {"gpu_rt_prep", "emulator: ray tracing preparation", Bucket::GpuRunningCmdBufs, false},

    {"resolve_work", "Resolve thread: work", Bucket::Count, false},
    {"resolve_tables", "walking the resource tables", Bucket::ResolveThreadWork, false},
    {"resolve_variant", "matching the program's variant", Bucket::ResolveThreadWork, false},
    {"resolve_regs", "programs from the registers", Bucket::ResolveThreadWork, false},
    {"resolve_find", "finding the program", Bucket::ResolveThreadWork, false},

    {"exec_record", "Execution thread: recording draws and dispatches", Bucket::Count, false},
    {"exec_rt", "render targets", Bucket::ExecRecordDrawDispatch, false},
    {"exec_vk_cmd", "recording the Vulkan commands", Bucket::ExecRecordDrawDispatch, false},
    {"exec_state", "the rest of the draw or dispatch (state, checks)", Bucket::ExecRecordDrawDispatch, false},

    {"resolve_helpers", "Resolve helpers: work", Bucket::Count, false},
    {"exec_check_ahead", "Execution thread: checking draws resolved ahead", Bucket::Count, false},
    {"exec_between", "Execution thread: between operations", Bucket::Count, false},

    {"overlay_panel", "overlay panel", Bucket::Count, true},
}};

static_assert(kMeta.size() == kBucketCount);

// Single-writer per-thread counters: the owning thread writes with relaxed store
// (compiling to plain mov/add on x86-64, zero lock-xadd); snapshot readers load relaxed.
struct alignas(64) ThreadSlot {
	std::atomic<bool>                     in_use {false};
	std::array<std::atomic<uint64_t>, kBucketCount> self_ns {};
	std::array<std::atomic<uint64_t>, kBucketCount> calls {};
	uint64_t                              local_self_ns[kBucketCount] {};
	uint64_t                              local_calls[kBucketCount] {};
	uint64_t                              child_ns[kMaxStackDepth] {};
	uint32_t                              depth = 0;
};

struct GlobalState {
	std::atomic<uint8_t>                  source_mask {0};
	std::atomic<uint64_t>                 frame_count {0};
	std::array<ThreadSlot, kMaxThreadSlots> slots {};
	// External / multi-producer counters (e.g. GPU timer callbacks, overlay panel).
	std::array<std::atomic<uint64_t>, kBucketCount> ext_ns {};
	std::array<std::atomic<uint64_t>, kBucketCount> ext_calls {};
	// Overflow sink if > 64 threads ever enter simultaneously.
	std::array<std::atomic<uint64_t>, kBucketCount> overflow_ns {};
	std::array<std::atomic<uint64_t>, kBucketCount> overflow_calls {};
	double                                calibrated_scope_ns = 35.0;
	std::once_flag                        calibrate_once;
};

GlobalState& State() noexcept {
	static GlobalState s;
	return s;
}

#if defined(_WIN32)
double QpcTicksToNs() noexcept {
	static const double scale = [] {
		LARGE_INTEGER freq {};
		QueryPerformanceFrequency(&freq);
		return freq.QuadPart > 0 ? (1.0e9 / static_cast<double>(freq.QuadPart)) : 1.0;
	}();
	return scale;
}
#endif

void CalibrateOnce() noexcept {
	auto& s = State();
	std::call_once(s.calibrate_once, [&]() {
		constexpr int kIters = 1024;
		const uint64_t t0    = NowNs();
		volatile uint64_t sink = 0;
		for (int i = 0; i < kIters; ++i) {
			const uint64_t a = NowNs();
			const uint64_t b = NowNs();
			sink += (b - a);
		}
		const uint64_t t1 = NowNs();
		(void)sink;
		const double avg = static_cast<double>(t1 > t0 ? (t1 - t0) : 0ull) / static_cast<double>(kIters);
		// Clamp to a sane range [10 ns, 500 ns] so outliers don't skew overhead estimates.
		s.calibrated_scope_ns = std::clamp(avg, 10.0, 500.0);
	});
}

struct ThreadSlotHandle {
	ThreadSlot* slot = nullptr;
	ThreadSlotHandle() noexcept {
		auto& s = State();
		for (auto& candidate: s.slots) {
			bool expected = false;
			if (candidate.in_use.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
				slot = &candidate;
				break;
			}
		}
	}
	// Intentionally keep accumulated counters visible in the slot for the life of the process;
	// snapshots only take deltas, so dead-thread slots remain valid and race-free.
};

ThreadSlot* CurrentThreadSlot() noexcept {
	thread_local ThreadSlotHandle handle;
	return handle.slot;
}

void UpdateDiagBit() noexcept {
	auto&          s    = State();
	uint8_t        mask = s.source_mask.load(std::memory_order_acquire);
	if (Common::EnvRead::ZeroDebug()) {
		mask &= static_cast<uint8_t>(Source::LiveControl);
	}
	Common::DiagFastPath::NoteFrameProfile(mask != 0);
}

} // namespace

const BucketMeta& Meta(Bucket bucket) noexcept {
	const size_t idx = static_cast<size_t>(bucket);
	return kMeta[idx < kBucketCount ? idx : 0];
}

void SetSourceEnabled(Source source, bool enabled) noexcept {
	auto&         s   = State();
	const uint8_t bit = static_cast<uint8_t>(source);
	if (enabled) {
		CalibrateOnce();
		s.source_mask.fetch_or(bit, std::memory_order_acq_rel);
	} else {
		s.source_mask.fetch_and(static_cast<uint8_t>(~bit), std::memory_order_acq_rel);
	}
	UpdateDiagBit();
}

bool SourceEnabled(Source source) noexcept {
	return (State().source_mask.load(std::memory_order_acquire) & static_cast<uint8_t>(source)) != 0;
}

uint64_t NowNs() noexcept {
#if defined(_WIN32)
	LARGE_INTEGER counter {};
	QueryPerformanceCounter(&counter);
	return static_cast<uint64_t>(static_cast<double>(counter.QuadPart) * QpcTicksToNs());
#else
	return static_cast<uint64_t>(
	    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

void AddExternalNs(Bucket bucket, uint64_t ns, uint64_t calls) noexcept {
	if (!Enabled()) [[likely]] {
		return;
	}
	const size_t idx = static_cast<size_t>(bucket);
	if (idx >= kBucketCount) return;
	auto& s = State();
	s.ext_ns[idx].fetch_add(ns, std::memory_order_relaxed);
	s.ext_calls[idx].fetch_add(calls, std::memory_order_relaxed);
}

void NoteFrame() noexcept {
	if (!Enabled()) [[likely]] {
		return;
	}
	State().frame_count.fetch_add(1, std::memory_order_relaxed);
}

namespace Detail {

void EnterScope(Bucket bucket, ScopeToken& out) noexcept {
	out.bucket   = bucket;
	out.start_ns = NowNs();
	out.active   = true;
	if (ThreadSlot* slot = CurrentThreadSlot(); slot != nullptr) {
		const uint32_t d = slot->depth;
		out.depth        = d;
		if (d < kMaxStackDepth) {
			slot->child_ns[d] = 0;
		}
		slot->depth = d + 1u;
	}
}

void ExitScope(const ScopeToken& token) noexcept {
	const uint64_t end_ns   = NowNs();
	const uint64_t total_ns = end_ns > token.start_ns ? (end_ns - token.start_ns) : 0ull;
	const size_t   idx      = static_cast<size_t>(token.bucket);
	if (idx >= kBucketCount) return;

	if (ThreadSlot* slot = CurrentThreadSlot(); slot != nullptr) {
		if (slot->depth > 0) {
			slot->depth--;
		}
		const uint64_t nested = token.depth < kMaxStackDepth ? slot->child_ns[token.depth] : 0ull;
		const uint64_t self   = total_ns > nested ? (total_ns - nested) : 0ull;
		if (token.depth > 0 && (token.depth - 1u) < kMaxStackDepth) {
			slot->child_ns[token.depth - 1u] += total_ns;
		}
		slot->local_self_ns[idx] += self;
		slot->local_calls[idx] += 1u;
		slot->self_ns[idx].store(slot->local_self_ns[idx], std::memory_order_relaxed);
		slot->calls[idx].store(slot->local_calls[idx], std::memory_order_relaxed);
	} else {
		auto& s = State();
		s.overflow_ns[idx].fetch_add(total_ns, std::memory_order_relaxed);
		s.overflow_calls[idx].fetch_add(1u, std::memory_order_relaxed);
	}
}

} // namespace Detail

Snapshot CaptureSnapshot() noexcept {
	Snapshot snap;
	snap.timestamp = std::chrono::steady_clock::now();
	auto& s        = State();
	snap.frames    = s.frame_count.load(std::memory_order_relaxed);

	for (size_t i = 0; i < kBucketCount; ++i) {
		uint64_t ns    = s.ext_ns[i].load(std::memory_order_relaxed) + s.overflow_ns[i].load(std::memory_order_relaxed);
		uint64_t calls = s.ext_calls[i].load(std::memory_order_relaxed) + s.overflow_calls[i].load(std::memory_order_relaxed);
		for (const auto& slot: s.slots) {
			if (!slot.in_use.load(std::memory_order_relaxed)) continue;
			ns += slot.self_ns[i].load(std::memory_order_relaxed);
			calls += slot.calls[i].load(std::memory_order_relaxed);
		}
		snap.self_ns[i] = ns;
		snap.calls[i]   = calls;
	}
	return snap;
}

Delta ComputeDelta(const Snapshot& start, const Snapshot& end) noexcept {
	Delta out;
	out.elapsed_s = std::chrono::duration<double>(end.timestamp - start.timestamp).count();
	out.frames    = end.frames >= start.frames ? (end.frames - start.frames) : 0ull;
	const double denom_frames = out.frames > 0 ? static_cast<double>(out.frames) : 1.0;
	out.measured_frame_ms =
	    (out.frames > 0 && out.elapsed_s > 0.0) ? (out.elapsed_s * 1000.0 / denom_frames) : 0.0;

	std::array<uint64_t, kBucketCount> d_ns {};
	std::array<uint64_t, kBucketCount> d_calls {};
	uint64_t                           total_scope_calls = 0;
	for (size_t i = 0; i < kBucketCount; ++i) {
		d_ns[i]    = end.self_ns[i] >= start.self_ns[i] ? (end.self_ns[i] - start.self_ns[i]) : 0ull;
		d_calls[i] = end.calls[i] >= start.calls[i] ? (end.calls[i] - start.calls[i]) : 0ull;
		if (!kMeta[i].is_internal) {
			total_scope_calls += d_calls[i];
		}
	}

	const double inv_ms_per_frame = 1.0 / (1.0e6 * denom_frames);
	out.panel_ms = static_cast<double>(d_ns[static_cast<size_t>(Bucket::OverlayPanelDraw)]) * inv_ms_per_frame;
	out.profile_overhead_ms =
	    (static_cast<double>(total_scope_calls) * State().calibrated_scope_ns) * inv_ms_per_frame;

	// Roll up top-level groups and their children.
	std::vector<GroupEntry> all_groups;
	all_groups.reserve(12);
	double total_group_ms = 0.0;

	for (size_t i = 0; i < kBucketCount; ++i) {
		if (kMeta[i].parent != Bucket::Count || kMeta[i].is_internal) continue;
		const Bucket parent_bucket = static_cast<Bucket>(i);
		GroupEntry   group;
		group.bucket = parent_bucket;
		group.key    = kMeta[i].key;
		group.label  = kMeta[i].label;
		group.calls  = d_calls[i];

		double self_ms     = static_cast<double>(d_ns[i]) * inv_ms_per_frame;
		double children_ms = 0.0;

		std::vector<ChildEntry> raw_children;
		for (size_t c = 0; c < kBucketCount; ++c) {
			if (kMeta[c].parent != parent_bucket) continue;
			const double c_ms = static_cast<double>(d_ns[c]) * inv_ms_per_frame;
			children_ms += c_ms;
			group.calls += d_calls[c];
			if (c_ms > 0.0 || d_calls[c] > 0) {
				raw_children.push_back(ChildEntry {
				    .bucket       = static_cast<Bucket>(c),
				    .key          = kMeta[c].key,
				    .label        = kMeta[c].label,
				    .ms_per_frame = c_ms,
				    .pct_of_frame = 0.0,
				    .calls        = d_calls[c],
				});
			}
		}

		group.ms_per_frame = self_ms + children_ms;
		if (group.ms_per_frame <= 0.0) continue;

		// If a group has explicit child buckets AND unaccounted self_ms, include it as "smaller parts".
		if (!raw_children.empty() && self_ms >= 0.05) {
			group.smaller_ms += self_ms;
			group.smaller_count += 1u;
		}

		std::sort(raw_children.begin(), raw_children.end(),
		          [](const ChildEntry& a, const ChildEntry& b) { return a.ms_per_frame > b.ms_per_frame; });

		for (auto& child: raw_children) {
			if (child.ms_per_frame < 0.10 && group.children.size() >= 4u) {
				group.smaller_ms += child.ms_per_frame;
				group.smaller_count += 1u;
			} else {
				group.children.push_back(child);
			}
		}

		total_group_ms += group.ms_per_frame;
		all_groups.push_back(std::move(group));
	}

	out.total_accounted_ms = total_group_ms;
	const double pct_base  = out.measured_frame_ms > 0.0 ? out.measured_frame_ms
	                                                     : (total_group_ms > 0.0 ? total_group_ms : 1.0);
	out.profile_overhead_pct =
	    pct_base > 0.0 ? (out.profile_overhead_ms / pct_base * 100.0) : 0.0;

	std::sort(all_groups.begin(), all_groups.end(),
	          [](const GroupEntry& a, const GroupEntry& b) { return a.ms_per_frame > b.ms_per_frame; });

	for (auto& g: all_groups) {
		g.pct_of_frame = g.ms_per_frame / pct_base * 100.0;
		g.smaller_pct  = g.smaller_ms / pct_base * 100.0;
		for (auto& c: g.children) {
			c.pct_of_frame = c.ms_per_frame / pct_base * 100.0;
		}
		if (g.ms_per_frame < 0.15 && out.groups.size() >= 8u) {
			out.smaller_groups_ms += g.ms_per_frame;
			out.smaller_groups_count += 1u;
		} else {
			out.groups.push_back(std::move(g));
		}
	}
	out.smaller_groups_pct = out.smaller_groups_ms / pct_base * 100.0;
	return out;
}

std::string FormatLiveReport(const Delta& delta, const char* label) {
	std::string out;
	char        buf[256];
	std::snprintf(buf, sizeof(buf),
	              "LIVE_PROFILE label=%s sec=%.2f frames=%llu measured_ms=%.2f accounted_ms=%.2f "
	              "overhead_ms=%.2f overhead_pct=%.1f%% panel_ms=%.2f\n",
	              (label != nullptr && label[0] != '\0') ? label : "default", delta.elapsed_s,
	              static_cast<unsigned long long>(delta.frames), delta.measured_frame_ms, delta.total_accounted_ms,
	              delta.profile_overhead_ms, delta.profile_overhead_pct, delta.panel_ms);
	out += buf;
	for (const auto& g: delta.groups) {
		std::snprintf(buf, sizeof(buf), "LIVE_PROFILE_PART label=%s part=%s ms=%.2f pct=%.1f%% calls=%llu\n",
		              (label != nullptr && label[0] != '\0') ? label : "default", g.key, g.ms_per_frame, g.pct_of_frame,
		              static_cast<unsigned long long>(g.calls));
		out += buf;
		for (const auto& c: g.children) {
			std::snprintf(buf, sizeof(buf), "LIVE_PROFILE_SUB label=%s parent=%s part=%s ms=%.2f pct=%.1f%% calls=%llu\n",
			              (label != nullptr && label[0] != '\0') ? label : "default", g.key, c.key, c.ms_per_frame,
			              c.pct_of_frame, static_cast<unsigned long long>(c.calls));
			out += buf;
		}
	}
	return out;
}

} // namespace Common::FrameProfile
