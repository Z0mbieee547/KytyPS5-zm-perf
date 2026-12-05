#include "common/envRead.h"
#include "graphics/presentation/streamlineDlss.h"


#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <atomic>
#include <cfloat>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Libs::Graphics::StreamlineDlss {

namespace {

constexpr uint64_t kSdkVersion = (2ull << 48u) | (14ull << 32u) | (16ull << 16u) | 0xfedcull;
constexpr uint32_t kFeatureReflex = 3u;
constexpr uint32_t kFeaturePcl    = 4u;
constexpr uint32_t kFeatureDlssG  = 1000u;

constexpr uint32_t kBufDepth         = 0u;
constexpr uint32_t kBufMotionVectors = 1u;
constexpr uint32_t kBufBackbuffer = 5u;
constexpr uint32_t kBufHudlessColor  = 2u;
constexpr uint8_t  kResTex2d         = 0u;
constexpr uint32_t kLifeValidPresent = 1u;
constexpr uint8_t  kSlFalse          = 0u;
constexpr uint8_t  kSlTrue           = 1u;
constexpr uint8_t  kSlInvalid        = 2u;

constexpr uint64_t kPrefDisableClTracking = 1ull << 0u;
constexpr uint64_t kPrefDisableDebugText  = 1ull << 1u;
constexpr uint64_t kPrefFrameBasedTagging = 1ull << 7u;
constexpr uint32_t kRenderApiVulkan       = 2u;
constexpr uint32_t kLogDefault            = 1u;
constexpr uint32_t kDlssgOff              = 0u;
constexpr uint32_t kDlssgOn               = 1u;
constexpr uint32_t kReflexLowLatencyBoost = 2u;

struct SlGuid {
	uint32_t d1;
	uint16_t d2;
	uint16_t d3;
	uint8_t  d4[8];
};

struct SlBase {
	SlBase* next          = nullptr;
	SlGuid  structType    = {};
	size_t  structVersion = 1;
};

constexpr SlGuid kGuidPreferences   {0x1ca10965u, 0xbf8eu, 0x432bu, {0x8d, 0xa1, 0x67, 0x16, 0xd8, 0x79, 0xfb, 0x14}};
constexpr SlGuid kGuidResource      {0x3a9d70cfu, 0x2418u, 0x4b72u, {0x83, 0x91, 0x13, 0xf8, 0x72, 0x1c, 0x72, 0x61}};
constexpr SlGuid kGuidResourceTag   {0x4c6a5aadu, 0xb445u, 0x496cu, {0x87, 0xff, 0x1a, 0xf3, 0x84, 0x5b, 0xe6, 0x53}};
constexpr SlGuid kGuidConstants     {0xdcd35ad7u, 0x4e4au, 0x4badu, {0xa9, 0x0c, 0xe0, 0xc4, 0x9e, 0xb2, 0x3a, 0xfe}};
constexpr SlGuid kGuidViewport      {0x171b6435u, 0x9b3cu, 0x4fc8u, {0x99, 0x94, 0xfb, 0xe5, 0x25, 0x69, 0xaa, 0xa4}};
constexpr SlGuid kGuidAdapterInfo   {0x0677315fu, 0xa746u, 0x4492u, {0x9f, 0x42, 0xcb, 0x61, 0x42, 0xc9, 0xc3, 0xd4}};
constexpr SlGuid kGuidFeatureReqs   {0x66714097u, 0xac6du, 0x4bc6u, {0x89, 0x15, 0x1e, 0x0f, 0x55, 0xa6, 0xb6, 0x1f}};
constexpr SlGuid kGuidDlssgOptions  {0xfac5f1cbu, 0x2dfdu, 0x4f36u, {0xa1, 0xe6, 0x3a, 0x9e, 0x86, 0x52, 0x56, 0xc5}};
constexpr SlGuid kGuidDlssgState    {0xcc8ac8e1u, 0xa179u, 0x44f5u, {0x97, 0xfa, 0xe7, 0x41, 0x12, 0xf9, 0xbc, 0x61}};
constexpr SlGuid kGuidReflexOptions {0xf03af81au, 0x6d0bu, 0x4902u, {0xa6, 0x51, 0xc4, 0x96, 0x5e, 0x21, 0x54, 0x34}};

using SlLogCb = void (*)(uint32_t type, const char* msg);

struct SlPreferences {
	SlBase          base {nullptr, kGuidPreferences, 1};
	bool            showConsole        = false;
	uint32_t        logLevel           = kLogDefault;
	const wchar_t** pathsToPlugins     = nullptr;
	uint32_t        numPathsToPlugins  = 0;
	const wchar_t*  pathToLogsAndData  = nullptr;
	void*           allocateCallback   = nullptr;
	void*           releaseCallback    = nullptr;
	SlLogCb         logMessageCallback = nullptr;
	uint64_t        flags              = kPrefDisableClTracking | kPrefDisableDebugText | kPrefFrameBasedTagging;
	const uint32_t* featuresToLoad     = nullptr;
	uint32_t        numFeaturesToLoad  = 0;
	uint32_t        applicationId      = 0;
	uint32_t        engine             = 0;
	const char*     engineVersion      = nullptr;
	const char*     projectId          = nullptr;
	uint32_t        renderAPI          = kRenderApiVulkan;
};
static_assert(offsetof(SlPreferences, renderAPI) == 136);

struct SlVersion { uint32_t major = 0, minor = 0, build = 0; };

struct SlAdapterInfo {
	SlBase         base {nullptr, kGuidAdapterInfo, 1};
	const uint8_t* deviceLUID       = nullptr;
	uint32_t       deviceLUIDSize   = 0;
	void*          vkPhysicalDevice = nullptr;
};
static_assert(offsetof(SlAdapterInfo, vkPhysicalDevice) == 48);

struct SlFeatureRequirements {
	SlBase          base {nullptr, kGuidFeatureReqs, 2};
	uint32_t        flags                          = 0;
	uint32_t        maxNumCPUThreads               = 0;
	uint32_t        maxNumViewports                = 0;
	uint32_t        numRequiredTags                = 0;
	const uint32_t* requiredTags                   = nullptr;
	SlVersion       osVersionDetected              = {};
	SlVersion       osVersionRequired              = {};
	SlVersion       driverVersionDetected          = {};
	SlVersion       driverVersionRequired          = {};
	uint32_t        vkNumComputeQueuesRequired     = 0;
	uint32_t        vkNumGraphicsQueuesRequired    = 0;
	uint32_t        vkNumDeviceExtensions          = 0;
	const char**    vkDeviceExtensions             = nullptr;
	uint32_t        vkNumInstanceExtensions        = 0;
	const char**    vkInstanceExtensions           = nullptr;
	uint32_t        vkNumFeatures12                = 0;
	const char**    vkFeatures12                   = nullptr;
	uint32_t        vkNumFeatures13                = 0;
	const char**    vkFeatures13                   = nullptr;
	uint32_t        vkNumOpticalFlowQueuesRequired = 0;
};
static_assert(offsetof(SlFeatureRequirements, vkNumOpticalFlowQueuesRequired) == 176);

struct SlResource {
	SlBase   base {nullptr, kGuidResource, 1};
	uint8_t  type              = kResTex2d;
	void*    native            = nullptr;
	void*    memory            = nullptr;
	void*    view              = nullptr;
	uint32_t state             = 0;
	uint32_t width             = 0;
	uint32_t height            = 0;
	uint32_t nativeFormat      = 0;
	uint32_t mipLevels         = 1;
	uint32_t arrayLayers       = 1;
	uint64_t gpuVirtualAddress = 0;
	uint32_t flags             = 0;
	uint32_t usage             = 0;
	uint16_t internalFlags     = 0;
	uint16_t reserved          = 0;
};
static_assert(sizeof(SlResource) == 112);

struct SlExtent { uint32_t top = 0, left = 0, width = 0, height = 0; };

struct SlResourceTag {
	SlBase      base {nullptr, kGuidResourceTag, 1};
	SlResource* resource  = nullptr;
	uint32_t    type      = 0;
	uint32_t    lifecycle = kLifeValidPresent;
	SlExtent    extent    = {};
};
static_assert(sizeof(SlResourceTag) == 64);

struct SlConstants {
	SlBase  base {nullptr, kGuidConstants, 2};
	float   cameraViewToClip[16]     = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
	float   clipToCameraView[16]     = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
	float   clipToLensClip[16]       = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
	float   clipToPrevClip[16]       = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
	float   prevClipToClip[16]       = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
	float   jitterOffset[2]          = {0.0f, 0.0f};
	float   mvecScale[2]             = {1.0f, 1.0f};
	float   cameraPinholeOffset[2]   = {0.0f, 0.0f};
	float   cameraPos[3]             = {0.0f, 0.0f, 0.0f};
	float   cameraUp[3]              = {0.0f, 1.0f, 0.0f};
	float   cameraRight[3]           = {1.0f, 0.0f, 0.0f};
	float   cameraFwd[3]             = {0.0f, 0.0f, 1.0f};
	float   cameraNear               = 0.1f;
	float   cameraFar                = 10000.0f;
	float   cameraFOV                = 1.04719755f;
	float   cameraAspectRatio        = 16.0f / 9.0f;
	float   motionVectorsInvalidValue = FLT_MAX;
	uint8_t depthInverted            = kSlTrue;
	uint8_t cameraMotionIncluded     = kSlTrue;
	uint8_t motionVectors3D          = kSlFalse;
	uint8_t reset                    = kSlFalse;
	uint8_t orthographicProjection   = kSlFalse;
	uint8_t motionVectorsDilated     = kSlFalse;
	uint8_t motionVectorsJittered    = kSlFalse;
	float   minRelativeLinearDepthObjectSeparation = 40.0f;
};
static_assert(sizeof(SlConstants) == 456);

struct SlViewportHandle { SlBase base {nullptr, kGuidViewport, 1}; uint32_t value = 0; };

struct SlDlssgOptions {
	SlBase   base {nullptr, kGuidDlssgOptions, 5};
	uint32_t mode                             = kDlssgOff;
	uint32_t numFramesToGenerate              = 1;
	uint32_t flags                            = 0;
	uint32_t dynamicResWidth                  = 0;
	uint32_t dynamicResHeight                 = 0;
	uint32_t numBackBuffers                   = 0;
	uint32_t mvecDepthWidth                   = 0;
	uint32_t mvecDepthHeight                  = 0;
	uint32_t colorWidth                       = 0;
	uint32_t colorHeight                      = 0;
	uint32_t colorBufferFormat                = 0;
	uint32_t mvecBufferFormat                 = 0;
	uint32_t depthBufferFormat                = 0;
	uint32_t hudLessBufferFormat              = 0;
	uint32_t uiBufferFormat                   = 0;
	void (*onErrorCallback)(const int32_t*)   = nullptr;
	uint8_t  reserved15                       = kSlInvalid;
	uint32_t queueParallelismMode             = 0;
	uint8_t  enableUserInterfaceRecomposition = kSlFalse;
	float    dynamicTargetFrameRate           = 0.0f;
};

struct SlDlssgState {
	SlBase   base {nullptr, kGuidDlssgState, 4};
	uint64_t estimatedVRAMUsageInBytes       = 0;
	uint32_t status                          = 0;
	uint32_t minWidthOrHeight                = 0;
	uint32_t numFramesActuallyPresented      = 0;
	uint32_t numFramesToGenerateMax          = 0;
	uint8_t  reserved4                       = 0;
	uint8_t  isVsyncSupportAvailable         = 0;
	void*    inputsProcessingCompletionFence = nullptr;
	uint64_t lastPresentInputsFenceValue     = 0;
	uint8_t  isDynamicMfgSupported           = 0;
};

struct SlReflexOptions {
	SlBase   base {nullptr, kGuidReflexOptions, 1};
	uint32_t mode                 = kReflexLowLatencyBoost;
	uint32_t frameLimitUs         = 0;
	bool     useMarkersToOptimize = false;
	uint16_t virtualKey           = 0;
	uint32_t idThread             = 0;
};

using PfnSlInit                   = int32_t (*)(const SlPreferences*, uint64_t);
using PfnSlShutdown               = int32_t (*)();
using PfnSlIsFeatureSupported     = int32_t (*)(uint32_t, const SlAdapterInfo*);
using PfnSlGetFeatureRequirements = int32_t (*)(uint32_t, SlFeatureRequirements*);
using PfnSlGetFeatureFunction     = int32_t (*)(uint32_t, const char*, void**);
using PfnSlGetNewFrameToken       = int32_t (*)(void**, const uint32_t*);
using PfnSlSetConstants           = int32_t (*)(const SlConstants*, const void*, const SlViewportHandle*);
using PfnSlSetTagForFrame         = int32_t (*)(const void*, const SlViewportHandle*, const SlResourceTag*, uint32_t, void*);
using PfnSlDlssgSetOptions        = int32_t (*)(const SlViewportHandle*, const SlDlssgOptions*);
using PfnSlDlssgGetState          = int32_t (*)(const SlViewportHandle*, SlDlssgState*, const SlDlssgOptions*);
using PfnSlReflexSetOptions       = int32_t (*)(const SlReflexOptions*);
using PfnSlPclSetMarker           = int32_t (*)(uint32_t, const void*);

struct State {
#if defined(_WIN32)
	HMODULE dll = nullptr;
#endif
	PfnSlInit                   slInit                   = nullptr;
	PfnSlShutdown               slShutdown               = nullptr;
	PfnSlIsFeatureSupported     slIsFeatureSupported     = nullptr;
	PfnSlGetFeatureRequirements slGetFeatureRequirements = nullptr;
	PfnSlGetFeatureFunction     slGetFeatureFunction     = nullptr;
	PfnSlGetNewFrameToken       slGetNewFrameToken       = nullptr;
	PfnSlSetConstants           slSetConstants           = nullptr;
	PfnSlSetTagForFrame         slSetTagForFrame         = nullptr;
	PfnSlDlssgSetOptions        slDLSSGSetOptions        = nullptr;
	PfnSlDlssgGetState          slDLSSGGetState          = nullptr;
	PfnSlReflexSetOptions       slReflexSetOptions       = nullptr;
	PfnSlPclSetMarker           slPCLSetMarker           = nullptr;
	void*                       last_token               = nullptr;
	uint32_t                    presented_last           = 1;
	uint32_t                    dlssg_status             = 0;
	bool                        logged_inputs            = false;
	std::chrono::steady_clock::time_point fps_win_start {};
	uint64_t                    fps_win_presented        = 0;
	double                      measured_fg_fps          = 0.0;

