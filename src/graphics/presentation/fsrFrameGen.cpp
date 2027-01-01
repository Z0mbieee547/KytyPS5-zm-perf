#include "graphics/presentation/fsrFrameGen.h"

#include "common/common.h"
#include "graphics/host_gpu/queueLockSite.h"
#include "graphics/host_gpu/renderer/commandRecorder.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>

#if KYTY_PLATFORM == KYTY_PLATFORM_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WINDOWS
#define _WINDOWS
#endif
#include <windows.h>
#ifdef MemoryBarrier
#undef MemoryBarrier
#endif

#include "api/include/ffx_api.h"
#include "api/include/ffx_api_loader.h"
#include "api/include/vk/ffx_api_vk.h"
#include "framegeneration/include/ffx_framegeneration.h"
#include "framegeneration/include/vk/ffx_api_framegeneration_vk.h"
#endif

namespace Libs::Graphics::FsrFrameGen {

#if KYTY_PLATFORM != KYTY_PLATFORM_WINDOWS

bool Requested() { return false; }
bool Active() { return false; }
OverlayStats GetOverlayStats() noexcept { return {}; }
bool CreateSwapchain(GraphicContext&, const vk::SwapchainCreateInfoKHR&, vk::SwapchainKHR*) { return false; }
void DestroySwapchain(GraphicContext&, vk::SwapchainKHR) {}
vk::Result GetSwapchainImages(vk::Device, vk::SwapchainKHR, uint32_t*, vk::Image*) { return vk::Result::eErrorFeatureNotPresent; }
vk::Result AcquireNextImage(vk::Device, vk::SwapchainKHR, uint64_t, vk::Semaphore, vk::Fence, uint32_t*) { return vk::Result::eErrorFeatureNotPresent; }
vk::Result QueuePresent(vk::Queue, const vk::PresentInfoKHR*) { return vk::Result::eErrorFeatureNotPresent; }
bool NoteFsr3PrepareInputs(vk::CommandBuffer, const StreamlineDlss::SceneAttachment&, const StreamlineDlss::SceneAttachment&, const StreamlineDlss::Fsr3Constants&) { return false; }
void NoteFsr3HudlessColor(const StreamlineDlss::SceneAttachment&) {}
void OnImageDestroyed(vk::Image) {}
void OnBeforePresent(vk::CommandBuffer, vk::Image, vk::Format, vk::Extent2D, bool) {}
void Shutdown() {}

#else

namespace {

struct State {
	bool                  tried_load     = false;
	bool                  dll_loaded     = false;
	std::atomic<bool>     active         {false};
	std::atomic<bool>     has_depth      {false};
	std::atomic<bool>     has_mvec       {false};
	std::atomic<bool>     interpolating  {false};
	std::atomic<uint32_t> presented_last {1u};
	std::atomic<double>   fg_fps         {0.0};
	char                  provider[32]   {};
	uint64_t              last_present_count = 0;
	std::chrono::steady_clock::time_point last_fps_tp {};
	HMODULE      loader_dll     = nullptr;
	ffxFunctions fn {};

	GraphicContext* gfx_ctx       = nullptr;
	ffxContext      swapchain_ctx = nullptr;
	ffxContext      fg_ctx        = nullptr;
	VkSwapchainKHR  swapchain     = VK_NULL_HANDLE;
	vk::Format      format        = vk::Format::eUndefined;
	vk::Extent2D    extent {};
	bool            hdr             = false;
	bool            async_supported = false;
	std::chrono::steady_clock::time_point last_prep_tp {};

	ffxQueryDescSwapchainReplacementFunctionsVK sw_fns {};

