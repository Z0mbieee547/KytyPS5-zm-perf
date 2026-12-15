#pragma once

#include <cstdint>

// KYTY_TRACE_SHADER_BENCH=<1|csv_path> (diagnostic, default off):
// Camera-independent per-shader-hash microsecond profiler for comparing runs across optimizations.
// Aggregates per-(kind, primary_hash, secondary_hash) CPU processing time, p50/p95 latencies,
// and CPU<->GPU sync/communication waits (FenceWait, Download, SyncBuffer, UploadImage, FtSync).
// Optional KYTY_TRACE_SHADER_BENCH_START_FRAME=<N> skips warmup frames < N.
// Zero overhead when unset (single predicted-false branch per draw/dispatch).
namespace Common::ShaderBench {

enum class Kind : uint8_t {
	CsDirect = 0,
	CsIndirect,
	CsAsync,
	CsAsyncIndirect,
	DrawIndex,
	DrawAuto,
	DrawIndirect,
	Count
};

[[nodiscard]] bool Enabled() noexcept;
void               OnFrame(uint32_t frame) noexcept;
void               Flush() noexcept;
bool               StartLive(const char* out_path) noexcept;
size_t             StopLive() noexcept;

class Scope {
public:
	explicit Scope(Kind kind) noexcept: m_kind(kind), m_on(Enabled()) {
		if (m_on) Start();
	}
	~Scope() noexcept {
		if (m_on) Finish();
	}
	void SetHash(uint64_t primary, uint64_t secondary = 0) noexcept {
		if (m_on) {
			m_primary   = primary;
			m_secondary = secondary;
		}
	}
	Scope(const Scope&)            = delete;
	Scope& operator=(const Scope&) = delete;

private:
	void Start() noexcept;
	void Finish() noexcept;

	uint64_t  m_start      = 0;
	uint64_t  m_primary    = 0;
	uint64_t  m_secondary  = 0;
	uint64_t* m_prev_ns    = nullptr;
	uint32_t* m_prev_calls = nullptr;
	Kind      m_kind       = Kind::CsDirect;
	bool      m_on         = false;
};

} // namespace Common::ShaderBench