	bool                     initialized     = false;
	bool                     active          = false;
	uint32_t                 max_gen         = 1;
	uint32_t                 target_mult     = 2;
	uint32_t                 frame_index     = 0;
	uint64_t                 total_presented = 0;
	std::string              resolved_dir;
	std::vector<std::string> req_inst_exts;
	std::vector<std::string> req_dev_exts;

	std::mutex      inputs_mutex;
	SceneAttachment last_depth {};
	SceneAttachment last_mvec {};
	SceneAttachment last_fsr3_hudless {};
	Fsr3Constants   last_fsr3 {};
	bool            fsr3_fresh        = false;
	bool            fg_ever_ready     = false;
	uint32_t        fsr3_stale_frames = 0;
	bool            queried_max_gen   = false;
	GraphicContext* gfx_ctx      = nullptr;
	struct SnapImage {
		VulkanImage   img {};
		vk::ImageView view        = nullptr;
		vk::Format    format      = vk::Format::eUndefined;
		uint32_t      width       = 0;
		uint32_t      height      = 0;
		bool          initialized = false;
	};
	static constexpr uint32_t         kSnapSlots = 3u;
	std::array<SnapImage, kSnapSlots> snap_depth {};
	std::array<SnapImage, kSnapSlots> snap_mvec {};
	std::array<SnapImage, kSnapSlots> snap_hudless {};
	uint32_t                          snap_cursor = 0u;
	uint32_t                          snap_hudless_cursor = 0u;
	bool            opts_applied      = false;
	SlDlssgOptions  last_opts {};
};

State g_sl;

void SlLogCallback(uint32_t type, const char* msg) {
	if (msg == nullptr) return;
	if (type >= 1u) {
		std::fprintf(stderr, "STREAMLINE[%s]: %s\n", type == 2u ? "ERR" : "WARN", msg);
	}
}

std::filesystem::path FindStreamlineDir() {
	if (const char* env = std::getenv("KYTY_STREAMLINE_DIR"); env != nullptr && env[0] != '\0') {
		return std::filesystem::path(env);
	}
#if defined(_WIN32)
	wchar_t exe_buf[MAX_PATH] {};
	const DWORD len = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
	if (len > 0 && len < MAX_PATH) {
		const auto exe_dir = std::filesystem::path(exe_buf).parent_path();
		const std::array<std::filesystem::path, 4> candidates = {
		    exe_dir / "streamline" / "bin" / "x64",
		    exe_dir / "install" / "streamline" / "bin" / "x64",
		    exe_dir.parent_path() / "streamline" / "bin" / "x64",
		    exe_dir.parent_path().parent_path() / "streamline" / "bin" / "x64",
		};
		for (const auto& c: candidates) {
			if (std::filesystem::exists(c / "sl.interposer.dll")) return c;
		}
		return candidates[0];
	}
#endif
	return std::filesystem::path("streamline") / "bin" / "x64";
}

bool HasExt(const std::vector<const char*>& list, const char* name) {
	for (const char* e: list) {
		if (std::strcmp(e, name) == 0) return true;
	}
	return false;
}

bool IsExtAvailable(const std::vector<vk::ExtensionProperties>& avail, const char* name) {
	for (const auto& e: avail) {
		if (std::strcmp(e.extensionName, name) == 0) return true;
	}
	return false;
}

} // namespace

