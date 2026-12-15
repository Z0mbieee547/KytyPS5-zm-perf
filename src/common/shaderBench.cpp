#include "common/shaderBench.h"

#include "common/slowFrame.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Common::ShaderBench {

namespace {

constexpr uint32_t kReservoirSize = 512u;

const char* KindName(Kind k) noexcept {
	switch (k) {
		case Kind::CsDirect: return "CS";
		case Kind::CsIndirect: return "CS_IND";
		case Kind::CsAsync: return "CS_ASYNC";
		case Kind::CsAsyncIndirect: return "CS_ASYNC_IND";
		case Kind::DrawIndex: return "DRAW";
		case Kind::DrawAuto: return "DRAW_AUTO";
		case Kind::DrawIndirect: return "DRAW_IND";
		default: return "UNKNOWN";
	}
}

struct ShaderKey {
	uint64_t primary   = 0;
	uint64_t secondary = 0;
	uint8_t  kind      = 0;

	bool operator==(const ShaderKey& o) const noexcept {
		return primary == o.primary && secondary == o.secondary && kind == o.kind;
	}
};

struct ShaderKeyHash {
	size_t operator()(const ShaderKey& k) const noexcept {
		uint64_t h = k.primary ^ (k.secondary * 0x9e3779b97f4a7c15ull) ^ (static_cast<uint64_t>(k.kind) * 0xbf58476d1ce4e5b9ull);
		h ^= h >> 30u;
		h *= 0xbf58476d1ce4e5b9ull;
		h ^= h >> 27u;
		h *= 0x94d049bb133111ebull;
		h ^= h >> 31u;
		return static_cast<size_t>(h);
	}
};

struct ShaderStats {
	uint64_t                               calls       = 0;
	uint64_t                               total_ns    = 0;
	uint64_t                               min_ns      = UINT64_MAX;
	uint64_t                               max_ns      = 0;
	uint32_t                               first_frame = UINT32_MAX;
	uint32_t                               last_frame  = 0;
	std::array<uint64_t, SlowFrame::Count> part_ns {};
	std::array<uint32_t, SlowFrame::Count> part_calls {};
	std::array<uint64_t, kReservoirSize>   samples {};
	uint32_t                               sample_count = 0;
	uint64_t                               rng_state    = 0x9e3779b97f4a7c15ull;

	void AddSample(uint64_t ns) noexcept {
		if (sample_count < kReservoirSize) {
			samples[sample_count++] = ns;
			return;
		}
		uint64_t x = rng_state;
		x ^= x << 13u;
		x ^= x >> 7u;
		x ^= x << 17u;
		rng_state = x;
		const uint64_t j = x % calls;
		if (j < kReservoirSize) {
			samples[static_cast<size_t>(j)] = ns;
		}
	}
};

struct State {
	std::mutex                                                mutex;
	std::unordered_map<ShaderKey, ShaderStats, ShaderKeyHash> map;
	std::string                                               out_path;
	std::atomic<uint32_t>                                     current_frame {0};
	uint32_t                                                  start_frame = 0;
	std::atomic<uint64_t>                                     last_flush_ns {0};
	bool                                                      atexit_registered = false;
};

State& GetState() noexcept {
	static State s;
	return s;
}

std::string ResolveOutputPath(const char* env_val) {
	if (env_val != nullptr && std::strcmp(env_val, "1") != 0 && std::strcmp(env_val, "true") != 0 &&
	    std::strcmp(env_val, "TRUE") != 0) {
		return std::string(env_val);
	}
	char              ts[32] {};
	const std::time_t now = std::time(nullptr);
	std::tm           tm_buf {};
#ifdef _WIN32
	localtime_s(&tm_buf, &now);
#else
	localtime_r(&now, &tm_buf);
#endif
	std::strftime(ts, sizeof(ts), "%Y%m%d-%H%M%S", &tm_buf);
	std::error_code             ec;
	const std::filesystem::path prof_dir("_Profiles");
	if (std::filesystem::is_directory(prof_dir, ec) || std::filesystem::create_directories(prof_dir, ec)) {
		return (prof_dir / (std::string("shader_bench_") + ts + ".csv")).string();
	}
	return std::string("shader_bench_") + ts + ".csv";
}

void FlushAtExit() {
	Flush();
}

bool InitConfig() noexcept {
	const char* val = std::getenv("KYTY_TRACE_SHADER_BENCH");
	if (val == nullptr || val[0] == '\0' || (val[0] == '0' && val[1] == '\0')) {
		return false;
	}
	auto& st = GetState();
	try {
		std::lock_guard<std::mutex> lock(st.mutex);
		st.out_path = ResolveOutputPath(val);
		if (const char* sf = std::getenv("KYTY_TRACE_SHADER_BENCH_START_FRAME"); sf != nullptr && sf[0] != '\0') {
			st.start_frame = static_cast<uint32_t>(std::strtoul(sf, nullptr, 10));
		}
		st.last_flush_ns.store(SlowFrame::NowNs(), std::memory_order_relaxed);
		if (!st.atexit_registered) {
			st.atexit_registered = true;
			std::atexit(FlushAtExit);
		}
		std::fprintf(stderr, "SHADER_BENCH enabled -> %s (start_frame=%u)\n", st.out_path.c_str(), st.start_frame);
	} catch (...) {
		return false;
	}
	return true;
}

thread_local std::array<uint64_t, SlowFrame::Count> t_part_ns {};
thread_local std::array<uint32_t, SlowFrame::Count> t_part_calls {};

} // namespace

