#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "common/stallWatchdog.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

namespace Common::StallWatchdog {

namespace {

constexpr uint32_t kMaxSlots      = 256u;
constexpr uint32_t kDefaultStallS = 15u;

struct alignas(64) Slot {
	std::atomic<uint32_t> tid {0};
	std::atomic<uint32_t> doing {0};
	std::atomic<uint64_t> arg {0};
	std::atomic<uint64_t> since_ms {0};
};

struct alignas(64) LockOwnerSlot {
	std::atomic<uint32_t> tid {0};
	std::atomic<uint64_t> since_ms {0};
};

std::array<Slot, kMaxSlots>                                   g_slots {};
std::array<LockOwnerSlot, static_cast<size_t>(LockId::Count)> g_lock_owners {};
std::atomic<uint32_t>                                         g_slots_taken {0};
std::atomic<uint64_t>                                         g_coarse_ms {0};
std::atomic<uint32_t>                                         g_present_count {0};
std::atomic<uint32_t>                                         g_stall_reports {0};

thread_local uint32_t t_slot_index = 0xffffffffu;

std::mutex              g_thread_mutex;
std::condition_variable g_thread_cv;
std::thread             g_thread;
bool                    g_running = false;
bool                    g_stop    = false;

uint64_t NowMs() noexcept {
	static const auto start = std::chrono::steady_clock::now();
	return static_cast<uint64_t>(
	    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()) +
	       1ull;
}

uint32_t AcquireThreadSlot() noexcept {
	if (t_slot_index != 0xffffffffu) return t_slot_index;
	const uint32_t idx = g_slots_taken.fetch_add(1u, std::memory_order_relaxed);
	if (idx >= kMaxSlots) {
		t_slot_index = kMaxSlots;
		return kMaxSlots;
	}
	g_slots[idx].tid.store(CurrentThreadId(), std::memory_order_relaxed);
	t_slot_index = idx;
	return idx;
}

void StartInternal(uint32_t threshold_ms, uint32_t poll_ms) {
	std::lock_guard lock(g_thread_mutex);
	if (g_running || threshold_ms == 0u) return;
	g_stop    = false;
	g_running = true;
	g_coarse_ms.store(NowMs(), std::memory_order_relaxed);
	g_thread = std::thread([threshold_ms, poll_ms] {
		uint32_t last_frame       = g_present_count.load(std::memory_order_relaxed);
		uint64_t last_progress_ms = NowMs();
		bool     logged_stall     = false;

		std::unique_lock cv_lock(g_thread_mutex);
		while (!g_stop) {
			g_thread_cv.wait_for(cv_lock, std::chrono::milliseconds(poll_ms), [] { return g_stop; });
			if (g_stop) break;
			const uint64_t now = NowMs();
			g_coarse_ms.store(now, std::memory_order_relaxed);
			const uint32_t frame = g_present_count.load(std::memory_order_relaxed);
			if (frame == 0u) {
				last_progress_ms = now;
				logged_stall     = false;
				continue;
			}
			if (frame != last_frame) {
				last_frame       = frame;
				last_progress_ms = now;
				logged_stall     = false;
				continue;
			}
			const uint64_t stalled_ms = now >= last_progress_ms ? (now - last_progress_ms) : 0ull;
			if (!logged_stall && stalled_ms >= threshold_ms) {
				logged_stall = true;
				g_stall_reports.fetch_add(1u, std::memory_order_relaxed);
				cv_lock.unlock();
				const std::string report = FormatStallReport(frame, stalled_ms);
				std::fprintf(stderr, "%s", report.c_str());
				std::fflush(stderr);
				cv_lock.lock();
			}
		}
	});
}

} // namespace

const char* DoingName(Doing doing) noexcept {
	switch (doing) {
		case Doing::Nothing: return "Nothing";
		case Doing::GpuFenceWait: return "GpuFenceWait";
		case Doing::SchedulerOpsLock: return "SchedulerOpsLock";
		case Doing::SchedulerPriorityWait: return "SchedulerPriorityWait";
		case Doing::TextureCacheLock: return "TextureCacheLock";
		case Doing::RegionLock: return "RegionLock";
		case Doing::TextureInflightWait: return "TextureInflightWait";
		case Doing::BufferGenWait: return "BufferGenWait";
		case Doing::PipelineCacheLock: return "PipelineCacheLock";
		case Doing::ProgramsLock: return "ProgramsLock";
		case Doing::Count: break;
	}
	return "Unknown";
}

const char* LockName(LockId id) noexcept {
	switch (id) {
		case LockId::SchedulerOps: return "SchedulerOps";
		case LockId::PipelineCache: return "PipelineCache";
		case LockId::Programs: return "Programs";
		case LockId::Count: break;
	}
	return "Unknown";
}

uint32_t CurrentThreadId() noexcept {
#ifdef _WIN32
	return static_cast<uint32_t>(GetCurrentThreadId());
#else
	return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pthread_self()));
#endif
}

uint64_t CoarseNowMs() noexcept {
	const uint64_t cached = g_coarse_ms.load(std::memory_order_relaxed);
	return cached != 0ull ? cached : NowMs();
}

void NoteLockOwner(LockId id, uint32_t tid) noexcept {
	const auto idx = static_cast<size_t>(id);
	if (idx >= g_lock_owners.size()) return;
	g_lock_owners[idx].tid.store(tid, std::memory_order_relaxed);
	g_lock_owners[idx].since_ms.store(CoarseNowMs(), std::memory_order_relaxed);
}

uint32_t LastLockOwner(LockId id) noexcept {
	const auto idx = static_cast<size_t>(id);
	if (idx >= g_lock_owners.size()) return 0u;
	return g_lock_owners[idx].tid.load(std::memory_order_relaxed);
}