bool Requested() {
	const char* v = std::getenv("KYTY_DLSS_FG");
	return v != nullptr && v[0] == '1';
}

bool Active() {
	return g_sl.active;
}

OverlayStats GetOverlayStats() noexcept {
	OverlayStats out {};
	out.active      = g_sl.active;
	out.target_mult = g_sl.target_mult;
	if (!g_sl.active) return out;
	std::scoped_lock lock(g_sl.inputs_mutex);
	out.presented_last  = g_sl.presented_last;
	out.status          = g_sl.dlssg_status;
	out.has_depth       = (g_sl.last_depth.image != nullptr);
	out.has_mvec        = (g_sl.last_mvec.image != nullptr);
	out.total_presented = g_sl.total_presented;
	out.fg_fps          = g_sl.measured_fg_fps;
	return out;
}

uint32_t TargetMultiplier() {
	uint32_t mult = 2;
	if (const char* v = std::getenv("KYTY_DLSS_FG_MULT"); v != nullptr && v[0] != '\0') {
		const auto parsed = std::strtoul(v, nullptr, 10);
		if (parsed >= 2u && parsed <= 4u) mult = static_cast<uint32_t>(parsed);
	}
	return mult;
}

std::string ResolvedDirectory() {
	return g_sl.resolved_dir.empty() ? FindStreamlineDir().string() : g_sl.resolved_dir;
}

