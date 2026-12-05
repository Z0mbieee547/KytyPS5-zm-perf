#include "common/tempSsdCache.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif

namespace Common::TempSsdCache {

namespace {

std::atomic<uint64_t> g_used_bytes {0};
std::atomic<uint64_t> g_peak_used_bytes {0};
std::atomic<uint64_t> g_total_written_bytes {0};
std::atomic<bool>     g_tripped {false};
std::atomic<bool>     g_shutdown {false};
std::atomic<bool>     g_summary_logged {false};
std::mutex            g_dir_mutex;
std::filesystem::path g_session_dir;
bool                  g_session_created = false;
bool                  g_atexit_bound    = false;

uint64_t CurrentPid() noexcept {
#ifdef _WIN32
	return static_cast<uint64_t>(::GetCurrentProcessId());
#else
	return static_cast<uint64_t>(::getpid());
#endif
}

bool IsProcessAlive(uint64_t pid) noexcept {
	if (pid == 0) return false;
	if (pid == CurrentPid()) return true;
#ifdef _WIN32
	HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
	if (h == nullptr) return ::GetLastError() == ERROR_ACCESS_DENIED;
	DWORD code = 0;
	const bool alive = (::GetExitCodeProcess(h, &code) != 0) && (code == STILL_ACTIVE);
	::CloseHandle(h);
	return alive;
#else
	return ::kill(static_cast<pid_t>(pid), 0) == 0;
#endif
}

void CleanupStaleSessionsLocked(const std::filesystem::path& root) noexcept {
	std::error_code ec;
	if (!std::filesystem::exists(root, ec)) return;
	for (const auto& entry: std::filesystem::directory_iterator(root, ec)) {
		if (ec) break;
		if (!entry.is_directory(ec)) continue;
		const std::string name = entry.path().filename().string();
		if (name.rfind("session-", 0) != 0) continue;
		const char* num = name.c_str() + 8;
		char*       end = nullptr;
		const auto  pid = std::strtoull(num, &end, 10);
		if (end == num || *end != '\0') continue;
		if (!IsProcessAlive(pid)) {
			std::error_code rm_ec;
			std::filesystem::remove_all(entry.path(), rm_ec);
		}
	}
}

void UpdatePeak(uint64_t live_bytes) noexcept {
	uint64_t peak = g_peak_used_bytes.load(std::memory_order_relaxed);
	while (live_bytes > peak && !g_peak_used_bytes.compare_exchange_weak(peak, live_bytes, std::memory_order_relaxed)) {}
}

} // namespace

uint64_t LimitBytes() noexcept {
	static const uint64_t limit = []() noexcept -> uint64_t {
		uint64_t mb = 4096u;
		if (const char* v = std::getenv("KYTY_SSD_TEMP_CACHE_MB"); v != nullptr && v[0] != '\0') {
			char* end = nullptr;
			const auto parsed = std::strtoull(v, &end, 10);
			if (end != v) mb = std::clamp<uint64_t>(parsed, 0u, 32768u);
		}
		return mb << 20u;
	}();
	return limit;
}

bool Enabled() noexcept {
	return !g_shutdown.load(std::memory_order_acquire) && !g_tripped.load(std::memory_order_acquire) && LimitBytes() > 0u;
}

uint64_t UsedBytes() noexcept { return g_used_bytes.load(std::memory_order_relaxed); }
uint64_t PeakUsedBytes() noexcept { return g_peak_used_bytes.load(std::memory_order_relaxed); }
uint64_t TotalWrittenBytes() noexcept { return g_total_written_bytes.load(std::memory_order_relaxed); }
bool     Tripped() noexcept { return g_tripped.load(std::memory_order_acquire); }

void TripFault(const char* reason) noexcept {
	if (!g_tripped.exchange(true, std::memory_order_acq_rel)) {
		std::fprintf(stderr, "TEMP_SSD_CACHE fault tripped: %s (disabling for rest of session)\n",
		             reason != nullptr ? reason : "unknown");
		std::fflush(stderr);
	}
}

std::filesystem::path RootDir() {
	if (const char* v = std::getenv("KYTY_SSD_TEMP_CACHE_DIR"); v != nullptr && v[0] != '\0') {
		return std::filesystem::path(v);
	}
	return std::filesystem::path("_TempCache");
}

std::filesystem::path SessionDir() {
	if (!Enabled()) return {};
	std::lock_guard lock(g_dir_mutex);
	if (g_session_created) return g_session_dir;
	const auto root = RootDir();
	CleanupStaleSessionsLocked(root);
	const auto dir = root / ("session-" + std::to_string(CurrentPid()));
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	if (ec) {
		TripFault("session directory creation failed");
		return {};
	}
	g_session_dir     = dir;
	g_session_created = true;
	std::fprintf(stderr, "TEMP_SSD_CACHE session_dir=%s limit_MiB=%llu\n", dir.string().c_str(), static_cast<unsigned long long>(LimitBytes() >> 20u));
	std::fflush(stderr);
	if (!g_atexit_bound) {
		g_atexit_bound = true;
		std::atexit(Shutdown);
	}
	return g_session_dir;
}

bool TryReserve(uint64_t bytes) noexcept {
	if (g_shutdown.load(std::memory_order_acquire) || g_tripped.load(std::memory_order_acquire)) return false;
	const uint64_t limit = LimitBytes();
	if (limit == 0u || bytes == 0u) return false;
	const uint64_t cumulative_limit =
	    limit <= (std::numeric_limits<uint64_t>::max() / 2u) ? (limit * 2u) : std::numeric_limits<uint64_t>::max();
	uint64_t cur = g_used_bytes.load(std::memory_order_relaxed);
	for (;;) {
		if (bytes > limit || cur > limit - bytes) return false;
		if (g_used_bytes.compare_exchange_weak(cur, cur + bytes, std::memory_order_acq_rel, std::memory_order_relaxed)) break;
	}
	uint64_t total = g_total_written_bytes.load(std::memory_order_relaxed);
	for (;;) {
		if (bytes > cumulative_limit || total > cumulative_limit - bytes) {
			Release(bytes);
			return false;
		}
		if (g_total_written_bytes.compare_exchange_weak(total, total + bytes, std::memory_order_acq_rel, std::memory_order_relaxed)) break;
	}
	UpdatePeak(cur + bytes);
	return true;
}

void Release(uint64_t bytes) noexcept {
	if (bytes == 0u) return;
	uint64_t cur = g_used_bytes.load(std::memory_order_relaxed);
	for (;;) {
		const uint64_t next = cur > bytes ? cur - bytes : 0u;
		if (g_used_bytes.compare_exchange_weak(cur, next, std::memory_order_acq_rel, std::memory_order_relaxed)) return;
	}
}

void Shutdown() noexcept {
	g_shutdown.store(true, std::memory_order_release);
	std::filesystem::path dir;
	{
		std::lock_guard lock(g_dir_mutex);
		if (g_session_created) {
			dir = std::move(g_session_dir);
			g_session_dir.clear();
			g_session_created = false;
		}
	}
	if (!dir.empty()) {
		std::error_code ec;
		std::filesystem::remove_all(dir, ec);
	}
	const uint64_t total_written = g_total_written_bytes.load(std::memory_order_relaxed);
	const uint64_t peak_used     = g_peak_used_bytes.load(std::memory_order_relaxed);
	const bool     tripped       = g_tripped.load(std::memory_order_acquire);
	if ((total_written > 0u || peak_used > 0u || tripped) && !g_summary_logged.exchange(true, std::memory_order_acq_rel)) {
		constexpr double kMiB = 1024.0 * 1024.0;
		std::fprintf(stderr, "TEMP_SSD_CACHE total_written_MiB=%.1f peak_MiB=%.1f tripped=%d\n",
		             static_cast<double>(total_written) / kMiB, static_cast<double>(peak_used) / kMiB, tripped ? 1 : 0);
		std::fflush(stderr);
	}
	g_used_bytes.store(0u, std::memory_order_relaxed);
}

} // namespace Common::TempSsdCache