std::atomic<bool>& LiveEnabledFlag() noexcept {
	static std::atomic<bool> flag {InitConfig()};
	return flag;
}

bool Enabled() noexcept {
	return LiveEnabledFlag().load(std::memory_order_relaxed);
}

void Scope::Start() noexcept {
	m_prev_ns    = SlowFrame::t_bench_ns;
	m_prev_calls = SlowFrame::t_bench_calls;
	if (m_prev_ns == nullptr) {
		t_part_ns.fill(0);
		t_part_calls.fill(0);
		SlowFrame::t_bench_ns    = t_part_ns.data();
		SlowFrame::t_bench_calls = t_part_calls.data();
	}
	m_start = SlowFrame::NowNs();
}

void Scope::Finish() noexcept {
	const uint64_t end_ns  = SlowFrame::NowNs();
	const bool     is_root = (m_prev_ns == nullptr);
	SlowFrame::t_bench_ns    = m_prev_ns;
	SlowFrame::t_bench_calls = m_prev_calls;

	if (!is_root) return;
	if (m_primary == 0 && m_secondary == 0) return;

	auto&          st    = GetState();
	const uint32_t frame = st.current_frame.load(std::memory_order_relaxed);
	if (frame < st.start_frame) return;

	const uint64_t  dt = end_ns >= m_start ? (end_ns - m_start) : 0u;
	const ShaderKey key {m_primary, m_secondary, static_cast<uint8_t>(m_kind)};

	try {
		std::lock_guard<std::mutex> lock(st.mutex);
		auto&                       row = st.map[key];
		row.calls++;
		row.total_ns += dt;
		if (dt < row.min_ns) row.min_ns = dt;
		if (dt > row.max_ns) row.max_ns = dt;
		if (frame < row.first_frame) row.first_frame = frame;
		if (frame > row.last_frame) row.last_frame = frame;
		row.AddSample(dt);
		for (size_t i = 0; i < SlowFrame::Count; i++) {
			row.part_ns[i] += t_part_ns[i];
			row.part_calls[i] += t_part_calls[i];
		}
	} catch (...) {
	}
}

void OnFrame(uint32_t frame) noexcept {
	if (!Enabled()) return;
	auto& st = GetState();
	st.current_frame.store(frame, std::memory_order_relaxed);
	const uint64_t     now            = SlowFrame::NowNs();
	uint64_t           last           = st.last_flush_ns.load(std::memory_order_relaxed);
	constexpr uint64_t kFlushInterval = 10'000'000'000ull; // 10 s
	if (now >= last + kFlushInterval &&
	    st.last_flush_ns.compare_exchange_strong(last, now, std::memory_order_relaxed)) {
		Flush();
	}
}