bool InitBeforeVulkan(PFN_vkGetInstanceProcAddr& get_instance_proc_addr, bool force_check) {
#if !defined(_WIN32)
	(void)get_instance_proc_addr;
	(void)force_check;
	return false;
#else
	if (!force_check && !Requested()) return false;
	if (g_sl.initialized) return true;

	const auto dir = FindStreamlineDir();
	g_sl.resolved_dir = dir.string();
	const std::array<const char*, 6> required_dlls = {
	    "sl.interposer.dll", "sl.common.dll", "sl.dlss_g.dll", "sl.reflex.dll", "sl.pcl.dll", "nvngx_dlssg.dll",
	};
	bool any_missing = false;
	for (const char* name: required_dlls) {
		if (!std::filesystem::exists(dir / name)) {
			std::fprintf(stderr, "DLSS_FG: missing required file '%s' in '%s' (run Get-NVIDIA-DLSS.cmd)\n",
			             name, g_sl.resolved_dir.c_str());
			any_missing = true;
		}
	}
	if (any_missing) {
		std::fprintf(stderr, "DLSS_FG: falling back to standard Vulkan present\n");
		return false;
	}

	const auto interposer_path = (dir / "sl.interposer.dll").wstring();
	g_sl.dll = LoadLibraryExW(interposer_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
	if (g_sl.dll == nullptr) {
		std::fprintf(stderr, "DLSS_FG: LoadLibraryExW failed for '%s' (err=%lu); falling back\n",
		             (dir / "sl.interposer.dll").string().c_str(), static_cast<unsigned long>(GetLastError()));
		return false;
	}

	auto load = [&](auto& fn, const char* sym) -> bool {
		fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(g_sl.dll, sym));
		if (fn == nullptr) {
			std::fprintf(stderr, "DLSS_FG: missing export '%s' in sl.interposer.dll\n", sym);
			return false;
		}
		return true;
	};
	auto sl_vk_get_inst = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(g_sl.dll, "vkGetInstanceProcAddr"));
	if (!load(g_sl.slInit, "slInit") || !load(g_sl.slShutdown, "slShutdown") ||
	    !load(g_sl.slIsFeatureSupported, "slIsFeatureSupported") ||
	    !load(g_sl.slGetFeatureRequirements, "slGetFeatureRequirements") ||
	    !load(g_sl.slGetFeatureFunction, "slGetFeatureFunction") ||
	    !load(g_sl.slGetNewFrameToken, "slGetNewFrameToken") || !load(g_sl.slSetConstants, "slSetConstants") ||
	    !load(g_sl.slSetTagForFrame, "slSetTagForFrame") || sl_vk_get_inst == nullptr) {
		FreeLibrary(g_sl.dll);
		g_sl.dll = nullptr;
		return false;
	}

	const std::wstring dir_w = dir.wstring();
	const wchar_t*     plugin_paths[1] = {dir_w.c_str()};
	const uint32_t     features[3]     = {kFeatureDlssG, kFeatureReflex, kFeaturePcl};
	SlPreferences      pref {};
	pref.pathsToPlugins    = plugin_paths;
	pref.numPathsToPlugins = 1;
	if (Common::EnvRead::ZeroDebug()) {
		pref.logLevel           = 0; // sl::LogLevel::eOff
		pref.logMessageCallback = nullptr;
	} else {
		pref.logMessageCallback = &SlLogCallback;
		if ((std::getenv("KYTY_DLSS_VERBOSE") != nullptr && std::getenv("KYTY_DLSS_VERBOSE")[0] == '1')) pref.logLevel = 2;
	}
	pref.featuresToLoad    = features;
	pref.numFeaturesToLoad = 3;
	pref.applicationId     = 231313132u;
	pref.renderAPI         = kRenderApiVulkan;

	const int32_t res = g_sl.slInit(&pref, kSdkVersion);
	if (res != 0) {
		std::fprintf(stderr, "DLSS_FG: slInit failed (result=%d); falling back to standard Vulkan present\n", res);
		FreeLibrary(g_sl.dll);
		g_sl.dll = nullptr;
		return false;
	}

	g_sl.req_inst_exts.clear();
	g_sl.req_dev_exts.clear();
	for (uint32_t feat: {kFeatureDlssG, kFeatureReflex}) {
		SlFeatureRequirements req {};
		if (g_sl.slGetFeatureRequirements(feat, &req) == 0) {
			for (uint32_t i = 0; i < req.vkNumInstanceExtensions && req.vkInstanceExtensions != nullptr; ++i) {
				if (req.vkInstanceExtensions[i] != nullptr) g_sl.req_inst_exts.emplace_back(req.vkInstanceExtensions[i]);
			}
			for (uint32_t i = 0; i < req.vkNumDeviceExtensions && req.vkDeviceExtensions != nullptr; ++i) {
				if (req.vkDeviceExtensions[i] != nullptr) g_sl.req_dev_exts.emplace_back(req.vkDeviceExtensions[i]);
			}
		}
	}

	g_sl.initialized = true;
	g_sl.target_mult = TargetMultiplier();
	get_instance_proc_addr = sl_vk_get_inst;
	std::fprintf(stderr, "DLSS_FG: Streamline v2.14.16 initialized from '%s' (target=%ux, inst_exts=%zu, dev_exts=%zu)\n",
	             g_sl.resolved_dir.c_str(), g_sl.target_mult, g_sl.req_inst_exts.size(), g_sl.req_dev_exts.size());
	return true;
#endif
}

void AppendInstanceExtensions(std::vector<const char*>& required,
                              const std::vector<vk::ExtensionProperties>& available) {
	if (!g_sl.initialized) return;
	for (const auto& ext: g_sl.req_inst_exts) {
		if (!HasExt(required, ext.c_str()) && IsExtAvailable(available, ext.c_str())) {
			required.push_back(ext.c_str());
		}
	}
}

void AppendDeviceExtensions(std::vector<const char*>& required,
                            const std::vector<vk::ExtensionProperties>& available) {
	if (!g_sl.initialized) return;
	for (const auto& ext: g_sl.req_dev_exts) {
		if (!HasExt(required, ext.c_str()) && IsExtAvailable(available, ext.c_str())) {
			required.push_back(ext.c_str());
		}
	}
}

bool OnDeviceCreated(GraphicContext& ctx) {
	if (!g_sl.initialized || ctx.physical_device == nullptr || ctx.device == nullptr) return false;

	SlAdapterInfo adapter {};
	adapter.vkPhysicalDevice = static_cast<VkPhysicalDevice>(ctx.physical_device);
	const int32_t sup = g_sl.slIsFeatureSupported(kFeatureDlssG, &adapter);
	if (sup != 0) {
		std::fprintf(stderr, "DLSS_FG: kFeatureDLSS_G not supported on '%s' (sl::Result=%d; check RTX 40/50 + HAGS ON)\n",
		             ctx.physical_device_properties.deviceName.data(), sup);
		return false;
	}

	void* fn_set = nullptr;
	void* fn_get = nullptr;
	void* fn_rfx = nullptr;
	if (g_sl.slGetFeatureFunction(kFeatureDlssG, "slDLSSGSetOptions", &fn_set) != 0 ||
	    g_sl.slGetFeatureFunction(kFeatureDlssG, "slDLSSGGetState", &fn_get) != 0 || fn_set == nullptr ||
	    fn_get == nullptr) {
		std::fprintf(stderr, "DLSS_FG: failed to resolve slDLSSGSetOptions / slDLSSGGetState\n");
		return false;
	}
	g_sl.slDLSSGSetOptions = reinterpret_cast<PfnSlDlssgSetOptions>(fn_set);
	g_sl.slDLSSGGetState   = reinterpret_cast<PfnSlDlssgGetState>(fn_get);
	void* fn_pcl = nullptr;
	if (g_sl.slGetFeatureFunction(kFeaturePcl, "slPCLSetMarker", &fn_pcl) == 0 && fn_pcl != nullptr) {
		g_sl.slPCLSetMarker = reinterpret_cast<PfnSlPclSetMarker>(fn_pcl);
	}
	if (g_sl.slGetFeatureFunction(kFeatureReflex, "slReflexSetOptions", &fn_rfx) == 0 && fn_rfx != nullptr) {
		g_sl.slReflexSetOptions = reinterpret_cast<PfnSlReflexSetOptions>(fn_rfx);
		SlReflexOptions ropt {};
		ropt.mode = kReflexLowLatencyBoost;
		(void)g_sl.slReflexSetOptions(&ropt);
	}

	g_sl.max_gen     = 5u;
	g_sl.target_mult = std::clamp(g_sl.target_mult, 2u, 4u);
	g_sl.gfx_ctx     = &ctx;
	g_sl.active      = true;
	std::fprintf(stderr, "DLSS_FG: active on '%s' (target=%ux, gen=%u)\n",
	             ctx.physical_device_properties.deviceName.data(), g_sl.target_mult, g_sl.target_mult - 1u);
	return true;
}

