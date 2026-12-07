#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "common/stallWatchdog.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

namespace {

using namespace Common::StallWatchdog;

int g_failures = 0;

void Check(bool cond, const char* expr, int line) {
	if (!cond) {
		std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
		g_failures++;
	}
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

void TestUncontendedZeroSlotWrites() {
	std::mutex mtx;
	{
		auto lock = ContendedUniqueLock(mtx, Doing::SchedulerOpsLock, LockId::SchedulerOps, 0x1234ull);
		CHECK(lock.owns_lock());
		const std::string report = FormatStallReport(1u, 100ull);
		CHECK(report.find("STALL_SLOT") == std::string::npos);
		CHECK(LastLockOwner(LockId::SchedulerOps) == 0u);
	}
}

void TestContendedLockAndShaderHashes() {
	NoteComputeShader(0x1122334455667788ull);
	NotePixelShader(0x99aabbccddeeff00ull);

	std::mutex        mtx;
	std::atomic<bool> holder_locked {false};
	std::atomic<bool> release_holder {false};
	std::atomic<bool> waiter_entered {false};
	std::string       observed_report;

	std::thread holder([&] {
		std::lock_guard guard(mtx);
		holder_locked.store(true, std::memory_order_release);
		while (!release_holder.load(std::memory_order_acquire)) {
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
	});

	while (!holder_locked.load(std::memory_order_acquire)) {
		std::this_thread::yield();
	}

	std::thread waiter([&] {
		waiter_entered.store(true, std::memory_order_release);
		auto lock = ContendedUniqueLock(mtx, Doing::PipelineCacheLock, LockId::PipelineCache, 0xfeedull);
		CHECK(lock.owns_lock());
	});

	while (!waiter_entered.load(std::memory_order_acquire)) {
		std::this_thread::yield();
	}
	// Give the waiter thread a moment to hit the contended slow path and populate its slot.
	for (int i = 0; i < 40; ++i) {
		observed_report = FormatStallReport(42u, 15000ull);
		if (observed_report.find("doing=PipelineCacheLock") != std::string::npos) break;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	release_holder.store(true, std::memory_order_release);
	holder.join();
	waiter.join();

	CHECK(observed_report.find("STALL_WATCHDOG frame=42 stalled_ms=15000") != std::string::npos);
	CHECK(observed_report.find("last_cs=0x1122334455667788") != std::string::npos);
	CHECK(observed_report.find("last_ps=0x99aabbccddeeff00") != std::string::npos);
	CHECK(observed_report.find("doing=PipelineCacheLock arg=0xfeed") != std::string::npos);
	CHECK(LastLockOwner(LockId::PipelineCache) != 0u);

	// After waiter exits, its slot must be cleared back to Nothing.
	const std::string after = FormatStallReport(43u, 0ull);
	CHECK(after.find("doing=PipelineCacheLock") == std::string::npos);
}

void TestWatchdogStartDetectAndCleanShutdown() {
	// Before any frame presents (frame == 0), watchdog must NOT fire.
	OnPresent(0u);
	const uint32_t before = StallReportCount();
	StartForTest(60u, 15u);
	std::this_thread::sleep_for(std::chrono::milliseconds(110));
	CHECK(StallReportCount() == before);

	// Once frame 1 presents and stalls past threshold, watchdog fires ONCE per stall.
	OnPresent(1u);
	for (int i = 0; i < 30 && StallReportCount() == before; ++i) {
		std::this_thread::sleep_for(std::chrono::milliseconds(15));
	}
	CHECK(StallReportCount() == before + 1u);
	// Still stalled -> must NOT spam additional reports for the same stall.
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	CHECK(StallReportCount() == before + 1u);

	// Advancing frame resets the latch; stalling again fires a second report.
	OnPresent(2u);
	for (int i = 0; i < 30 && StallReportCount() == before + 1u; ++i) {
		std::this_thread::sleep_for(std::chrono::milliseconds(15));
	}
	CHECK(StallReportCount() == before + 2u);

	// Clean, fast shutdown.
	const auto t0 = std::chrono::steady_clock::now();
	Shutdown();
	const auto shutdown_ms =
	    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
	CHECK(shutdown_ms < 500);
}

} // namespace

int main() {
	TestUncontendedZeroSlotWrites();
	TestContendedLockAndShaderHashes();
	TestWatchdogStartDetectAndCleanShutdown();
	if (g_failures != 0) {
		std::fprintf(stderr, "StallWatchdogTests: %d failure(s)\n", g_failures);
		return 1;
	}
	std::printf("StallWatchdogTests: ALL PASSED\n");
	return 0;
}
