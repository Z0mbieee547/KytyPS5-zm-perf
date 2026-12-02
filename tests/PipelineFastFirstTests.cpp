#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "graphics/host_gpu/renderer/pipeline/pipelineFastFirst.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

using namespace Libs::Graphics::PipelineFastFirst;

int g_failures = 0;

void Check(bool cond, const char* expr, int line) {
	if (!cond) {
		std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
		g_failures++;
	}
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

struct FakeClock {
	using duration   = std::chrono::seconds;
	using rep        = duration::rep;
	using period     = duration::period;
	using time_point = std::chrono::time_point<FakeClock>;
	static time_point now() { return time_point(duration(0)); }
};

void TestConfigDefaultsAndOverrides() {
	// NVIDIA defaults ON; non-NVIDIA defaults OFF.
	const auto nv = ParseConfig(0x10deu, nullptr, nullptr, nullptr, nullptr, nullptr);
	CHECK(nv.enabled);
	CHECK(nv.threads == 2u);
	CHECK(nv.max_pending == 1024u);
	CHECK(nv.retire_seconds == 60u);
	CHECK(nv.drain_seconds == 5u);

	const auto amd = ParseConfig(0x1002u, nullptr, nullptr, nullptr, nullptr, nullptr);
	CHECK(!amd.enabled);

	const auto intel = ParseConfig(0x8086u, nullptr, nullptr, nullptr, nullptr, nullptr);
	CHECK(!intel.enabled);

	// Explicit overrides.
	const auto nv_off = ParseConfig(0x10deu, "0", nullptr, nullptr, nullptr, nullptr);
	CHECK(!nv_off.enabled);

	const auto amd_on = ParseConfig(0x1002u, "1", "4", "2048", "90", "10");
	CHECK(amd_on.enabled);
	CHECK(amd_on.threads == 4u);
	CHECK(amd_on.max_pending == 2048u);
	CHECK(amd_on.retire_seconds == 90u);
	CHECK(amd_on.drain_seconds == 10u);

	// Clamping & invalid fallback.
	const auto clamped_hi = ParseConfig(0x10deu, "1", "99", "999999", "9999", "999");
	CHECK(clamped_hi.threads == 8u);
	CHECK(clamped_hi.max_pending == 65536u);
	CHECK(clamped_hi.retire_seconds == 600u);
	CHECK(clamped_hi.drain_seconds == 60u);

	const auto clamped_lo = ParseConfig(0x10deu, "1", "0", "0", "0", "0");
	CHECK(clamped_lo.threads == 1u);
	CHECK(clamped_lo.max_pending == 1u);
	CHECK(clamped_lo.retire_seconds == 1u);
	CHECK(clamped_lo.drain_seconds == 0u);

	const auto invalid = ParseConfig(0x10deu, "", "abc", "-5", "xyz", "-1");
	CHECK(invalid.enabled);
	CHECK(invalid.threads == 2u);
	CHECK(invalid.max_pending == 1024u);
	CHECK(invalid.retire_seconds == 60u);
	CHECK(invalid.drain_seconds == 5u);
}

void TestTryApplySwap() {
	uint64_t current = 100u;
	CHECK(TryApplySwap(current, uint64_t{100}, uint64_t{200}) == SwapDecision::Swapped);
	CHECK(current == 200u);

	// Stale expected_fast (e.g. pipeline was evicted -> 0 or recreated -> 300) must discard.
	current = 0u;
	CHECK(TryApplySwap(current, uint64_t{100}, uint64_t{201}) == SwapDecision::Discarded);
	CHECK(current == 0u);

	current = 300u;
	CHECK(TryApplySwap(current, uint64_t{100}, uint64_t{202}) == SwapDecision::Discarded);
	CHECK(current == 300u);
}

void TestRetireListFifoAndDrain() {
	RetireList<uint64_t, FakeClock> list;
	const auto t0 = FakeClock::time_point(std::chrono::seconds(10));
	const auto t1 = FakeClock::time_point(std::chrono::seconds(25));
	const auto t2 = FakeClock::time_point(std::chrono::seconds(80));

	list.Push(11u, t0);
	list.Push(22u, t1);
	list.Push(33u, t2);
	CHECK(list.Size() == 3u);

	std::vector<uint64_t> destroyed;
	auto destroy = [&](uint64_t h) { destroyed.push_back(h); };

	// At t=69 (59s after t0): nothing expired.
	CHECK(list.DrainExpired(FakeClock::time_point(std::chrono::seconds(69)), std::chrono::seconds(60), destroy) == 0u);
	CHECK(destroyed.empty());
	CHECK(list.Size() == 3u);

	// At t=70 (60s after t0, 45s after t1): only handle 11 expires.
	CHECK(list.DrainExpired(FakeClock::time_point(std::chrono::seconds(70)), std::chrono::seconds(60), destroy) == 1u);
	CHECK(destroyed.size() == 1u && destroyed[0] == 11u);
	CHECK(list.Size() == 2u);

	// At t=85 (60s after t1, 5s after t2): handle 22 expires.
	CHECK(list.DrainExpired(FakeClock::time_point(std::chrono::seconds(85)), std::chrono::seconds(60), destroy) == 1u);
	CHECK(destroyed.size() == 2u && destroyed[1] == 22u);
	CHECK(list.Size() == 1u);

	// Shutdown DrainAll destroys remaining handle 33.
	CHECK(list.DrainAll(destroy) == 1u);
	CHECK(destroyed.size() == 3u && destroyed[2] == 33u);
	CHECK(list.Empty());
}

void TestCounters() {
	Counters c {};
	CHECK(c.cache_hits.load() == 0u);
	CHECK(c.fast_created.load() == 0u);
	CHECK(c.swapped.load() == 0u);
	c.fast_created.fetch_add(1u);
	c.swapped.fetch_add(1u);
	CHECK(c.fast_created.load() == 1u);
	CHECK(c.swapped.load() == 1u);
}

} // namespace

int main() {
	TestConfigDefaultsAndOverrides();
	TestTryApplySwap();
	TestRetireListFifoAndDrain();
	TestCounters();
	if (g_failures != 0) {
		std::fprintf(stderr, "PipelineFastFirstTests FAILED (%d failures)\n", g_failures);
		return 1;
	}
	std::printf("PipelineFastFirstTests PASSED\n");
	return 0;
}