bool IsDepthVkFormat(vk::Format f) {
	return f == vk::Format::eD16Unorm || f == vk::Format::eD32Sfloat ||
	       f == vk::Format::eD16UnormS8Uint || f == vk::Format::eD24UnormS8Uint || f == vk::Format::eD32SfloatS8Uint;
}

void DestroySnapImage(State::SnapImage& s) {
	if (g_sl.gfx_ctx == nullptr) return;
	if (s.img.image != nullptr) {
		std::scoped_lock lock(g_sl.inputs_mutex);
		if (g_sl.last_depth.image == s.img.image) { g_sl.last_depth = {}; g_sl.fsr3_fresh = false; }
		if (g_sl.last_mvec.image == s.img.image) { g_sl.last_mvec = {}; g_sl.fsr3_fresh = false; }
		if (g_sl.last_fsr3_hudless.image == s.img.image) { g_sl.last_fsr3_hudless = {}; }
	}
	if ((s.view != nullptr || s.img.image != nullptr) && g_sl.gfx_ctx->device != nullptr) {
		g_sl.gfx_ctx->queue_mutex.Lock();
		(void)g_sl.gfx_ctx->device.waitIdle();
		g_sl.gfx_ctx->queue_mutex.Unlock();
	}
	if (s.view != nullptr && g_sl.gfx_ctx->device != nullptr) {
		g_sl.gfx_ctx->device.destroyImageView(s.view, nullptr);
		s.view = nullptr;
	}
	if (s.img.image != nullptr) g_sl.gfx_ctx->DestroyImageNow(s.img);
	s.width = 0; s.height = 0; s.format = vk::Format::eUndefined; s.initialized = false;
}

bool EnsureSnapImage(State::SnapImage& s, uint32_t w, uint32_t h, vk::Format fmt) {
	if (g_sl.gfx_ctx == nullptr || g_sl.gfx_ctx->device == nullptr || w == 0 || h == 0 || fmt == vk::Format::eUndefined) return false;
	if (s.img.image != nullptr && s.view != nullptr && s.width == w && s.height == h && s.format == fmt) return true;
	DestroySnapImage(s);
	vk::ImageCreateInfo info {};
	info.imageType = vk::ImageType::e2D; info.format = fmt; info.extent = vk::Extent3D {w, h, 1u};
	info.mipLevels = 1u; info.arrayLayers = 1u; info.samples = vk::SampleCountFlagBits::e1;
	info.tiling = vk::ImageTiling::eOptimal;
	info.usage = vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled;
	info.sharingMode = vk::SharingMode::eExclusive; info.initialLayout = vk::ImageLayout::eUndefined;
	if (!g_sl.gfx_ctx->CreateImage(info, s.img)) return false;
	vk::ImageViewCreateInfo vi {};
	vi.image = s.img.image; vi.viewType = vk::ImageViewType::e2D; vi.format = fmt;
	vi.subresourceRange = {IsDepthVkFormat(fmt) ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor, 0u, 1u, 0u, 1u};
	if (g_sl.gfx_ctx->device.createImageView(&vi, nullptr, &s.view) != vk::Result::eSuccess) { DestroySnapImage(s); return false; }
	s.width = w; s.height = h; s.format = fmt; s.initialized = false;
	return true;
}

SceneAttachment SnapshotToPrivate(vk::CommandBuffer cmd, const SceneAttachment& src, State::SnapImage& dst) {
	if (cmd == nullptr || src.image == nullptr || src.width == 0 || src.height == 0) return src;
	if (!EnsureSnapImage(dst, src.width, src.height, src.format)) return src;
	const auto aspect  = IsDepthVkFormat(src.format) ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor;
	const auto src_lay = (src.layout != vk::ImageLayout::eUndefined) ? src.layout : vk::ImageLayout::eGeneral;
	auto make_barrier = [&](vk::Image img, vk::AccessFlags src_a, vk::AccessFlags dst_a, vk::ImageLayout old_l, vk::ImageLayout new_l) {
		vk::ImageMemoryBarrier b {};
		b.srcAccessMask = src_a; b.dstAccessMask = dst_a; b.oldLayout = old_l; b.newLayout = new_l;
		b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		b.image = img; b.subresourceRange = {aspect, 0u, 1u, 0u, 1u};
		return b;
	};
	vk::ImageMemoryBarrier pre[2] {
	    make_barrier(src.image, vk::AccessFlagBits::eMemoryWrite | vk::AccessFlagBits::eShaderRead, vk::AccessFlagBits::eTransferRead, src_lay, vk::ImageLayout::eTransferSrcOptimal),
	    make_barrier(dst.img.image, dst.initialized ? vk::AccessFlagBits::eShaderRead : vk::AccessFlags {}, vk::AccessFlagBits::eTransferWrite,
	                 dst.initialized ? vk::ImageLayout::eShaderReadOnlyOptimal : vk::ImageLayout::eUndefined, vk::ImageLayout::eTransferDstOptimal)};
	cmd.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands, vk::PipelineStageFlagBits::eTransfer, {}, 0, nullptr, 0, nullptr, 2, pre);

	vk::ImageCopy region {{aspect, 0u, 0u, 1u}, {0, 0, 0}, {aspect, 0u, 0u, 1u}, {0, 0, 0}, {src.width, src.height, 1u}};
	cmd.copyImage(src.image, vk::ImageLayout::eTransferSrcOptimal, dst.img.image, vk::ImageLayout::eTransferDstOptimal, 1, &region);

	vk::ImageMemoryBarrier post[2] {
	    make_barrier(src.image, vk::AccessFlagBits::eTransferRead, vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite, vk::ImageLayout::eTransferSrcOptimal, src_lay),
	    make_barrier(dst.img.image, vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eMemoryRead, vk::ImageLayout::eTransferDstOptimal, vk::ImageLayout::eShaderReadOnlyOptimal)};
	cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eAllCommands, {}, 0, nullptr, 0, nullptr, 2, post);
	dst.initialized = true;

	return {dst.img.image, dst.view, dst.format, vk::ImageLayout::eShaderReadOnlyOptimal,
	        vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled, dst.width, dst.height};
}

