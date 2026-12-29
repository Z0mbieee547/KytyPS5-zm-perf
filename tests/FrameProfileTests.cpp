#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "common/frameProfile.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

namespace {

using namespace Common::FrameProfile;

int g_failures = 0;

void Check(bool cond, const char* expr, int line) {
	if (!cond) {
		std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
		g_failures++;
	}
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

void BusySpinUs(int us) {
	const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
	while (std::chrono::steady_clock::now() < end) {
	}
}

void TestDisabledZeroCollection() {
	CHECK(!Enabled());
	const auto s0 = CaptureSnapshot();
	{
		const Scope sc(Bucket::ExecRecordDrawDispatch);
		BusySpinUs(200);
	}
	NoteFrame();
	AddExternalNs(Bucket::GpuDraws, 500000ull);
	const auto s1 = CaptureSnapshot();
	const auto d  = ComputeDelta(s0, s1);
	CHECK(d.frames == 0);
	CHECK(d.groups.empty());
	CHECK(d.total_accounted_ms == 0.0);
}

void TestMultiSourceActivation() {
	SetSourceEnabled(Source::Overlay, true);
	CHECK(Enabled());
	SetSourceEnabled(Source::LiveControl, true);
	CHECK(Enabled());
	SetSourceEnabled(Source::Overlay, false);
	CHECK(Enabled());
	SetSourceEnabled(Source::LiveControl, false);
	CHECK(!Enabled());
}

void TestHierarchyNoDoubleCountAndMultithread() {
	SetSourceEnabled(Source::LiveControl, true);
	const auto s0 = CaptureSnapshot();

	std::thread worker([] {
		const Scope cp(Bucket::CommandProcessorWork);
		BusySpinUs(1500);
	});

	{
		const Scope parent(Bucket::ExecRecordDrawDispatch);
		BusySpinUs(500);
		{
			const Scope child(Bucket::ExecRenderTargets);
			BusySpinUs(1500);
		}
	}
	AddExternalNs(Bucket::GpuDraws, 2'000'000ull, 10);
	AddExternalNs(Bucket::OverlayPanelDraw, 500'000ull, 1);
	NoteFrame();
	NoteFrame();
	worker.join();

	const auto s1 = CaptureSnapshot();
	SetSourceEnabled(Source::LiveControl, false);

	const auto d = ComputeDelta(s0, s1);
	CHECK(d.frames == 2);
	CHECK(d.groups.size() >= 3);
	CHECK(d.panel_ms > 0.2 && d.panel_ms < 0.35);

	bool found_exec = false;
	bool found_rt   = false;
	bool found_cp   = false;
	bool found_gpu  = false;
	for (const auto& g: d.groups) {
		if (g.bucket == Bucket::ExecRecordDrawDispatch) {
			found_exec = true;
			// Total should be ~1.0 ms/frame (2 ms / 2 frames), never double-counted (~1.75 ms).
			CHECK(g.ms_per_frame > 0.5 && g.ms_per_frame < 2.5);
			for (const auto& c: g.children) {
				if (c.bucket == Bucket::ExecRenderTargets) {
					found_rt = true;
					CHECK(c.ms_per_frame > 0.4 && c.ms_per_frame <= g.ms_per_frame + 0.05);
				}
			}
		} else if (g.bucket == Bucket::CommandProcessorWork) {
			found_cp = true;
			CHECK(g.ms_per_frame > 0.4);
		} else if (g.bucket == Bucket::GpuRunningCmdBufs) {
			found_gpu = true;
			CHECK(g.ms_per_frame > 0.9 && g.ms_per_frame < 1.1);
		}
	}
	CHECK(found_exec);
	CHECK(found_rt);
	CHECK(found_cp);
	CHECK(found_gpu);

	const std::string report = FormatLiveReport(d, "test_ab");
	CHECK(report.find("LIVE_PROFILE label=test_ab") != std::string::npos);
	CHECK(report.find("LIVE_PROFILE_PART label=test_ab part=exec_record") != std::string::npos);
	CHECK(report.find("LIVE_PROFILE_SUB label=test_ab parent=exec_record part=exec_rt") != std::string::npos);
}

void TestNowNsAccuracy() {
	const uint64_t t0 = NowNs();
	BusySpinUs(5000);
	const uint64_t t1    = NowNs();
	const double   dt_ms = static_cast<double>(t1 > t0 ? (t1 - t0) : 0ull) / 1.0e6;
	CHECK(t1 > t0);
	CHECK(dt_ms > 3.0 && dt_ms < 25.0);
}

} // namespace

int main() {
	TestDisabledZeroCollection();
	TestNowNsAccuracy();
	TestMultiSourceActivation();
	TestHierarchyNoDoubleCountAndMultithread();
	if (g_failures != 0) {
		std::fprintf(stderr, "FrameProfileTests: %d failure(s)\n", g_failures);
		return 1;
	}
	std::printf("FrameProfileTests: ALL PASSED\n");
	return 0;
}