WaitScope::WaitScope(Doing doing, uint64_t arg) noexcept {
	const uint32_t idx = AcquireThreadSlot();
	if (idx >= kMaxSlots) return;
	auto& slot   = g_slots[idx];
	m_slot       = idx;
	m_prev_doing = slot.doing.load(std::memory_order_relaxed);
	m_prev_arg   = slot.arg.load(std::memory_order_relaxed);
	m_prev_since = slot.since_ms.load(std::memory_order_relaxed);
	slot.arg.store(arg, std::memory_order_relaxed);
	slot.since_ms.store(CoarseNowMs(), std::memory_order_relaxed);
	slot.doing.store(static_cast<uint32_t>(doing), std::memory_order_release);
}

WaitScope::~WaitScope() noexcept {
	if (m_slot >= kMaxSlots) return;
	auto& slot = g_slots[m_slot];
	slot.arg.store(m_prev_arg, std::memory_order_relaxed);
	slot.since_ms.store(m_prev_since, std::memory_order_relaxed);
	slot.doing.store(m_prev_doing, std::memory_order_release);
}

void StartIfEnabled() {
	uint32_t seconds = kDefaultStallS;
	if (const char* v = std::getenv("KYTY_STALL_WATCHDOG_S"); v != nullptr && v[0] != '\0') {
		char*             end    = nullptr;
		const unsigned long parsed = std::strtoul(v, &end, 10);
		if (end != v) seconds = static_cast<uint32_t>(parsed);
	}
	if (seconds == 0u) return;
	StartInternal(seconds * 1000u, 1000u);
}

void StartForTest(uint32_t threshold_ms, uint32_t poll_ms) {
	StartInternal(threshold_ms, poll_ms > 0u ? poll_ms : 10u);
}

void Shutdown() {
	std::thread to_join;
	{
		std::lock_guard lock(g_thread_mutex);
		if (!g_running) return;
		g_stop    = true;
		g_running = false;
		to_join   = std::move(g_thread);
	}
	g_thread_cv.notify_all();
	if (to_join.joinable()) to_join.join();
}

void OnPresent(uint32_t frame) noexcept {
	g_present_count.store(frame, std::memory_order_relaxed);
}

std::string FormatStallReport(uint32_t frame, uint64_t stalled_ms) {
	const uint64_t now     = NowMs();
	const uint64_t last_cs = g_last_compute_hash.load(std::memory_order_relaxed);
	const uint64_t last_ps = g_last_pixel_hash.load(std::memory_order_relaxed);
	char           buf[256];
	std::string    out;
	out.reserve(512);
	std::snprintf(buf, sizeof(buf),
	              "STALL_WATCHDOG frame=%u stalled_ms=%llu last_cs=0x%016llx last_ps=0x%016llx\n",
	              frame, static_cast<unsigned long long>(stalled_ms),
	              static_cast<unsigned long long>(last_cs), static_cast<unsigned long long>(last_ps));
	out += buf;

	const uint32_t limit = std::min(g_slots_taken.load(std::memory_order_relaxed), kMaxSlots);
	for (uint32_t i = 0; i < limit; ++i) {
		const uint32_t doing_raw = g_slots[i].doing.load(std::memory_order_acquire);
		if (doing_raw == 0u) continue;
		const uint32_t tid     = g_slots[i].tid.load(std::memory_order_relaxed);
		const uint64_t arg     = g_slots[i].arg.load(std::memory_order_relaxed);
		const uint64_t since   = g_slots[i].since_ms.load(std::memory_order_relaxed);
		const uint64_t elapsed = (since != 0ull && now >= since) ? (now - since) : 0ull;
		std::snprintf(buf, sizeof(buf),
		              "  STALL_SLOT tid=%u doing=%s arg=0x%llx elapsed_ms=%llu\n",
		              tid, DoingName(static_cast<Doing>(doing_raw)),
		              static_cast<unsigned long long>(arg), static_cast<unsigned long long>(elapsed));
		out += buf;
	}

	for (size_t i = 0; i < g_lock_owners.size(); ++i) {
		const uint32_t owner = g_lock_owners[i].tid.load(std::memory_order_relaxed);
		if (owner == 0u) continue;
		const uint64_t since = g_lock_owners[i].since_ms.load(std::memory_order_relaxed);
		const uint64_t age   = (since != 0ull && now >= since) ? (now - since) : 0ull;
		std::snprintf(buf, sizeof(buf),
		              "  STALL_LOCK_OWNER lock=%s last_owner_tid=%u age_ms=%llu\n",
		              LockName(static_cast<LockId>(i)), owner, static_cast<unsigned long long>(age));
		out += buf;
	}
	return out;
}

void DumpDeviceLostContext(uint64_t tick) {
	const uint32_t frame   = g_present_count.load(std::memory_order_relaxed);
	const uint64_t last_cs = g_last_compute_hash.load(std::memory_order_relaxed);
	const uint64_t last_ps = g_last_pixel_hash.load(std::memory_order_relaxed);
	std::fprintf(stderr, "DEVICE_LOST_SHADERS tick=%llu frame=%u last_cs=0x%016llx last_ps=0x%016llx\n",
	             static_cast<unsigned long long>(tick), frame,
	             static_cast<unsigned long long>(last_cs), static_cast<unsigned long long>(last_ps));
	const std::string slots = FormatStallReport(frame, 0ull);
	std::fprintf(stderr, "%s", slots.c_str());
	std::fflush(stderr);
}

uint32_t StallReportCount() noexcept {
	return g_stall_reports.load(std::memory_order_relaxed);
}

} // namespace Common::StallWatchdog