void NoteFsr3PrepareInputs(vk::CommandBuffer cmd, const SceneAttachment& depth, const SceneAttachment& mvec, const Fsr3Constants& cb) {
	if (!g_sl.active) return;
	const uint32_t  slot   = g_sl.snap_cursor++ % State::kSnapSlots;
	SceneAttachment snap_d = SnapshotToPrivate(cmd, depth, g_sl.snap_depth[slot]);
	SceneAttachment snap_m = SnapshotToPrivate(cmd, mvec, g_sl.snap_mvec[slot]);
	std::scoped_lock lock(g_sl.inputs_mutex);
	if (snap_d.image != nullptr && snap_d.view != nullptr) g_sl.last_depth = snap_d;
	if (snap_m.image != nullptr && snap_m.view != nullptr) g_sl.last_mvec = snap_m;
	if (cb.valid) g_sl.last_fsr3 = cb;
	g_sl.fsr3_fresh = true;
}

void NoteFsr3HudlessColor(vk::CommandBuffer cmd, const SceneAttachment& hudless) {
	if (!g_sl.active || hudless.image == nullptr || hudless.view == nullptr) return;
	const uint32_t  slot   = g_sl.snap_hudless_cursor++ % State::kSnapSlots;
	SceneAttachment snap_h = SnapshotToPrivate(cmd, hudless, g_sl.snap_hudless[slot]);
	std::scoped_lock lock(g_sl.inputs_mutex);
	if (snap_h.image != nullptr && snap_h.view != nullptr) g_sl.last_fsr3_hudless = snap_h;
}

void NoteDepthAttachment(const SceneAttachment& depth) {
	if (!g_sl.active || depth.image == nullptr || depth.view == nullptr) return;
	std::scoped_lock lock(g_sl.inputs_mutex);
	g_sl.last_depth = depth;
}

void NoteMotionVectors(const SceneAttachment& mvec) {
	if (!g_sl.active || mvec.image == nullptr || mvec.view == nullptr) return;
	std::scoped_lock lock(g_sl.inputs_mutex);
	g_sl.last_mvec = mvec;
}

