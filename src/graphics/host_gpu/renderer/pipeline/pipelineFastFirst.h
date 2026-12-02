#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <utility>

namespace Libs::Graphics::PipelineFastFirst {

inline constexpr uint32_t kNvidiaVendorId   = 0x10deu;
inline constexpr uint32_t kDefaultThreads   = 2u;
inline constexpr uint32_t kDefaultMaxPending = 1024u;
inline constexpr uint32_t kDefaultRetireSec = 60u;
inline constexpr uint32_t kDefaultDrainSec  = 5u;

struct Config {
	bool     enabled        = false;
	uint32_t threads        = kDefaultThreads;
	uint32_t max_pending    = kDefaultMaxPending;
	uint32_t retire_seconds = kDefaultRetireSec;
	uint32_t drain_seconds  = kDefaultDrainSec;
};

inline uint32_t ParseClampedU32(const char* value, uint32_t fallback, uint32_t min_v, uint32_t max_v) {
	if (value == nullptr || value[0] == '\0') {
		return fallback;
	}
	char* end = nullptr;
	const long long parsed = std::strtoll(value, &end, 10);
	if (end == value || parsed < 0) {
		return fallback;
	}
	const uint64_t u = static_cast<uint64_t>(parsed);
	if (u < min_v) return min_v;
	if (u > max_v) return max_v;
	return static_cast<uint32_t>(u);
}

inline Config ParseConfig(uint32_t vendor_id, const char* env_enabled, const char* env_threads,
                          const char* env_max_pending, const char* env_retire_s, const char* env_drain_s) {
	Config cfg {};
	if (env_enabled != nullptr && env_enabled[0] != '\0') {
		cfg.enabled = (env_enabled[0] != '0');
	} else {
		// Default ON on NVIDIA (vendorID 0x10de), OFF on other vendors unless explicitly opted in.
		cfg.enabled = (vendor_id == kNvidiaVendorId);
	}
	cfg.threads        = ParseClampedU32(env_threads, kDefaultThreads, 1u, 8u);
	cfg.max_pending    = ParseClampedU32(env_max_pending, kDefaultMaxPending, 1u, 65536u);
	cfg.retire_seconds = ParseClampedU32(env_retire_s, kDefaultRetireSec, 1u, 600u);
	cfg.drain_seconds  = ParseClampedU32(env_drain_s, kDefaultDrainSec, 0u, 60u);
	return cfg;
}

inline Config LoadConfig(uint32_t vendor_id) {
	return ParseConfig(vendor_id,
	                   std::getenv("KYTY_PIPELINE_FAST_FIRST_COMPUTE"),
	                   std::getenv("KYTY_PIPELINE_FAST_FIRST_THREADS"),
	                   std::getenv("KYTY_PIPELINE_FAST_FIRST_MAX_PENDING"),
	                   std::getenv("KYTY_PIPELINE_FAST_FIRST_RETIRE_S"),
	                   std::getenv("KYTY_PIPELINE_FAST_FIRST_DRAIN_S"));
}

struct Counters {
	std::atomic<uint64_t> cache_hits {0};
	std::atomic<uint64_t> fast_created {0};
	std::atomic<uint64_t> backpressure_sync {0};
	std::atomic<uint64_t> bg_enqueued {0};
	std::atomic<uint64_t> bg_completed {0};
	std::atomic<uint64_t> bg_failed {0};
	std::atomic<uint64_t> swapped {0};
	std::atomic<uint64_t> discarded {0};
	std::atomic<uint64_t> retired_queued {0};
	std::atomic<uint64_t> retired_destroyed {0};
};

template <typename HandleT>
struct ReadyItem {
	uint64_t program_id    = 0;
	HandleT  expected_fast {};
	HandleT  optimized     {};
};

enum class SwapDecision : uint8_t {
	Swapped,
	Discarded,
};

// Pure pointer-safe swap check: replaces `current` with `optimized` only when `current` still equals `expected_fast`.
template <typename HandleT>
inline SwapDecision TryApplySwap(HandleT& current, HandleT expected_fast, HandleT optimized) {
	if (current == expected_fast) {
		current = optimized;
		return SwapDecision::Swapped;
	}
	return SwapDecision::Discarded;
}

// FIFO time-based retire list for replaced fast-first pipeline handles (default 60 s grace window).
template <typename HandleT, typename ClockT = std::chrono::steady_clock>
class RetireList {
public:
	struct Entry {
		HandleT                    handle {};
		typename ClockT::time_point retired_at {};
	};

	void Push(HandleT handle, typename ClockT::time_point now = ClockT::now()) {
		m_entries.push_back(Entry {handle, now});
	}

	template <typename DestroyFn>
	size_t DrainExpired(typename ClockT::time_point now, std::chrono::seconds retire_age, DestroyFn&& destroy_fn) {
		size_t destroyed = 0;
		while (!m_entries.empty()) {
			const auto& front = m_entries.front();
			if (now - front.retired_at < retire_age) {
				break;
			}
			HandleT h = front.handle;
			m_entries.pop_front();
			destroy_fn(h);
			destroyed++;
		}
		return destroyed;
	}

	template <typename DestroyFn>
	size_t DrainAll(DestroyFn&& destroy_fn) {
		size_t destroyed = 0;
		while (!m_entries.empty()) {
			HandleT h = m_entries.front().handle;
			m_entries.pop_front();
			destroy_fn(h);
			destroyed++;
		}
		return destroyed;
	}

	[[nodiscard]] size_t Size() const noexcept { return m_entries.size(); }
	[[nodiscard]] bool   Empty() const noexcept { return m_entries.empty(); }

private:
	std::deque<Entry> m_entries;
};

} // namespace Libs::Graphics::PipelineFastFirst