	std::mutex                         ctx_mu;
	std::mutex                         inputs_mu;
	StreamlineDlss::SceneAttachment    hudless {};
	uint64_t                           frame_id            = 0;
	bool                               prepared_this_frame = false;
	std::atomic<bool>                  prepare_ok          {true};
};

State g_fg;

std::filesystem::path ResolveFsrDir() {
	if (const char* env_dir = std::getenv("KYTY_FSR_DIR"); env_dir != nullptr && env_dir[0] != '\0') {
		std::filesystem::path p(env_dir);
		if (std::filesystem::exists(p / "amd_fidelityfx_loader_vk.dll")) return p;
	}
	wchar_t exe_buf[MAX_PATH] {};
	if (GetModuleFileNameW(nullptr, exe_buf, MAX_PATH) > 0) {
		const auto exe_dir = std::filesystem::path(exe_buf).parent_path();
		if (std::filesystem::exists(exe_dir / "fsr" / "amd_fidelityfx_loader_vk.dll")) return exe_dir / "fsr";
		if (std::filesystem::exists(exe_dir / "amd_fidelityfx_loader_vk.dll")) return exe_dir;
	}
	const auto cwd = std::filesystem::current_path();
	if (std::filesystem::exists(cwd / "fsr" / "amd_fidelityfx_loader_vk.dll")) return cwd / "fsr";
	return {};
}

bool EnsureLoaded() {
	if (g_fg.tried_load) return g_fg.dll_loaded;
	g_fg.tried_load = true;

	const auto dir = ResolveFsrDir();
	if (dir.empty() || !std::filesystem::exists(dir / "amd_fidelityfx_framegeneration_vk.dll")) {
		std::fprintf(stderr, "FSR_FG: missing amd_fidelityfx_loader_vk.dll / amd_fidelityfx_framegeneration_vk.dll in fsr\\ (run Get-AMD-FSR.cmd); falling back to standard Vulkan\n");
		return false;
	}

	const auto loader_path = (dir / "amd_fidelityfx_loader_vk.dll").wstring();
	g_fg.loader_dll = LoadLibraryExW(loader_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
	if (g_fg.loader_dll == nullptr) {
		std::fprintf(stderr, "FSR_FG: LoadLibraryExW failed (err=%lu)\n", static_cast<unsigned long>(GetLastError()));
		return false;
	}
	ffxLoadFunctions(&g_fg.fn, g_fg.loader_dll);
	if (g_fg.fn.CreateContext == nullptr || g_fg.fn.DestroyContext == nullptr ||
	    g_fg.fn.Configure == nullptr || g_fg.fn.Query == nullptr || g_fg.fn.Dispatch == nullptr) {
		std::fprintf(stderr, "FSR_FG: amd_fidelityfx_loader_vk.dll missing required exports\n");
		FreeLibrary(g_fg.loader_dll);
		g_fg.loader_dll = nullptr;
		return false;
	}
	g_fg.dll_loaded = true;
	std::fprintf(stderr, "FSR_FG: loaded AMD FidelityFX Vulkan SDK from '%s'\n", dir.string().c_str());
	return true;
}

VkResult FfxLockedQueueSubmit(uint32_t submit_count, const VkSubmitInfo* submits, VkFence fence) {
	if (g_fg.gfx_ctx == nullptr) return VK_ERROR_DEVICE_LOST;
	QueueLockGuard lock(g_fg.gfx_ctx->queue_mutex, "fsrFrameGen");
	return VULKAN_HPP_DEFAULT_DISPATCHER.vkQueueSubmit(static_cast<VkQueue>(g_fg.gfx_ctx->queue), submit_count, submits, fence);
}

uint32_t FfxStateForLayout(vk::ImageLayout layout) noexcept {
	switch (layout) {
		case vk::ImageLayout::eShaderReadOnlyOptimal:
		case vk::ImageLayout::eDepthStencilReadOnlyOptimal:
			return FFX_API_RESOURCE_STATE_COMPUTE_READ;
		case vk::ImageLayout::eTransferSrcOptimal:
			return FFX_API_RESOURCE_STATE_COPY_SRC;
		case vk::ImageLayout::eTransferDstOptimal:
			return FFX_API_RESOURCE_STATE_COPY_DEST;
		case vk::ImageLayout::eColorAttachmentOptimal:
			return FFX_API_RESOURCE_STATE_RENDER_TARGET;
		case vk::ImageLayout::eDepthStencilAttachmentOptimal:
			return FFX_API_RESOURCE_STATE_DEPTH_ATTACHMENT;
		case vk::ImageLayout::ePresentSrcKHR:
			return FFX_API_RESOURCE_STATE_PRESENT;
		default:
			return FFX_API_RESOURCE_STATE_COMMON;
	}
}

FfxApiResource MakeFfxImageResource(const StreamlineDlss::SceneAttachment& att, uint32_t state, uint32_t add_usage = 0) {
	if (att.image == nullptr || att.width == 0 || att.height == 0) return {};
	VkImageCreateInfo ici {};
	ici.sType       = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	ici.imageType   = VK_IMAGE_TYPE_2D;
	ici.format      = static_cast<VkFormat>(att.format);
	ici.extent      = {att.width, att.height, 1u};
	ici.mipLevels   = 1u;
	ici.arrayLayers = 1u;
	ici.samples     = VK_SAMPLE_COUNT_1_BIT;
	ici.usage       = static_cast<VkImageUsageFlags>(att.usage);
	const auto desc = ffxApiGetImageResourceDescriptionVK(static_cast<VkImage>(att.image), ici, add_usage);
	return ffxApiGetResourceVK(static_cast<void*>(static_cast<VkImage>(att.image)), desc, state);
}

ffxReturnCode_t FfxDispatchCallback(ffxDispatchDescFrameGeneration* params, void*) {
	if (!g_fg.active.load(std::memory_order_relaxed) || params == nullptr) return FFX_API_RETURN_ERROR;
	std::lock_guard<std::mutex> lk(g_fg.ctx_mu);
	if (!g_fg.active.load(std::memory_order_relaxed) || g_fg.fg_ctx == nullptr) return FFX_API_RETURN_ERROR;
	const auto rc = g_fg.fn.Dispatch(&g_fg.fg_ctx, &params->header);
	if (rc == FFX_API_RETURN_OK) {
		g_fg.interpolating.store(true, std::memory_order_relaxed);
		g_fg.presented_last.store(2u, std::memory_order_relaxed);
	}
	return rc;
}

struct FsrPreparePacket {
	VkCommandBuffer                 cmd;
	StreamlineDlss::SceneAttachment depth;
	StreamlineDlss::SceneAttachment mvec;
	StreamlineDlss::Fsr3Constants   cb;
	uint64_t                        fid;
	float                           frame_time_ms;
};

void RunFsrPrepare(const void* blob) {
	const auto* pkt = static_cast<const FsrPreparePacket*>(blob);
	if (pkt == nullptr || !g_fg.active.load(std::memory_order_relaxed)) return;
	std::lock_guard<std::mutex> lk(g_fg.ctx_mu);
	if (!g_fg.active.load(std::memory_order_relaxed) || g_fg.fg_ctx == nullptr) return;

	ffxDispatchDescFrameGenerationPrepareV2 prep {};
	prep.header.type             = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
	prep.frameID                 = pkt->fid;
	prep.commandList             = static_cast<void*>(pkt->cmd);
	prep.renderSize              = {pkt->cb.render_w > 0 ? pkt->cb.render_w : pkt->depth.width,
	                                pkt->cb.render_h > 0 ? pkt->cb.render_h : pkt->depth.height};
	prep.jitterOffset            = {pkt->cb.jitter[0], pkt->cb.jitter[1]};
	prep.motionVectorScale       = {pkt->cb.mvec_scale[0] != 0.0f ? pkt->cb.mvec_scale[0] : static_cast<float>(prep.renderSize.width),
	                                pkt->cb.mvec_scale[1] != 0.0f ? pkt->cb.mvec_scale[1] : static_cast<float>(prep.renderSize.height)};
	prep.frameTimeDelta          = pkt->frame_time_ms;
	prep.reset                   = false;
	float cam_near               = 0.1f;
	float cam_far                = 10000.0f;
	const float d0               = pkt->cb.device_to_view_depth[0];
	const float d1               = pkt->cb.device_to_view_depth[1];
	const float d2               = pkt->cb.device_to_view_depth[2];
	if (std::fabs(d2) > 1e-6f) {
		const bool  inv_z = (d0 <= 0.0f || d2 < 0.0f);
		const float z1    = std::fabs(d0 + d1) > 1e-7f ? std::fabs(d2 / (d0 + d1)) : 0.1f;
		const float z0    = std::fabs(d1) > 1e-7f ? std::fabs(d2 / d1) : 10000.0f;
		cam_near          = std::clamp(inv_z ? z1 : z0, 0.01f, 1000.0f);
		cam_far           = std::clamp(inv_z ? z0 : z1, cam_near + 1.0f, 100000.0f);
	}
	prep.cameraNear              = cam_near;
	prep.cameraFar               = cam_far;
	prep.cameraFovAngleVertical  = (pkt->cb.tan_half_fov > 0.01f && pkt->cb.tan_half_fov < 5.0f)
	                                   ? (2.0f * std::atan(pkt->cb.tan_half_fov))
	                                   : 1.0472f;
	prep.viewSpaceToMetersFactor = 1.0f;
	prep.depth                   = MakeFfxImageResource(pkt->depth, FfxStateForLayout(pkt->depth.layout));
	prep.motionVectors           = MakeFfxImageResource(pkt->mvec, FfxStateForLayout(pkt->mvec.layout));
	prep.cameraUp[1]             = 1.0f;
	prep.cameraRight[0]          = 1.0f;
	prep.cameraForward[2]        = 1.0f;

	const auto rc = g_fg.fn.Dispatch(&g_fg.fg_ctx, &prep.header);
	if (rc == FFX_API_RETURN_OK) {
		g_fg.prepare_ok.store(true, std::memory_order_relaxed);
	} else {
		g_fg.prepare_ok.store(false, std::memory_order_relaxed);
		static bool logged_err = false;
		if (!logged_err) {
			logged_err = true;
			std::fprintf(stderr, "FSR_FG: FrameGenerationPrepareV2 failed (rc=%u)\n", rc);
		}
	}
}

} // namespace

bool Requested() {
	if (StreamlineDlss::FgRequested()) return false;
	const char* v = std::getenv("KYTY_FSR_FG");
	return v != nullptr && v[0] == '1';
}

bool Active() { return g_fg.active.load(std::memory_order_relaxed); }

OverlayStats GetOverlayStats() noexcept {
	OverlayStats s {};
	s.active         = g_fg.active.load(std::memory_order_relaxed);
	s.interpolating  = g_fg.interpolating.load(std::memory_order_relaxed);
	s.has_depth      = g_fg.has_depth.load(std::memory_order_relaxed);
	s.has_mvec       = g_fg.has_mvec.load(std::memory_order_relaxed);
	s.presented_last = g_fg.presented_last.load(std::memory_order_relaxed);
	s.fg_fps         = g_fg.fg_fps.load(std::memory_order_relaxed);
	std::memcpy(s.provider, g_fg.provider, sizeof(s.provider));
	return s;
}
bool CreateSwapchain(GraphicContext& ctx, const vk::SwapchainCreateInfoKHR& create_info,
                     vk::SwapchainKHR* out_swapchain) {
	if (!Requested() || out_swapchain == nullptr) return false;
	if (!EnsureLoaded()) return false;

	g_fg.gfx_ctx = &ctx;
	g_fg.format  = create_info.imageFormat;
	g_fg.extent  = create_info.imageExtent;
	g_fg.hdr     = (create_info.imageFormat == vk::Format::eA2B10G10R10UnormPack32 ||
	                create_info.imageFormat == vk::Format::eR16G16B16A16Sfloat);

	auto make_qinfo = [&](vk::Queue q, uint32_t fam) -> VkQueueInfoFFXAPI {
		VkQueueInfoFFXAPI qi {};
		const bool is_game_q = (q == nullptr || q == ctx.queue);
		qi.queue       = static_cast<VkQueue>(is_game_q ? ctx.queue : q);
		qi.familyIndex = is_game_q ? ctx.queue_family : fam;
		qi.submitFunc  = is_game_q ? &FfxLockedQueueSubmit : nullptr;
		return qi;
	};

	VkSwapchainKHR vk_sw = VK_NULL_HANDLE;
	ffxCreateContextDescFrameGenerationSwapChainVersionVK sw_ver {};
	sw_ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_VK;
	sw_ver.version     = FFX_FRAMEGENERATION_SWAPCHAIN_VK_VERSION;

	ffxCreateContextDescFrameGenerationSwapChainVK sw_desc {};
	sw_desc.header.type       = FFX_API_CREATE_CONTEXT_DESC_TYPE_FGSWAPCHAIN_VK;
	sw_desc.header.pNext      = &sw_ver.header;
	sw_desc.physicalDevice    = static_cast<VkPhysicalDevice>(ctx.physical_device);
	sw_desc.device            = static_cast<VkDevice>(ctx.device);
	sw_desc.swapchain         = &vk_sw;
	sw_desc.allocator         = nullptr;
	sw_desc.createInfo        = static_cast<VkSwapchainCreateInfoKHR>(create_info);
	sw_desc.gameQueue         = make_qinfo(ctx.queue, ctx.queue_family);
	sw_desc.asyncComputeQueue = make_qinfo(ctx.fsr_async_queue, ctx.fsr_async_family);
	sw_desc.presentQueue      = make_qinfo(ctx.fsr_present_queue, ctx.fsr_present_family);
	sw_desc.imageAcquireQueue = make_qinfo(ctx.fsr_acquire_queue, ctx.fsr_acquire_family);

	const ffxReturnCode_t sw_rc = g_fg.fn.CreateContext(&g_fg.swapchain_ctx, &sw_desc.header, nullptr);
	if (sw_rc != FFX_API_RETURN_OK || vk_sw == VK_NULL_HANDLE) {
		std::fprintf(stderr, "FSR_FG: failed to create FrameGenerationSwapChainVK (rc=%u)\n", sw_rc);
		g_fg.swapchain_ctx = nullptr;
		return false;
	}

	g_fg.sw_fns             = {};
	g_fg.sw_fns.header.type = FFX_API_QUERY_DESC_TYPE_FGSWAPCHAIN_FUNCTIONS_VK;
	const ffxReturnCode_t q_rc = g_fg.fn.Query(&g_fg.swapchain_ctx, &g_fg.sw_fns.header);
	if (q_rc != FFX_API_RETURN_OK || g_fg.sw_fns.pOutGetSwapchainImagesKHR == nullptr ||
	    g_fg.sw_fns.pOutAcquireNextImageKHR == nullptr || g_fg.sw_fns.pOutQueuePresentKHR == nullptr) {
		std::fprintf(stderr, "FSR_FG: failed to query swapchain replacement functions (rc=%u)\n", q_rc);
		g_fg.fn.DestroyContext(&g_fg.swapchain_ctx, nullptr);
		g_fg.swapchain_ctx = nullptr;
		return false;
	}

	ffxCreateBackendVKDesc backend {};
	backend.header.type                    = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
	backend.deviceContext.vkDevice         = static_cast<VkDevice>(ctx.device);
	backend.deviceContext.vkPhysicalDevice = static_cast<VkPhysicalDevice>(ctx.physical_device);
	backend.deviceContext.vkDeviceProcAddr = VULKAN_HPP_DEFAULT_DISPATCHER.vkGetDeviceProcAddr;

	ffxCreateContextDescFrameGenerationVersion fg_ver {};
	fg_ver.header.type  = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
	fg_ver.header.pNext = &backend.header;
	fg_ver.version      = FFX_FRAMEGENERATION_VERSION;

	ffxCreateContextDescFrameGeneration fg_desc {};
	fg_desc.header.type      = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
	fg_desc.header.pNext     = &fg_ver.header;
	fg_desc.flags            = FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED |
	                           FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE |
	                           FFX_FRAMEGENERATION_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION;
	// Only enable async compute workloads when the async queue shares the graphics queue family;
	// renderer images use VK_SHARING_MODE_EXCLUSIVE without cross-family ownership transfers.
	g_fg.async_supported = (ctx.fsr_async_queue != nullptr && ctx.fsr_async_queue != ctx.queue &&
	                        ctx.fsr_async_family == ctx.queue_family);
	if (g_fg.async_supported) fg_desc.flags |= FFX_FRAMEGENERATION_ENABLE_ASYNC_WORKLOAD_SUPPORT;
	if (g_fg.hdr) fg_desc.flags |= FFX_FRAMEGENERATION_ENABLE_HIGH_DYNAMIC_RANGE;
	fg_desc.displaySize      = {create_info.imageExtent.width, create_info.imageExtent.height};
	fg_desc.maxRenderSize    = {create_info.imageExtent.width, create_info.imageExtent.height};
	fg_desc.backBufferFormat = ffxApiGetSurfaceFormatVK(static_cast<VkFormat>(create_info.imageFormat));

	const ffxReturnCode_t fg_rc = g_fg.fn.CreateContext(&g_fg.fg_ctx, &fg_desc.header, nullptr);
	if (fg_rc != FFX_API_RETURN_OK) {
		std::fprintf(stderr, "FSR_FG: failed to create FrameGeneration context (rc=%u)\n", fg_rc);
		void* sw_ctx_copy = g_fg.swapchain_ctx;
		g_fg.fn.DestroyContext(&g_fg.swapchain_ctx, nullptr);
		if (g_fg.sw_fns.pOutDestroySwapchainFFXAPI != nullptr) {
			g_fg.sw_fns.pOutDestroySwapchainFFXAPI(static_cast<VkDevice>(ctx.device), vk_sw, nullptr, sw_ctx_copy);
		}
		g_fg.swapchain_ctx = nullptr;
		g_fg.fg_ctx        = nullptr;
		return false;
	}

	g_fg.provider[0] = '\0';
	{
		ffxQueryGetProviderVersion pv {};
		pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
		if (g_fg.fn.Query(&g_fg.fg_ctx, &pv.header) == FFX_API_RETURN_OK && pv.versionName != nullptr) {
			std::snprintf(g_fg.provider, sizeof(g_fg.provider), "%s", pv.versionName);
		}
	}
	g_fg.swapchain          = vk_sw;
	g_fg.frame_id           = 0;
	g_fg.last_present_count = 0;
	g_fg.last_fps_tp        = std::chrono::steady_clock::now();
	g_fg.last_prep_tp       = {};
	g_fg.has_depth.store(false, std::memory_order_relaxed);
	g_fg.has_mvec.store(false, std::memory_order_relaxed);
	g_fg.interpolating.store(false, std::memory_order_relaxed);
	g_fg.presented_last.store(1u, std::memory_order_relaxed);
	g_fg.fg_fps.store(0.0, std::memory_order_relaxed);
	g_fg.prepare_ok.store(true, std::memory_order_relaxed);
	g_fg.active.store(true, std::memory_order_release);
	*out_swapchain = vk::SwapchainKHR(vk_sw);
	std::fprintf(stderr, "FSR_FG: active on '%s' (%ux%u, %s, async=%s, FSR %s)\n",
	             ctx.physical_device_properties.deviceName.data(),
	             create_info.imageExtent.width, create_info.imageExtent.height,
	             g_fg.hdr ? "HDR" : "SDR",
	             g_fg.async_supported ? "on" : "off",
	             g_fg.provider[0] != '\0' ? g_fg.provider : "unknown");
	return true;
}
void DestroySwapchain(GraphicContext& ctx, vk::SwapchainKHR swapchain) {
	if (!g_fg.active.load(std::memory_order_relaxed) && g_fg.swapchain_ctx == nullptr && g_fg.fg_ctx == nullptr) return;
	g_fg.active.store(false, std::memory_order_release);
	CommandRecorder::DrainBeforeDestroy();
	if (g_fg.swapchain_ctx != nullptr && g_fg.fn.Dispatch != nullptr) {
		ffxDispatchDescFrameGenerationSwapChainWaitForPresentsVK wait_desc {};
		wait_desc.header.type = FFX_API_DISPATCH_DESC_TYPE_FGSWAPCHAIN_WAIT_FOR_PRESENTS_VK;
		(void)g_fg.fn.Dispatch(&g_fg.swapchain_ctx, &wait_desc.header);
	}
	{
		std::lock_guard<std::mutex> lk(g_fg.ctx_mu);
		if (g_fg.fg_ctx != nullptr && g_fg.fn.DestroyContext != nullptr) {
			(void)g_fg.fn.DestroyContext(&g_fg.fg_ctx, nullptr);
			g_fg.fg_ctx = nullptr;
		}
	}
	void* sw_ctx_copy = g_fg.swapchain_ctx;
	if (g_fg.swapchain_ctx != nullptr && g_fg.fn.DestroyContext != nullptr) {
		(void)g_fg.fn.DestroyContext(&g_fg.swapchain_ctx, nullptr);
		g_fg.swapchain_ctx = nullptr;
	}
	const VkSwapchainKHR vk_sw = (swapchain != nullptr) ? static_cast<VkSwapchainKHR>(swapchain) : g_fg.swapchain;
	if (vk_sw != VK_NULL_HANDLE && g_fg.sw_fns.pOutDestroySwapchainFFXAPI != nullptr) {
		g_fg.sw_fns.pOutDestroySwapchainFFXAPI(static_cast<VkDevice>(ctx.device), vk_sw, nullptr, sw_ctx_copy);
	}
	g_fg.swapchain = VK_NULL_HANDLE;
	g_fg.sw_fns    = {};
}

vk::Result GetSwapchainImages(vk::Device device, vk::SwapchainKHR swapchain, uint32_t* count, vk::Image* images) {
	if (!g_fg.active.load(std::memory_order_relaxed) || g_fg.sw_fns.pOutGetSwapchainImagesKHR == nullptr) return vk::Result::eErrorFeatureNotPresent;
	return static_cast<vk::Result>(g_fg.sw_fns.pOutGetSwapchainImagesKHR(
	    static_cast<VkDevice>(device), static_cast<VkSwapchainKHR>(swapchain), count,
	    reinterpret_cast<VkImage*>(images)));
}

vk::Result AcquireNextImage(vk::Device device, vk::SwapchainKHR swapchain, uint64_t timeout,
                            vk::Semaphore semaphore, vk::Fence fence, uint32_t* image_index) {
	if (!g_fg.active.load(std::memory_order_relaxed) || g_fg.sw_fns.pOutAcquireNextImageKHR == nullptr) return vk::Result::eErrorFeatureNotPresent;
	return static_cast<vk::Result>(g_fg.sw_fns.pOutAcquireNextImageKHR(
	    static_cast<VkDevice>(device), static_cast<VkSwapchainKHR>(swapchain), timeout,
	    static_cast<VkSemaphore>(semaphore), static_cast<VkFence>(fence), image_index));
}

vk::Result QueuePresent(vk::Queue queue, const vk::PresentInfoKHR* present_info) {
	if (!g_fg.active.load(std::memory_order_relaxed) || g_fg.sw_fns.pOutQueuePresentKHR == nullptr) return vk::Result::eErrorFeatureNotPresent;
	const auto res = static_cast<vk::Result>(g_fg.sw_fns.pOutQueuePresentKHR(
	    static_cast<VkQueue>(queue), reinterpret_cast<const VkPresentInfoKHR*>(present_info)));
	if (g_fg.sw_fns.pOutGetLastPresentCountFFXAPI != nullptr && g_fg.swapchain != VK_NULL_HANDLE) {
		const auto now = std::chrono::steady_clock::now();
		const double dt = std::chrono::duration<double>(now - g_fg.last_fps_tp).count();
		if (dt >= 0.5) {
			const uint64_t pc = g_fg.sw_fns.pOutGetLastPresentCountFFXAPI(g_fg.swapchain);
			if (g_fg.last_present_count > 0 && pc >= g_fg.last_present_count) {
				g_fg.fg_fps.store(static_cast<double>(pc - g_fg.last_present_count) / dt, std::memory_order_relaxed);
			}
			g_fg.last_present_count = pc;
			g_fg.last_fps_tp        = now;
		}
	}
	return res;
}

bool NoteFsr3PrepareInputs(vk::CommandBuffer cmd, const StreamlineDlss::SceneAttachment& depth,
                           const StreamlineDlss::SceneAttachment& mvec, const StreamlineDlss::Fsr3Constants& cb) {
	if (!g_fg.active.load(std::memory_order_relaxed) || g_fg.fg_ctx == nullptr || cmd == nullptr) return false;
	if (depth.image == nullptr || mvec.image == nullptr || !cb.valid) return false;

	uint64_t fid           = 0;
	float    frame_time_ms = 16.667f;
	const auto now         = std::chrono::steady_clock::now();
	{
		std::lock_guard<std::mutex> lk(g_fg.inputs_mu);
		fid                      = g_fg.frame_id + 1u;
		g_fg.prepared_this_frame = true;
		if (cb.delta_time > 0.1f && cb.delta_time < 500.0f) {
			frame_time_ms = cb.delta_time;
		} else if (cb.delta_time > 0.0005f && cb.delta_time <= 0.1f) {
			frame_time_ms = cb.delta_time * 1000.0f;
		} else if (g_fg.last_prep_tp.time_since_epoch().count() != 0) {
			const float wall_ms = std::chrono::duration<float, std::milli>(now - g_fg.last_prep_tp).count();
			frame_time_ms       = std::clamp(wall_ms, 1.0f, 250.0f);
		}
		g_fg.last_prep_tp = now;
	}

	g_fg.has_depth.store(true, std::memory_order_relaxed);
	g_fg.has_mvec.store(true, std::memory_order_relaxed);

	constexpr vk::PipelineStageFlags kPrepStages =
	    vk::PipelineStageFlagBits::eComputeShader | vk::PipelineStageFlagBits::eFragmentShader |
	    vk::PipelineStageFlagBits::eColorAttachmentOutput | vk::PipelineStageFlagBits::eEarlyFragmentTests |
	    vk::PipelineStageFlagBits::eLateFragmentTests | vk::PipelineStageFlagBits::eTransfer;
	vk::MemoryBarrier pre_b {};
	pre_b.srcAccessMask = vk::AccessFlagBits::eMemoryWrite;
	pre_b.dstAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
	cmd.pipelineBarrier(kPrepStages, vk::PipelineStageFlagBits::eComputeShader | vk::PipelineStageFlagBits::eTransfer,
	                    {}, 1, &pre_b, 0, nullptr, 0, nullptr);

	FsrPreparePacket pkt {};
	pkt.cmd   = static_cast<VkCommandBuffer>(cmd);
	pkt.depth = depth;
	pkt.mvec  = mvec;
	pkt.cb    = cb;
	pkt.fid           = fid;
	pkt.frame_time_ms = frame_time_ms;

	if (void* out = CommandRecorder::ReserveCall(cmd, sizeof(FsrPreparePacket)); out != nullptr) {
		std::memcpy(out, &pkt, sizeof(FsrPreparePacket));
		CommandRecorder::CommitCall(&RunFsrPrepare);
	} else {
		RunFsrPrepare(&pkt);
	}

	vk::MemoryBarrier post_b {};
	post_b.srcAccessMask = vk::AccessFlagBits::eMemoryWrite;
	post_b.dstAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
	cmd.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader | vk::PipelineStageFlagBits::eTransfer, kPrepStages,
	                    {}, 1, &post_b, 0, nullptr, 0, nullptr);
	return true;
}

void NoteFsr3HudlessColor(const StreamlineDlss::SceneAttachment& hudless) {
	if (!g_fg.active.load(std::memory_order_relaxed)) return;
	std::lock_guard<std::mutex> lk(g_fg.inputs_mu);
	g_fg.hudless = hudless;
}

void OnImageDestroyed(vk::Image image) {
	if (image == nullptr || !g_fg.active.load(std::memory_order_relaxed)) return;
	std::lock_guard<std::mutex> lk(g_fg.inputs_mu);
	if (g_fg.hudless.image == image) g_fg.hudless = {};
}

void OnBeforePresent(vk::CommandBuffer, vk::Image, vk::Format, vk::Extent2D extent, bool) {
	if (!g_fg.active.load(std::memory_order_relaxed) || g_fg.swapchain == VK_NULL_HANDLE) return;

	uint64_t                        fid          = 0;
	bool                            prepared     = false;
	StreamlineDlss::SceneAttachment hudless_copy {};
	{
		std::lock_guard<std::mutex> lk(g_fg.inputs_mu);
		fid                      = ++g_fg.frame_id;
		prepared                 = g_fg.prepared_this_frame;
		g_fg.prepared_this_frame = false;
		hudless_copy             = g_fg.hudless;
		g_fg.hudless             = {};
	}
	const bool enable_fg = prepared && g_fg.prepare_ok.load(std::memory_order_relaxed);
	if (!enable_fg) {
		g_fg.interpolating.store(false, std::memory_order_relaxed);
		g_fg.presented_last.store(1u, std::memory_order_relaxed);
	}

	std::lock_guard<std::mutex> ctx_lk(g_fg.ctx_mu);
	if (!g_fg.active.load(std::memory_order_relaxed) || g_fg.fg_ctx == nullptr) return;

	ffxConfigureDescFrameGeneration cfg {};
	cfg.header.type             = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
	cfg.swapChain               = static_cast<void*>(g_fg.swapchain);
	cfg.frameGenerationCallback = &FfxDispatchCallback;
	cfg.frameGenerationEnabled  = enable_fg;
	cfg.allowAsyncWorkloads     = g_fg.async_supported;
	cfg.onlyPresentGenerated    = false;
	cfg.generationRect          = {0, 0, static_cast<int32_t>(extent.width), static_cast<int32_t>(extent.height)};
	cfg.frameID                 = fid;
	if (enable_fg && hudless_copy.image != nullptr &&
	    hudless_copy.width == extent.width && hudless_copy.height == extent.height &&
	    hudless_copy.format == g_fg.format) {
		cfg.HUDLessColor = MakeFfxImageResource(hudless_copy, FfxStateForLayout(hudless_copy.layout));
	}
	(void)g_fg.fn.Configure(&g_fg.fg_ctx, &cfg.header);
}

void Shutdown() {
	g_fg.active.store(false, std::memory_order_release);
	if (g_fg.loader_dll != nullptr) {
		FreeLibrary(g_fg.loader_dll);
		g_fg.loader_dll = nullptr;
	}
	g_fg.dll_loaded = false;
	g_fg.tried_load = false;
}

#endif

} // namespace Libs::Graphics::FsrFrameGen