void TagFrameForPresent(vk::CommandBuffer cmd, const SceneAttachment& hudless_color, vk::Extent2D swapchain_extent) {
	if (!g_sl.active || g_sl.slGetNewFrameToken == nullptr || g_sl.slDLSSGSetOptions == nullptr) return;

	const uint32_t fidx  = ++g_sl.frame_index;
	void*          token = nullptr;
	if (g_sl.slGetNewFrameToken(&token, &fidx) != 0 || token == nullptr) return;
	g_sl.last_token = token;
	if (g_sl.slPCLSetMarker != nullptr) {
		(void)g_sl.slPCLSetMarker(0u, token);
		(void)g_sl.slPCLSetMarker(1u, token);
		(void)g_sl.slPCLSetMarker(2u, token);
		(void)g_sl.slPCLSetMarker(3u, token);
		(void)g_sl.slPCLSetMarker(4u, token);
	}

	SceneAttachment depth {};
	SceneAttachment mvec {};
	SceneAttachment fsr3_hudless {};
	Fsr3Constants   cb {};
	bool            fsr3_fresh = false;
	{
		std::scoped_lock lock(g_sl.inputs_mutex);
		depth        = g_sl.last_depth;
		mvec         = g_sl.last_mvec;
		fsr3_hudless = g_sl.last_fsr3_hudless;
		cb           = g_sl.last_fsr3;
		fsr3_fresh   = g_sl.fsr3_fresh;
		g_sl.fsr3_fresh = false;
	}
	static const bool hudless_enabled = []() {
		const char* v = std::getenv("KYTY_DLSS_HUDLESS");
		return v == nullptr || v[0] != '0';
	}();
	const bool hudless_matches = hudless_enabled && fsr3_hudless.image != nullptr && fsr3_hudless.view != nullptr &&
	                             fsr3_hudless.width == swapchain_extent.width &&
	                             fsr3_hudless.height == swapchain_extent.height;
	const SceneAttachment& chosen_hudless = hudless_matches ? fsr3_hudless : hudless_color;
	SlViewportHandle vp {};
	SlConstants      consts {};
	if (swapchain_extent.height > 0) {
		consts.cameraAspectRatio = static_cast<float>(swapchain_extent.width) / static_cast<float>(swapchain_extent.height);
	}
	if (cb.valid) {
		consts.jitterOffset[0] = cb.jitter[0];
		consts.jitterOffset[1] = cb.jitter[1];
		float mv_sx = cb.mvec_scale[0];
		float mv_sy = cb.mvec_scale[1];
		// AMD FSR3 fMotionVectorScale is in render-pixel space; NVIDIA Streamline expects UV space [-1, 1].
		if (cb.render_w > 0u && std::fabs(mv_sx) > 2.0f) mv_sx /= static_cast<float>(cb.render_w);
		if (cb.render_h > 0u && std::fabs(mv_sy) > 2.0f) mv_sy /= static_cast<float>(cb.render_h);
		consts.mvecScale[0]    = mv_sx;
		consts.mvecScale[1]    = mv_sy;
		if (cb.tan_half_fov > 0.05f && cb.tan_half_fov < 5.0f) consts.cameraFOV = 2.0f * std::atan(cb.tan_half_fov);
		if (cb.upscale_h > 0) consts.cameraAspectRatio = static_cast<float>(cb.upscale_w) / static_cast<float>(cb.upscale_h);
		const bool inv_z = (cb.device_to_view_depth[0] <= 0.0f || cb.device_to_view_depth[2] < 0.0f);
		consts.depthInverted = inv_z ? kSlTrue : kSlFalse;
		consts.motionVectorsJittered = (std::fabs(cb.mvec_jitter_cancel[0]) > 1e-6f || std::fabs(cb.mvec_jitter_cancel[1]) > 1e-6f) ? kSlTrue : kSlFalse;
		const float d0 = cb.device_to_view_depth[0], d1 = cb.device_to_view_depth[1], d2 = cb.device_to_view_depth[2];
		if (std::fabs(d2) > 1e-6f) {
			const float z1 = std::fabs(d0 + d1) > 1e-7f ? std::fabs(d2 / (d0 + d1)) : 0.1f;
			const float z0 = std::fabs(d1) > 1e-7f ? std::fabs(d2 / d1) : 10000.0f;
			consts.cameraNear = std::clamp(inv_z ? z1 : z0, 0.01f, 1000.0f);
			consts.cameraFar  = std::clamp(inv_z ? z0 : z1, consts.cameraNear + 1.0f, 100000.0f);
		}
	}
	consts.reset = (fidx == 1u) ? kSlTrue : kSlFalse;
	(void)g_sl.slSetConstants(&consts, token, &vp);

	std::array<SlResource, 4>    resources {};
	std::array<SlResourceTag, 4> tags {};
	uint32_t                     tag_count = 0;
	auto add_tag = [&](const SceneAttachment& att, uint32_t buf_type) {
		if (att.image == nullptr || att.view == nullptr || att.width == 0 || att.height == 0) return;
		auto& r        = resources[tag_count];
		r.type         = kResTex2d;
		r.native       = static_cast<VkImage>(att.image);
		r.view         = static_cast<VkImageView>(att.view);
		r.state        = static_cast<uint32_t>(att.layout);
		r.width        = att.width;
		r.height       = att.height;
		r.nativeFormat = static_cast<uint32_t>(att.format);
		r.mipLevels    = 1;
		r.arrayLayers  = 1;
		r.usage        = static_cast<uint32_t>(att.usage);
		auto& t        = tags[tag_count];
		t.resource     = &r;
		t.type         = buf_type;
		t.lifecycle    = kLifeValidPresent;
		t.extent       = {0, 0, att.width, att.height};
		++tag_count;
	};
	const bool has_distinct_hudless = (chosen_hudless.image != nullptr && chosen_hudless.image != hudless_color.image);
	add_tag(hudless_color, kBufBackbuffer);
	if (has_distinct_hudless) add_tag(chosen_hudless, kBufHudlessColor);
	add_tag(depth, kBufDepth);
	add_tag(mvec, kBufMotionVectors);
	if (!g_sl.logged_inputs && (depth.image != nullptr || mvec.image != nullptr)) {
		g_sl.logged_inputs = true;
		std::fprintf(stderr, "DLSS_FG inputs: depth=%ux%u(fmt=%u) mvec=%ux%u(fmt=%u) hudless=%ux%u(fmt=%u,distinct=%d,fsr3=%ux%u) mv_raw=(%.2f,%.2f) mv_uv=(%.4f,%.4f) render=%ux%u pcl=%d\n",
		             depth.width, depth.height, static_cast<uint32_t>(depth.format),
		             mvec.width, mvec.height, static_cast<uint32_t>(mvec.format),
		             chosen_hudless.width, chosen_hudless.height, static_cast<uint32_t>(chosen_hudless.format), has_distinct_hudless ? 1 : 0, fsr3_hudless.width, fsr3_hudless.height,
		             cb.mvec_scale[0], cb.mvec_scale[1], consts.mvecScale[0], consts.mvecScale[1], cb.render_w, cb.render_h, g_sl.slPCLSetMarker != nullptr ? 1 : 0);
	}
	if (tag_count > 0) {
		(void)g_sl.slSetTagForFrame(token, &vp, tags.data(), tag_count, nullptr);
	}

	if (fsr3_fresh) {
		g_sl.fsr3_stale_frames = 0u;
		g_sl.fg_ever_ready     = true;
	} else if (g_sl.fg_ever_ready) {
		++g_sl.fsr3_stale_frames;
	}
	SlDlssgOptions opts {};
	const bool fg_ready      = (swapchain_extent.width > 0u && swapchain_extent.height > 0u &&
	                            depth.image != nullptr && mvec.image != nullptr &&
	                            g_sl.fg_ever_ready && g_sl.fsr3_stale_frames <= 30u);
	opts.mode                = fg_ready ? kDlssgOn : kDlssgOff;
	opts.numFramesToGenerate = std::clamp(g_sl.target_mult - 1u, 1u, g_sl.max_gen);
	opts.colorWidth          = swapchain_extent.width;
	opts.colorHeight         = swapchain_extent.height;
	if (depth.width > 0 && depth.height > 0) {
		opts.mvecDepthWidth    = depth.width;
		opts.mvecDepthHeight   = depth.height;
		opts.depthBufferFormat = static_cast<uint32_t>(depth.format);
	}
	if (mvec.format != vk::Format::eUndefined) {
		opts.mvecBufferFormat = static_cast<uint32_t>(mvec.format);
	}
	if (hudless_color.format != vk::Format::eUndefined) {
		opts.colorBufferFormat   = static_cast<uint32_t>(hudless_color.format);
		opts.hudLessBufferFormat = has_distinct_hudless ? static_cast<uint32_t>(chosen_hudless.format) : 0u;
	}
	if (!g_sl.opts_applied || std::memcmp(&g_sl.last_opts, &opts, sizeof(opts)) != 0) {
		g_sl.last_opts    = opts;
		g_sl.opts_applied = true;
		(void)g_sl.slDLSSGSetOptions(&vp, &opts);
	}
}

void OnAfterPresent() {
	if (!g_sl.active || g_sl.slDLSSGGetState == nullptr) return;
	SlViewportHandle vp {};
	SlDlssgOptions   opts = g_sl.opts_applied ? g_sl.last_opts : SlDlssgOptions {};
	if (!g_sl.opts_applied) {
		opts.mode                = kDlssgOn;
		opts.numFramesToGenerate = std::clamp(g_sl.target_mult - 1u, 1u, g_sl.max_gen);
	}
	if (g_sl.slPCLSetMarker != nullptr && g_sl.last_token != nullptr) {
		(void)g_sl.slPCLSetMarker(5u, g_sl.last_token);
	}
	SlDlssgState st {};
	if (g_sl.slDLSSGGetState(&vp, &st, &opts) == 0) {
		if (!g_sl.queried_max_gen && st.numFramesToGenerateMax > 0u) {
			g_sl.queried_max_gen = true;
			g_sl.max_gen         = st.numFramesToGenerateMax;
			g_sl.target_mult     = std::clamp(g_sl.target_mult, 2u, g_sl.max_gen + 1u);
		}
		const uint32_t pres = std::max(1u, st.numFramesActuallyPresented);
		g_sl.total_presented += pres;
		const auto now = std::chrono::steady_clock::now();
		if (g_sl.fps_win_start == std::chrono::steady_clock::time_point {}) {
			g_sl.fps_win_start     = now;
			g_sl.fps_win_presented = g_sl.total_presented;
		} else {
			const double sec = std::chrono::duration<double>(now - g_sl.fps_win_start).count();
			if (sec >= 0.5) {
				const double fps = static_cast<double>(g_sl.total_presented - g_sl.fps_win_presented) / sec;
				g_sl.fps_win_start     = now;
				g_sl.fps_win_presented = g_sl.total_presented;
				std::scoped_lock lock(g_sl.inputs_mutex);
				g_sl.measured_fg_fps = fps;
			}
		}
		{
			std::scoped_lock lock(g_sl.inputs_mutex);
			g_sl.presented_last = pres;
			g_sl.dlssg_status   = st.status;
		}
		if ((g_sl.frame_index % 120u) == 0u) {
			if (!Common::EnvRead::ZeroDebug()) std::fprintf(stderr, "DLSS_FG status: app_frames=%u presented_last=%u total_presented=%llu mult=%ux status=%u\n",
			             g_sl.frame_index, pres,
			             static_cast<unsigned long long>(g_sl.total_presented), g_sl.target_mult, st.status);
		}
	}
}

