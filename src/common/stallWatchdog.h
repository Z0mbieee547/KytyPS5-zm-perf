#ifndef KYTY_COMMON_STALL_WATCHDOG_H_
#define KYTY_COMMON_STALL_WATCHDOG_H_

#include <atomic>
#include <cstdint>
#include <mutex>
#include <shared_mutex>
#include <string>

namespace Common::StallWatchdog {

enum class Doing : uint32_t {
	Nothing = 0,
	GpuFenceWait,
	SchedulerOpsLock,
	SchedulerPriorityWait,
	TextureCacheLock,
	RegionLock,
	TextureInflightWait,
	BufferGenWait,
	PipelineCacheLock,
	ProgramsLock,
	Count,
};

enum class LockId : uint32_t {
	SchedulerOps = 0,
	PipelineCache,
	Programs,
	Count,
};

[[nodiscard]] const char* DoingName(Doing doing) noexcept;
[[nodiscard]] const char* LockName(LockId id) noexcept;
[[nodiscard]] uint32_t    CurrentThreadId() noexcept;
[[nodiscard]] uint64_t    CoarseNowMs() noexcept;

// Last-submitted shader hashes (relaxed atomic stores on draw/dispatch; zero locks/allocations).
inline std::atomic<uint64_t> g_last_compute_hash {0};
inline std::atomic<uint64_t> g_last_pixel_hash {0};

inline void NoteComputeShader(uint64_t hash) noexcept {
	g_last_compute_hash.store(hash, std::memory_order_relaxed);
}

inline void NotePixelShader(uint64_t hash) noexcept {
	g_last_pixel_hash.store(hash, std::memory_order_relaxed);
}

// Contended lock-owner hints (updated ONLY on contended slow paths).
void                   NoteLockOwner(LockId id, uint32_t tid) noexcept;
[[nodiscard]] uint32_t LastLockOwner(LockId id) noexcept;

// Per-thread wait slot scope: construct ONLY when about to block (contended lock or wait).
class WaitScope final {
public:
	WaitScope(Doing doing, uint64_t arg = 0) noexcept;
	~WaitScope() noexcept;
	WaitScope(const WaitScope&)            = delete;
	WaitScope& operator=(const WaitScope&) = delete;

private:
	uint32_t m_slot       = 0xffffffffu;
	uint32_t m_prev_doing = 0;
	uint64_t m_prev_arg   = 0;
	uint64_t m_prev_since = 0;
};

// Zero-cost on uncontended lock acquisition: try_lock() succeeds with ZERO atomic slot writes.
template <typename Mutex>
[[nodiscard]] inline std::unique_lock<Mutex> ContendedUniqueLock(Mutex& mutex, Doing doing, LockId lock_id,
                                                                 uint64_t arg = 0) {
	std::unique_lock<Mutex> lock(mutex, std::try_to_lock);
	if (lock.owns_lock()) {
		return lock;
	}
	const uint64_t wait_arg = arg != 0 ? arg : static_cast<uint64_t>(LastLockOwner(lock_id));
	{
		WaitScope scope(doing, wait_arg);
		lock.lock();
	}
	NoteLockOwner(lock_id, CurrentThreadId());
	return lock;
}

template <typename Lock>
inline void ContendedLockDeferred(Lock& lock, Doing doing, LockId lock_id, uint64_t arg = 0) {
	if (lock.try_lock()) {
		return;
	}
	const uint64_t wait_arg = arg != 0 ? arg : static_cast<uint64_t>(LastLockOwner(lock_id));
	{
		WaitScope scope(doing, wait_arg);
		lock.lock();
	}
	NoteLockOwner(lock_id, CurrentThreadId());
}

// Watchdog lifecycle & present notification.
void StartIfEnabled();
void StartForTest(uint32_t threshold_ms, uint32_t poll_ms);
void Shutdown();
void OnPresent(uint32_t frame) noexcept;
void DumpDeviceLostContext(uint64_t tick);

[[nodiscard]] std::string FormatStallReport(uint32_t frame, uint64_t stalled_ms);
[[nodiscard]] uint32_t    StallReportCount() noexcept;

} // namespace Common::StallWatchdog

#endif /* KYTY_COMMON_STALL_WATCHDOG_H_ */
