#include "common/tempSsdCache.h"


#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

#if KYTY_PLATFORM == KYTY_PLATFORM_WINDOWS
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
std::mutex            g_dir_mutex;
std::filesystem::path g_session_dir;
bool                  g_session_created = false;
bool                  g_atexit_bound    = false;

uint64_t CurrentPid() noexcept {
#if KYTY_PLATFORM == KYTY_PLATFORM_WINDOWS
	return static_cast<uint64_t>(::GetCurrentProcessId());
#else
	return static_cast<uint64_t>(::getpid());
#endif
}

bool IsProcessAlive(uint64_t pid) noexcept {
	if (pid == 0) return false;
	if (pid == CurrentPid()) return true;
#if KYTY_PLATFORM == KYTY_PLATFORM_WINDOWS
	HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
	if (h == nullptr) {
		return ::GetLastError() == ERROR_ACCESS_DENIED;
	}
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

} // namespace

uint64_t LimitBytes() noexcept {
	static const uint64_t limit = []() noexcept -> uint64_t {
		uint64_t mb = 4096u;
		if (const char* v = std::getenv("KYTY_SSD_TEMP_CACHE_MB"); v != nullptr && v[0] != '\0') {
			char*      end    = nullptr;
			const auto parsed = std::strtoull(v, &end, 10);
			if (end != v) {
				mb = std::clamp<uint64_t>(parsed, 0u, 32768u);
			}
		}
		return mb << 20u;
	}();
	return limit;
}

bool Enabled() noexcept {
	return LimitBytes() > 0u;
}

uint64_t UsedBytes() noexcept {
	return g_used_bytes.load(std::memory_order_relaxed);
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
		return {};
	}
	g_session_dir     = dir;
	g_session_created = true;
	if (!g_atexit_bound) {
		g_atexit_bound = true;
		std::atexit(Shutdown);
	}
	return g_session_dir;
}

bool TryReserve(uint64_t bytes) noexcept {
	const uint64_t limit = LimitBytes();
	if (limit == 0u || bytes == 0u) return false;
	uint64_t cur = g_used_bytes.load(std::memory_order_relaxed);
	for (;;) {
		if (bytes > limit || cur > limit - bytes) {
			return false;
		}
		if (g_used_bytes.compare_exchange_weak(cur, cur + bytes, std::memory_order_acq_rel, std::memory_order_relaxed)) {
			return true;
		}
	}
}

void Release(uint64_t bytes) noexcept {
	if (bytes == 0u) return;
	uint64_t cur = g_used_bytes.load(std::memory_order_relaxed);
	for (;;) {
		const uint64_t next = cur > bytes ? cur - bytes : 0u;
		if (g_used_bytes.compare_exchange_weak(cur, next, std::memory_order_acq_rel, std::memory_order_relaxed)) {
			return;
		}
	}
}

void Shutdown() noexcept {
	std::filesystem::path dir;
	{
		std::lock_guard lock(g_dir_mutex);
		if (!g_session_created) return;
		dir = std::move(g_session_dir);
		g_session_dir.clear();
		g_session_created = false;
	}
	if (!dir.empty()) {
		std::error_code ec;
		std::filesystem::remove_all(dir, ec);
	}
	g_used_bytes.store(0u, std::memory_order_relaxed);
}

} // namespace Common::TempSsdCache