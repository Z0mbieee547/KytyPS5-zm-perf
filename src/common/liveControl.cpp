#include "common/liveControl.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace Common::LiveSwitch {
namespace {

struct Entry {
	char                 name[48] {};
	std::atomic<int64_t> value {0};
};

constexpr size_t kMaxEntries = 256;

struct Registry {
	std::mutex                     mutex;
	std::array<Entry, kMaxEntries> entries {};
	size_t                         count = 0;
};

Registry& GetRegistry() {
	static Registry reg;
	return reg;
}

std::string NormalizeName(std::string_view name) {
	std::string out;
	out.reserve(std::min<size_t>(name.size(), 47));
	for (char c: name) {
		if (out.size() >= 47) break;
		out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
	}
	return out;
}

bool TryReadEnvInt(const std::string& lower_name, int64_t& out_val) {
	std::string env_name = "KYTY_";
	env_name.reserve(5 + lower_name.size());
	for (char c: lower_name) {
		env_name.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
	}
	const char* v = std::getenv(env_name.c_str());
	if (v == nullptr || v[0] == '\0') return false;
	char*           end    = nullptr;
	const long long parsed = std::strtoll(v, &end, 0);
	if (end == v) return false;
	out_val = static_cast<int64_t>(parsed);
	return true;
}

} // namespace

std::atomic<int64_t>& Find(std::string_view name, int64_t fallback) {
	const std::string norm = NormalizeName(name);
	auto&             reg  = GetRegistry();
	std::lock_guard   lock(reg.mutex);
	for (size_t i = 0; i < reg.count; ++i) {
		if (norm == reg.entries[i].name) return reg.entries[i].value;
	}
	if (reg.count >= kMaxEntries) return reg.entries[kMaxEntries - 1].value;
	Entry& e = reg.entries[reg.count++];
	std::memcpy(e.name, norm.c_str(), norm.size() + 1);
	int64_t init = fallback;
	(void)TryReadEnvInt(norm, init);
	e.value.store(init, std::memory_order_relaxed);
	return e.value;
}

bool Set(std::string_view name, int64_t value) {
	const std::string norm = NormalizeName(name);
	auto&             reg  = GetRegistry();
	std::lock_guard   lock(reg.mutex);
	for (size_t i = 0; i < reg.count; ++i) {
		if (norm == reg.entries[i].name) {
			reg.entries[i].value.store(value, std::memory_order_release);
			return true;
		}
	}
	if (reg.count >= kMaxEntries) return false;
	Entry& e = reg.entries[reg.count++];
	std::memcpy(e.name, norm.c_str(), norm.size() + 1);
	e.value.store(value, std::memory_order_release);
	return true;
}