void ShutdownBeforeSwapchain() {
	if (g_sl.active && g_sl.frame_index > 0u && g_sl.slDLSSGSetOptions != nullptr) {
		SlViewportHandle vp {};
		SlDlssgOptions   off {};
		off.mode = kDlssgOff;
		(void)g_sl.slDLSSGSetOptions(&vp, &off);
	}
	if (g_sl.gfx_ctx != nullptr && g_sl.gfx_ctx->device != nullptr) {
		g_sl.gfx_ctx->queue_mutex.Lock();
		(void)g_sl.gfx_ctx->device.waitIdle();
		g_sl.gfx_ctx->queue_mutex.Unlock();
		for (auto& snap: g_sl.snap_depth) {
			if (snap.view != nullptr) { g_sl.gfx_ctx->device.destroyImageView(snap.view, nullptr); snap.view = nullptr; }
			if (snap.img.image != nullptr) g_sl.gfx_ctx->DestroyImageNow(snap.img);
		}
		for (auto& snap: g_sl.snap_mvec) {
			if (snap.view != nullptr) { g_sl.gfx_ctx->device.destroyImageView(snap.view, nullptr); snap.view = nullptr; }
			if (snap.img.image != nullptr) g_sl.gfx_ctx->DestroyImageNow(snap.img);
		}
		for (auto& snap: g_sl.snap_hudless) {
			if (snap.view != nullptr) { g_sl.gfx_ctx->device.destroyImageView(snap.view, nullptr); snap.view = nullptr; }
			if (snap.img.image != nullptr) g_sl.gfx_ctx->DestroyImageNow(snap.img);
		}
	}
	g_sl.active = false;
}

void ShutdownAfterDevice() {
	if (g_sl.initialized && g_sl.slShutdown != nullptr) {
		(void)g_sl.slShutdown();
	}
	g_sl.initialized = false;
}

int RunSelfCheck() {
#if !defined(_WIN32)
	std::printf("DLSS_CHECK: Windows only\n");
	return 1;
#else
	PFN_vkGetInstanceProcAddr gipa = nullptr;
	if (!InitBeforeVulkan(gipa, true) || gipa == nullptr) {
		std::printf("DLSS_CHECK: FAILED (Streamline init failed; check stderr)\n");
		return 1;
	}
	VULKAN_HPP_DEFAULT_DISPATCHER.init(gipa);
	const auto avail_inst = vk::enumerateInstanceExtensionProperties().value;
	std::vector<const char*> inst_exts;
	AppendInstanceExtensions(inst_exts, avail_inst);
	vk::ApplicationInfo app {};
	app.pApplicationName   = "KytyDlssCheck";
	app.applicationVersion = 1;
	app.pEngineName        = "Kyty";
	app.engineVersion      = 1;
	app.apiVersion         = VK_API_VERSION_1_3;
	vk::InstanceCreateInfo ici {};
	ici.pApplicationInfo        = &app;
	ici.enabledExtensionCount   = static_cast<uint32_t>(inst_exts.size());
	ici.ppEnabledExtensionNames = inst_exts.data();
	vk::Instance inst {};
	if (vk::createInstance(&ici, nullptr, &inst) != vk::Result::eSuccess) {
		std::printf("DLSS_CHECK: FAILED (vkCreateInstance)\n");
		ShutdownAfterDevice();
		return 1;
	}
	VULKAN_HPP_DEFAULT_DISPATCHER.init(inst);
	const auto gpus = inst.enumeratePhysicalDevices().value;
	vk::PhysicalDevice picked {};
	for (auto g: gpus) {
		const auto props = g.getProperties();
		if (props.vendorID == 0x10DEu) { picked = g; break; }
	}
	if (picked == nullptr && !gpus.empty()) picked = gpus[0];
	if (picked == nullptr) {
		std::printf("DLSS_CHECK: FAILED (no Vulkan GPU)\n");
		inst.destroy();
		ShutdownAfterDevice();
		return 1;
	}
	const auto props     = picked.getProperties();
	const auto avail_dev = picked.enumerateDeviceExtensionProperties().value;
	std::vector<const char*> dev_exts;
	AppendDeviceExtensions(dev_exts, avail_dev);
	const float prio = 1.0f;
	vk::DeviceQueueCreateInfo qci {};
	qci.queueFamilyIndex = 0;
	qci.queueCount       = 1;
	qci.pQueuePriorities = &prio;
	vk::PhysicalDeviceVulkan12Features f12 {};
	f12.timelineSemaphore   = VK_TRUE;
	f12.bufferDeviceAddress = VK_TRUE;
	vk::PhysicalDeviceVulkan13Features f13 {};
	f13.synchronization2    = VK_TRUE;
	f13.dynamicRendering    = VK_TRUE;
	f12.pNext               = &f13;
	vk::DeviceCreateInfo dci {};
	dci.pNext                   = &f12;
	dci.queueCreateInfoCount    = 1;
	dci.pQueueCreateInfos       = &qci;
	dci.enabledExtensionCount   = static_cast<uint32_t>(dev_exts.size());
	dci.ppEnabledExtensionNames = dev_exts.data();
	vk::Device dev {};
	if (picked.createDevice(&dci, nullptr, &dev) != vk::Result::eSuccess) {
		std::printf("DLSS_CHECK: FAILED (vkCreateDevice on %s)\n", props.deviceName.data());
		inst.destroy();
		ShutdownAfterDevice();
		return 1;
	}
	VULKAN_HPP_DEFAULT_DISPATCHER.init(dev);
	GraphicContext ctx {};
	ctx.instance                   = inst;
	ctx.physical_device            = picked;
	ctx.device                     = dev;
	ctx.physical_device_properties = props;
	const bool ok = OnDeviceCreated(ctx);
	std::printf("DLSS_CHECK: %s | GPU='%s' | dir='%s' | mult=%ux | max_gen=%u\n",
	            ok ? "PASS" : "FAIL", props.deviceName.data(), g_sl.resolved_dir.c_str(),
	            g_sl.target_mult, g_sl.max_gen);
	std::fflush(stdout);
	ShutdownBeforeSwapchain();
	ShutdownAfterDevice();
	dev.destroy();
	inst.destroy();
	return ok ? 0 : 1;
#endif
}

} // namespace Libs::Graphics::StreamlineDlss
