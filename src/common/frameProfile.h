#ifndef KYTY_COMMON_FRAMEPROFILE_H_
#define KYTY_COMMON_FRAMEPROFILE_H_

#include "common/diagFastPath.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace Common::FrameProfile {

// Hierarchical per-frame breakdown buckets ("Where the frame's time goes").
// Zero hot-path overhead when disabled: Enabled() is one relaxed byte load of DiagFastPath::g_state.
enum class Bucket : uint16_t {
	// Top-level groups (parents of sub-buckets or standalone top-level work).
	ExecBindResources = 0, // Execution thread: binding resources
	ExecBindDrawResources, //   a draw's buffers and images
	ExecBindDispatchResources, // a dispatch's buffers and images
	ExecWriteDescriptors,  //   writing descriptors, image transitions
	ExecStageResources,    //   a program stage's images, buffers and samplers

	CommandProcessorWork,  // Command processor: work

	GpuRunningCmdBufs,     // GPU graphics: running command buffers
	GpuComputeDispatches,  //   game compute dispatches
	GpuDraws,              //   game draws
	GpuEmuCallbacks,       //   emulator: callbacks, uploads & marks
	GpuRayTracing,         //   emulator: ray tracing preparation

	ResolveThreadWork,     // Resolve thread: work
	ResolveWalkTables,     //   walking the resource tables
	ResolveMatchVariant,   //   matching the program's variant
	ResolveProgramsFromRegs, // programs from the registers
	ResolveFindProgram,    //   finding the program
	ResolveTakeSlot,       //   waiting for / taking a resolved slot
	ResolvePushQueue,      //   pushing to m_resolved & ringing execution

	ExecRecordDrawDispatch, // Execution thread: recording draws and dispatches
	ExecRenderTargets,      //   render targets
	ExecRecordVulkan,       //   recording the Vulkan commands
	ExecRecordCompute,      //   recording compute Vulkan commands
	ExecPipelineLookup,     //   looking up the Vulkan pipeline
	ExecAdoptPrograms,      //   adopting resolved programs & verifying logged reads
	ExecDrawTargetMemo,     //   prepare draw render state & target memo
	ExecDrawDispatchState,  //   state, checks, resetting bindings

	ResolveHelpersWork,     // Resolve helpers: work
	ExecCheckResolvedAhead, // Execution thread: checking draws resolved ahead
	ExecBetweenOps,         // Execution thread: between operations
	ExecWaitOps,            // Execution thread: waiting in WaitForOperations()

	// Internal self-overhead measurement (not listed as a gameplay work group).
	OverlayPanelDraw,

	Count
};

inline constexpr size_t kBucketCount = static_cast<size_t>(Bucket::Count);

enum class Source : uint8_t {
	Overlay     = 1u << 0u,
	LiveControl = 1u << 1u,
	Env         = 1u << 2u,
};

struct BucketMeta {
	const char* key;
	const char* label;
	Bucket      parent; // Bucket::Count if top-level
	bool        is_internal;
};

[[nodiscard]] const BucketMeta& Meta(Bucket bucket) noexcept;

[[nodiscard]] inline bool Enabled() noexcept {
	return (Common::DiagFastPath::g_state.load(std::memory_order_relaxed) &
	        Common::DiagFastPath::kFrameProfile) != 0;
}

// Enable/disable a specific activation source. Profiler is active while any source is set
// (except Overlay/Env sources are suppressed when KYTY_ZERO_DEBUG=1).
void SetSourceEnabled(Source source, bool enabled) noexcept;
[[nodiscard]] bool SourceEnabled(Source source) noexcept;

// High-resolution monotonic clock in nanoseconds for active scopes.
[[nodiscard]] uint64_t NowNs() noexcept;

// Record externally measured durations (e.g. GPU timestamp queries or overlay panel draw).
void AddExternalNs(Bucket bucket, uint64_t ns, uint64_t calls = 1) noexcept;

// Note a completed presented frame (used to compute ms/frame over a window).
void NoteFrame() noexcept;

namespace Detail {

struct ScopeToken {
	uint64_t start_ns = 0;
	uint32_t depth    = 0;
	Bucket   bucket   = Bucket::Count;
	bool     active   = false;
};

void EnterScope(Bucket bucket, ScopeToken& out) noexcept;
void ExitScope(const ScopeToken& token) noexcept;

} // namespace Detail

class Scope final {
public:
	explicit Scope(Bucket bucket) noexcept {
		if (!Enabled()) [[likely]] {
			return;
		}
		Detail::EnterScope(bucket, m_token);
	}
	~Scope() noexcept {
		if (m_token.active) [[unlikely]] {
			Detail::ExitScope(m_token);
		}
	}
	Scope(const Scope&)            = delete;
	Scope& operator=(const Scope&) = delete;

private:
	Detail::ScopeToken m_token;
};

struct Snapshot {
	std::chrono::steady_clock::time_point timestamp {};
	uint64_t                              frames = 0;
	std::array<uint64_t, kBucketCount>    self_ns {};
	std::array<uint64_t, kBucketCount>    calls {};
};

struct ChildEntry {
	Bucket      bucket       = Bucket::Count;
	const char* key          = "";
	const char* label        = "";
	double      ms_per_frame = 0.0;
	double      pct_of_frame = 0.0;
	uint64_t    calls        = 0;
};

struct GroupEntry {
	Bucket                  bucket           = Bucket::Count;
	const char*             key              = "";
	const char*             label            = "";
	double                  ms_per_frame     = 0.0;
	double                  pct_of_frame     = 0.0;
	uint64_t                calls            = 0;
	std::vector<ChildEntry> children;
	double                  smaller_ms       = 0.0;
	double                  smaller_pct      = 0.0;
	uint32_t                smaller_count    = 0;
};

struct Delta {
	double                  elapsed_s             = 0.0;
	uint64_t                frames                = 0;
	double                  measured_frame_ms     = 0.0;
	double                  total_accounted_ms    = 0.0;
	double                  profile_overhead_ms   = 0.0;
	double                  profile_overhead_pct  = 0.0;
	double                  panel_ms              = 0.0;
	std::vector<GroupEntry> groups;
	double                  smaller_groups_ms     = 0.0;
	double                  smaller_groups_pct    = 0.0;
	uint32_t                smaller_groups_count  = 0;
};

[[nodiscard]] Snapshot CaptureSnapshot() noexcept;
[[nodiscard]] Delta    ComputeDelta(const Snapshot& start, const Snapshot& end) noexcept;

// Format compact machine-readable lines for LIVE_PROFILE / Workflow 03 soft A/B testing.
[[nodiscard]] std::string FormatLiveReport(const Delta& delta, const char* label);

} // namespace Common::FrameProfile

#endif // KYTY_COMMON_FRAMEPROFILE_H_