void DumpAll() {
	auto&           reg = GetRegistry();
	std::lock_guard lock(reg.mutex);
	std::fprintf(stderr, "LIVE_SWITCHES count=%zu\n", reg.count);
	for (size_t i = 0; i < reg.count; ++i) {
		std::fprintf(stderr, "  %s = %lld\n", reg.entries[i].name,
		             static_cast<long long>(reg.entries[i].value.load(std::memory_order_relaxed)));
	}
	std::fflush(stderr);
}

} // namespace Common::LiveSwitch
namespace Common::LiveControl {
namespace {

struct State {
	std::atomic<bool>                     active {false};
	std::atomic<uint64_t>                 present_count {0};
	std::atomic<bool>                     capturing_frametimes {false};
	std::mutex                            ft_mutex;
	std::vector<double>                   frametimes_ms;
	std::chrono::steady_clock::time_point last_present {};
	std::once_flag                        start_once;
	std::string                           control_path;
	std::thread                           worker;
	std::atomic<bool>                     pad_active {false};
	std::mutex                            pad_mutex;
	PadOverride                           pad_state {};
	std::chrono::steady_clock::time_point pad_until {};
#if defined(_WIN32)
	std::mutex render_handle_mutex;
	HANDLE     render_thread_handle = nullptr;
#endif
};

State& GetState() {
	static State s;
	return s;
}

double GetRenderThreadCpuMs() {
#if defined(_WIN32)
	auto&           s = GetState();
	std::lock_guard lock(s.render_handle_mutex);
	if (s.render_thread_handle == nullptr) return -1.0;
	FILETIME create_t {}, exit_t {}, kernel_t {}, user_t {};
	if (!GetThreadTimes(s.render_thread_handle, &create_t, &exit_t, &kernel_t, &user_t)) return -1.0;
	const uint64_t k = (static_cast<uint64_t>(kernel_t.dwHighDateTime) << 32) | kernel_t.dwLowDateTime;
	const uint64_t u = (static_cast<uint64_t>(user_t.dwHighDateTime) << 32) | user_t.dwLowDateTime;
	return static_cast<double>(k + u) * 1e-4;
#else
	return -1.0;
#endif
}

void RunMeasure(double seconds, const std::string& label) {
	if (seconds < 0.2) seconds = 0.2;
	if (seconds > 300.0) seconds = 300.0;
	auto& s = GetState();
	{
		std::lock_guard lock(s.ft_mutex);
		s.frametimes_ms.clear();
		s.frametimes_ms.reserve(static_cast<size_t>(seconds * 120.0));
		s.last_present = std::chrono::steady_clock::now();
	}
	const uint64_t f0   = s.present_count.load(std::memory_order_relaxed);
	const double   cpu0 = GetRenderThreadCpuMs();
	const auto     t0   = std::chrono::steady_clock::now();
	s.capturing_frametimes.store(true, std::memory_order_release);

	std::this_thread::sleep_for(std::chrono::duration<double>(seconds));

	s.capturing_frametimes.store(false, std::memory_order_release);
	const auto     t1      = std::chrono::steady_clock::now();
	const double   cpu1    = GetRenderThreadCpuMs();
	const uint64_t f1      = s.present_count.load(std::memory_order_relaxed);
	const double   elapsed = std::chrono::duration<double>(t1 - t0).count();
	const uint64_t frames  = f1 - f0;
	const double   fps     = elapsed > 0.0 ? static_cast<double>(frames) / elapsed : 0.0;
	const double   cpu_ms  = (cpu0 >= 0.0 && cpu1 >= cpu0 && frames > 0) ? (cpu1 - cpu0) / static_cast<double>(frames) : -1.0;

	std::vector<double> fts;
	{
		std::lock_guard lock(s.ft_mutex);
		fts = s.frametimes_ms;
	}
	double p50 = 0.0, p95 = 0.0, p99 = 0.0;
	if (!fts.empty()) {
		std::sort(fts.begin(), fts.end());
		p50 = fts[static_cast<size_t>(fts.size() * 0.50)];
		p95 = fts[std::min(fts.size() - 1, static_cast<size_t>(fts.size() * 0.95))];
		p99 = fts[std::min(fts.size() - 1, static_cast<size_t>(fts.size() * 0.99))];
	}
	std::fprintf(stderr,
	             "LIVE_MEASURE label=%s sec=%.2f frames=%llu fps=%.2f p50=%.2fms p95=%.2fms p99=%.2fms render_cpu=%.2fms\n",
	             label.empty() ? "default" : label.c_str(), elapsed, static_cast<unsigned long long>(frames), fps, p50,
	             p95, p99, cpu_ms);
	std::fflush(stderr);
}

void RunPgoDump(const std::string& path) {
#if defined(_WIN32)
	using SetFn   = void(__cdecl*)(const char*);
	using WriteFn = int(__cdecl*)();
	const HMODULE mod      = GetModuleHandleA(nullptr);
	auto*         set_fn   = reinterpret_cast<SetFn>(GetProcAddress(mod, "__llvm_profile_set_filename"));
	auto*         write_fn = reinterpret_cast<WriteFn>(GetProcAddress(mod, "__llvm_profile_write_file"));
	if (set_fn != nullptr && write_fn != nullptr) {
		if (!path.empty()) set_fn(path.c_str());
		const int rc = write_fn();
		std::fprintf(stderr, "LIVE_PGO path=%s rc=%d\n", path.c_str(), rc);
	} else {
		std::fprintf(stderr, "LIVE_PGO unavailable (not a PGO-generate build)\n");
	}
	std::fflush(stderr);
#else
	std::fprintf(stderr, "LIVE_PGO unsupported (%s)\n", path.c_str());
	std::fflush(stderr);
#endif
}

void PollLoop() {
	auto&       s       = GetState();
	std::string last_id;
	while (s.active.load(std::memory_order_relaxed)) {
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		std::ifstream in(s.control_path);
		if (!in.is_open()) continue;
		std::string first_line;
		if (!std::getline(in, first_line)) continue;
		std::istringstream iss_id(first_line);
		std::string        kw, id_val;
		if (!(iss_id >> kw >> id_val) || kw != "id" || id_val == last_id) continue;
		last_id = id_val;

		std::fprintf(stderr, "LIVE_BEGIN id=%s\n", last_id.c_str());
		std::fflush(stderr);
		std::string line;
		while (std::getline(in, line)) {
			std::istringstream iss(line);
			std::string        cmd;
			if (!(iss >> cmd) || cmd.empty() || cmd[0] == '#') continue;
			if (cmd == "set") {
				std::string name;
				int64_t     val = 0;
				if (iss >> name >> val) {
					const bool ok = LiveSwitch::Set(name, val);
					std::fprintf(stderr, "LIVE_SET %s=%lld ok=%d\n", name.c_str(), static_cast<long long>(val), ok ? 1 : 0);
					std::fflush(stderr);
				}
			} else if (cmd == "switches") {
				LiveSwitch::DumpAll();
			} else if (cmd == "measure") {
				double      sec = 5.0;
				std::string label;
				if (iss >> sec) {
					(void)(iss >> label);
					RunMeasure(sec, label);
				}
			} else if (cmd == "sleep") {
				double sec = 1.0;
				if (iss >> sec && sec > 0.0 && sec <= 120.0) {
					std::this_thread::sleep_for(std::chrono::duration<double>(sec));
				}
			} else if (cmd == "pad") {
				std::string first;
				if (iss >> first) {
					if (first == "clear" || first == "off") {
						s.pad_active.store(false, std::memory_order_release);
						std::fprintf(stderr, "LIVE_PAD cleared\n");
						std::fflush(stderr);
					} else {
						PadOverride ov {};
						ov.lx = std::atoi(first.c_str());
						std::string btn_hex;
						double      sec = 1.0;
						if (iss >> ov.ly >> ov.rx >> ov.ry >> btn_hex >> sec) {
							ov.buttons = static_cast<uint32_t>(std::strtoul(btn_hex.c_str(), nullptr, 16));
							if (sec < 0.05) sec = 0.05;
							if (sec > 120.0) sec = 120.0;
							{
								std::lock_guard lock(s.pad_mutex);
								s.pad_state = ov;
								s.pad_until = std::chrono::steady_clock::now() +
								              std::chrono::duration_cast<std::chrono::steady_clock::duration>(
								                  std::chrono::duration<double>(sec));
							}
							s.pad_active.store(true, std::memory_order_release);
							std::fprintf(stderr, "LIVE_PAD lx=%d ly=%d rx=%d ry=%d btn=0x%x sec=%.2f\n",
							             ov.lx, ov.ly, ov.rx, ov.ry, ov.buttons, sec);
							std::fflush(stderr);
						}
					}
				}
			} else if (cmd == "pgo") {
				std::string pgo_path;
				(void)(iss >> pgo_path);
				RunPgoDump(pgo_path);
			}
		}
		std::fprintf(stderr, "LIVE_END id=%s\n", last_id.c_str());
		std::fflush(stderr);
	}
}

void EnsureStarted() {
	auto& s = GetState();
	std::call_once(s.start_once, [&]() {
		const char* env = std::getenv("KYTY_LIVE_FILE");
		if (env == nullptr || env[0] == '\0') return;
		s.control_path = env;
		s.active.store(true, std::memory_order_release);
		std::fprintf(stderr, "LIVE_CONTROL enabled file=%s\n", s.control_path.c_str());
		std::fflush(stderr);
		s.worker = std::thread(PollLoop);
		s.worker.detach();
	});
}

} // namespace

void RegisterRenderThread() {
	EnsureStarted();
#if defined(_WIN32)
	auto& s = GetState();
	if (!s.active.load(std::memory_order_relaxed)) return;
	HANDLE dup = nullptr;
	if (DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &dup, THREAD_QUERY_INFORMATION,
	                    FALSE, 0)) {
		std::lock_guard lock(s.render_handle_mutex);
		if (s.render_thread_handle != nullptr) CloseHandle(s.render_thread_handle);
		s.render_thread_handle = dup;
	}
#endif
}

void NotePresent() {
	EnsureStarted();
	auto& s = GetState();
	if (!s.active.load(std::memory_order_relaxed)) return;
	s.present_count.fetch_add(1, std::memory_order_relaxed);
	if (s.capturing_frametimes.load(std::memory_order_relaxed)) {
		const auto      now = std::chrono::steady_clock::now();
		std::lock_guard lock(s.ft_mutex);
		const double    ms = std::chrono::duration<double, std::milli>(now - s.last_present).count();
		s.last_present     = now;
		if (ms > 0.0 && ms < 10000.0) s.frametimes_ms.push_back(ms);
	}
}

bool GetPadOverride(PadOverride& out) {
	auto& s = GetState();
	if (!s.pad_active.load(std::memory_order_acquire)) return false;
	std::lock_guard lock(s.pad_mutex);
	if (std::chrono::steady_clock::now() >= s.pad_until) {
		s.pad_active.store(false, std::memory_order_release);
		return false;
	}
	out = s.pad_state;
	return true;
}

} // namespace Common::LiveControl