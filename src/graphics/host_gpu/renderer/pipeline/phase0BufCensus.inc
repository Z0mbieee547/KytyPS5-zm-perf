namespace Phase0BufCensus {
inline bool Enabled() {
	static const bool on = [] { const char* v = std::getenv("KYTY_TRACE_PHASE0_BUF"); return v != nullptr && v[0] == '1'; }();
	return on;
}
inline double TicksToMs(uint64_t ticks) {
	static const double scale = [] {
		const auto t0 = std::chrono::steady_clock::now();
		const uint64_t c0 = ChunkLead::Tsc();
		while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count() < 15) {}
		const uint64_t c1 = ChunkLead::Tsc();
		const auto dt_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
		return (c1 > c0 && dt_ns > 0) ? (static_cast<double>(dt_ns) / 1e6) / static_cast<double>(c1 - c0) : 0.0;
	}();
	return static_cast<double>(ticks) * scale;
}
enum Bucket : uint32_t {
	PlanHit = 0,
	BdaWrDir, BdaWrNonDir, BdaRoCleanDir, BdaRoCleanNonDir, BdaRoDirtyDir, BdaRoDirtyNonDir,
	BufWrDir, BufWrNonDir, BufRoCleanDir, BufRoCleanNonDir, BufRoDirtyDir, BufRoDirtyNonDir,
	SrtWords, Count
};
struct State {
	uint64_t rebind_calls = 0, rebind_ticks = 0;
	uint64_t calls[Count] {}, ticks[Count] {};
	std::chrono::steady_clock::time_point last_report = std::chrono::steady_clock::now();
};
inline State& Get() { static State s; return s; }
inline void Record(Bucket b, uint64_t dt) { auto& s = Get(); s.calls[b]++; s.ticks[b] += dt; }
inline void FinishRebind(uint64_t dt) {
	auto& s = Get();
	s.rebind_calls++; s.rebind_ticks += dt;
	if ((s.rebind_calls & 2047u) != 0u) return;
	const auto now = std::chrono::steady_clock::now();
	const double sec = std::chrono::duration<double>(now - s.last_report).count();
	if (sec < 2.0) return;
	const uint64_t wr_d = s.ticks[BdaWrDir] + s.ticks[BufWrDir], wr_n = s.ticks[BdaWrNonDir] + s.ticks[BufWrNonDir];
	const uint64_t rc_d = s.ticks[BdaRoCleanDir] + s.ticks[BufRoCleanDir], rc_n = s.ticks[BdaRoCleanNonDir] + s.ticks[BufRoCleanNonDir];
	const uint64_t rd_d = s.ticks[BdaRoDirtyDir] + s.ticks[BufRoDirtyDir], rd_n = s.ticks[BdaRoDirtyNonDir] + s.ticks[BufRoDirtyNonDir];
	const uint64_t wr = wr_d + wr_n, rc = rc_d + rc_n, rd = rd_d + rd_n, dir = wr_d + rc_d + rd_d, inc = wr + rc + rd;
	const auto pct = [](uint64_t a, uint64_t b) { return b ? 100.0 * static_cast<double>(a) / static_cast<double>(b) : 0.0; };
	std::fprintf(stderr,
	    "PHASE0_BUF win=%.2fs calls=%llu reb_ms=%.2f inc_ms=%.2f(%.1f%%) plan=%llu(%.2fms,%.1f%%) srt=%llu(%.2fms,%.1f%%) | "
	    "WR=%llu(%.2fms,%.1f%%inc,%.1f%%reb d=%.2f nd=%.2f) "
	    "RO_CLEAN=%llu(%.2fms,%.1f%%inc,%.1f%%reb d=%.2f nd=%.2f) "
	    "RO_DIRTY=%llu(%.2fms,%.1f%%inc,%.1f%%reb d=%.2f nd=%.2f) "
	    "DIRECT=%llu(%.2fms,%.1f%%inc) | bda[w=%.2f c=%.2f d=%.2f] buf[w=%.2f c=%.2f d=%.2f]\n",
	    sec, (unsigned long long)s.rebind_calls, TicksToMs(s.rebind_ticks),
	    TicksToMs(inc), pct(inc, s.rebind_ticks),
	    (unsigned long long)s.calls[PlanHit], TicksToMs(s.ticks[PlanHit]), pct(s.ticks[PlanHit], s.rebind_ticks),
	    (unsigned long long)s.calls[SrtWords], TicksToMs(s.ticks[SrtWords]), pct(s.ticks[SrtWords], s.rebind_ticks),
	    (unsigned long long)(s.calls[BdaWrDir]+s.calls[BdaWrNonDir]+s.calls[BufWrDir]+s.calls[BufWrNonDir]),
	    TicksToMs(wr), pct(wr, inc), pct(wr, s.rebind_ticks), TicksToMs(wr_d), TicksToMs(wr_n),
	    (unsigned long long)(s.calls[BdaRoCleanDir]+s.calls[BdaRoCleanNonDir]+s.calls[BufRoCleanDir]+s.calls[BufRoCleanNonDir]),
	    TicksToMs(rc), pct(rc, inc), pct(rc, s.rebind_ticks), TicksToMs(rc_d), TicksToMs(rc_n),
	    (unsigned long long)(s.calls[BdaRoDirtyDir]+s.calls[BdaRoDirtyNonDir]+s.calls[BufRoDirtyDir]+s.calls[BufRoDirtyNonDir]),
	    TicksToMs(rd), pct(rd, inc), pct(rd, s.rebind_ticks), TicksToMs(rd_d), TicksToMs(rd_n),
	    (unsigned long long)(s.calls[BdaWrDir]+s.calls[BufWrDir]+s.calls[BdaRoCleanDir]+s.calls[BufRoCleanDir]+s.calls[BdaRoDirtyDir]+s.calls[BufRoDirtyDir]),
	    TicksToMs(dir), pct(dir, inc),
	    TicksToMs(s.ticks[BdaWrDir]+s.ticks[BdaWrNonDir]), TicksToMs(s.ticks[BdaRoCleanDir]+s.ticks[BdaRoCleanNonDir]),
	    TicksToMs(s.ticks[BdaRoDirtyDir]+s.ticks[BdaRoDirtyNonDir]), TicksToMs(s.ticks[BufWrDir]+s.ticks[BufWrNonDir]),
	    TicksToMs(s.ticks[BufRoCleanDir]+s.ticks[BufRoCleanNonDir]), TicksToMs(s.ticks[BufRoDirtyDir]+s.ticks[BufRoDirtyNonDir]));
	s = State {}; s.last_report = now;
}
} // namespace Phase0BufCensus