static size_t FlushInternal() noexcept {
	auto& st = GetState();
	struct RowCopy {
		ShaderKey   key;
		ShaderStats stats;
	};
	std::vector<RowCopy> rows;
	std::string          out_path;
	try {
		std::lock_guard<std::mutex> lock(st.mutex);
		if (st.map.empty()) return 0;
		out_path = st.out_path;
		rows.reserve(st.map.size());
		for (const auto& [k, v]: st.map) {
			rows.push_back({k, v});
		}
	} catch (...) {
		return 0;
	}

	std::sort(rows.begin(), rows.end(), [](const RowCopy& a, const RowCopy& b) {
		return a.stats.total_ns > b.stats.total_ns;
	});

	const std::string tmp_path = out_path + ".tmp";
	FILE*             f        = std::fopen(tmp_path.c_str(), "wb");
	if (f == nullptr) return 0;

	std::fprintf(f,
	             "kind,primary_hash,secondary_hash,calls,first_frame,last_frame,total_ms,avg_us,p50_us,p95_us,min_us,max_us,"
	             "cpu_only_avg_us,gpu_comm_avg_us,fence_wait_avg_us,fence_waits,download_avg_us,downloads,"
	             "sync_buf_avg_us,sync_bufs,upload_img_avg_us,upload_imgs,ft_sync_avg_us,protect_avg_us,"
	             "prep_today_avg_us,bindless_avg_us,bda_avg_us,find_buf_avg_us,rebind_buf_avg_us,rebind_img_avg_us,commit_avg_us,"
	             "targets_avg_us,reads_chk_avg_us,variant_avg_us\n");

	uint64_t total_calls = 0;
	for (auto& r: rows) {
		const auto&  s = r.stats;
		const double n = static_cast<double>(s.calls > 0 ? s.calls : 1u);
		total_calls += s.calls;

		double p50_us = 0.0;
		double p95_us = 0.0;
		if (s.sample_count > 0) {
			std::sort(r.stats.samples.begin(), r.stats.samples.begin() + s.sample_count);
			const size_t i50 = (static_cast<size_t>(s.sample_count) - 1u) * 50u / 100u;
			const size_t i95 = (static_cast<size_t>(s.sample_count) - 1u) * 95u / 100u;
			p50_us           = static_cast<double>(r.stats.samples[i50]) / 1e3;
			p95_us           = static_cast<double>(r.stats.samples[i95]) / 1e3;
		}

		const auto part_us = [&](SlowFrame::Part p) -> double {
			return static_cast<double>(s.part_ns[p]) / 1e3 / n;
		};

		const double total_ms   = static_cast<double>(s.total_ns) / 1e6;
		const double avg_us     = static_cast<double>(s.total_ns) / 1e3 / n;
		const double min_us     = s.min_ns == UINT64_MAX ? 0.0 : static_cast<double>(s.min_ns) / 1e3;
		const double max_us     = static_cast<double>(s.max_ns) / 1e3;
		const double fence_us   = part_us(SlowFrame::FenceWait);
		const double dl_us      = part_us(SlowFrame::Download);
		const double sync_us    = part_us(SlowFrame::SyncBuffer);
		const double upl_img_us = part_us(SlowFrame::UploadImage);
		const double ft_sync_us = part_us(SlowFrame::FtSync) + part_us(SlowFrame::FtOwner) + part_us(SlowFrame::FtStorage);
		const double prot_us    = part_us(SlowFrame::Protect);
		const double gpu_comm   = fence_us + dl_us + sync_us + upl_img_us + ft_sync_us;
		const double cpu_only   = avg_us > fence_us ? (avg_us - fence_us) : 0.0;

		std::fprintf(f,
		             "%s,%016llx,%016llx,%llu,%u,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
		             "%.3f,%.3f,%.3f,%u,%.3f,%u,%.3f,%u,%.3f,%u,%.3f,%.3f,"
		             "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n",
		             KindName(static_cast<Kind>(r.key.kind)),
		             static_cast<unsigned long long>(r.key.primary),
		             static_cast<unsigned long long>(r.key.secondary),
		             static_cast<unsigned long long>(s.calls),
		             s.first_frame == UINT32_MAX ? 0u : s.first_frame, s.last_frame,
		             total_ms, avg_us, p50_us, p95_us, min_us, max_us,
		             cpu_only, gpu_comm, fence_us, s.part_calls[SlowFrame::FenceWait],
		             dl_us, s.part_calls[SlowFrame::Download],
		             sync_us, s.part_calls[SlowFrame::SyncBuffer],
		             upl_img_us, s.part_calls[SlowFrame::UploadImage],
		             ft_sync_us, prot_us,
		             part_us(SlowFrame::PrepToday), part_us(SlowFrame::Bindless), part_us(SlowFrame::Bda),
		             part_us(SlowFrame::FindBuf), part_us(SlowFrame::RebindBuf),
		             part_us(SlowFrame::RebindImg), part_us(SlowFrame::Commit),
		             part_us(SlowFrame::Targets), part_us(SlowFrame::ReadsCheck),
		             part_us(SlowFrame::Variant));
	}
	std::fclose(f);

	std::error_code ec;
	std::filesystem::rename(tmp_path, out_path, ec);
	if (ec) {
		std::filesystem::remove(out_path, ec);
		ec.clear();
		std::filesystem::rename(tmp_path, out_path, ec);
	}
	std::fprintf(stderr, "SHADER_BENCH flushed %zu unique shaders (%llu calls) -> %s\n",
	             rows.size(), static_cast<unsigned long long>(total_calls), out_path.c_str());
	std::fflush(stderr);
	return rows.size();
}

void Flush() noexcept {
	if (!Enabled()) return;
	(void)FlushInternal();
}

bool StartLive(const char* out_path) noexcept {
	if (out_path == nullptr || out_path[0] == '\0') return false;
	LiveEnabledFlag().store(false, std::memory_order_release);
	auto& st = GetState();
	try {
		std::lock_guard<std::mutex> lock(st.mutex);
		st.map.clear();
		st.out_path    = out_path;
		st.start_frame = 0;
		st.last_flush_ns.store(UINT64_MAX - 20'000'000'000ull, std::memory_order_relaxed);
	} catch (...) {
		return false;
	}
	LiveEnabledFlag().store(true, std::memory_order_release);
	return true;
}

size_t StopLive() noexcept {
	LiveEnabledFlag().store(false, std::memory_order_release);
	const size_t n = FlushInternal();
	auto&        st = GetState();
	try {
		std::lock_guard<std::mutex> lock(st.mutex);
		st.map.clear();
	} catch (...) {
	}
	return n;
}

} // namespace Common::ShaderBench
