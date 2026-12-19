#include "graphics/presentation/fsrFrameGen.h"

#include "common/common.h"
#include "graphics/host_gpu/queueLockSite.h"

#include <algorithm>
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
bool CreateSwapchain(GraphicContext&, const vk::SwapchainCreateInfoKHR&, vk::SwapchainKHR*) { return false; }
void DestroySwapchain(GraphicContext&, vk::SwapchainKHR) {}
vk::Result GetSwapchainImages(vk::Device, vk::SwapchainKHR, uint32_t*, vk::Image*) { return vk::Result::eErrorFeatureNotPresent; }
vk::Result AcquireNextImage(vk::Device, vk::SwapchainKHR, uint64_t, vk::Semaphore, vk::Fence, uint32_t*) { return vk::Result::eErrorFeatureNotPresent; }
vk::Result QueuePresent(vk::Queue, const vk::PresentInfoKHR*) { return vk::Result::eErrorFeatureNotPresent; }
void NoteFsr3PrepareInputs(vk::CommandBuffer, const StreamlineDlss::SceneAttachment&, const StreamlineDlss::SceneAttachment&, const StreamlineDlss::Fsr3Constants&) {}
void NoteFsr3HudlessColor(const StreamlineDlss::SceneAttachment&) {}
void OnBeforePresent(vk::CommandBuffer, vk::Image, vk::Format, vk::Extent2D, bool) {}
void Shutdown() {}

#else

namespace {

struct State {
	bool         tried_load     = false;
	bool         dll_loaded     = false;
	bool         active         = false;
	HMODULE      loader_dll     = nullptr;
	ffxFunctions fn {};

	GraphicContext* gfx_ctx       = nullptr;
	ffxContext      swapchain_ctx = nullptr;
	ffxContext      fg_ctx        = nullptr;
	VkSwapchainKHR  swapchain     = VK_NULL_HANDLE;
	vk::Format      format        = vk::Format::eUndefined;
	vk::Extent2D    extent {};
	bool            hdr           = false;

	ffxQueryDescSwapchainReplacementFunctionsVK sw_fns {};

	std::mutex                         inputs_mu;
	StreamlineDlss::SceneAttachment    hudless {};
	uint64_t                           frame_id            = 0;
	bool                               prepared_this_frame = false;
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
	if (!g_fg.active || g_fg.fg_ctx == nullptr || params == nullptr) return FFX_API_RETURN_ERROR;
	return g_fg.fn.Dispatch(&g_fg.fg_ctx, &params->header);
}

} // namespace

bool Requested() {
	if (StreamlineDlss::FgRequested()) return false;
	const char* v = std::getenv("KYTY_FSR_FG");
	return v != nullptr && v[0] == '1';
}

bool Active() { return g_fg.active; }
bool CreateSwapchain(GraphicContext& ctx, const vk::SwapchainCreateInfoKHR& create_info,
                     vk::SwapchainKHR* out_swapchain) {
	if (!Requested() || out_swapchain == nullptr) return false;
	if (!EnsureLoaded()) return false;

	g_fg.gfx_ctx = &ctx;
	g_fg.format  = create_info.imageFormat;
	g_fg.extent  = create_info.imageExtent;
	g_fg.hdr     = (create_info.imageFormat == vk::Format::eA2B10G10R10UnormPack32 ||
	                create_info.imageFormat == vk::Format::eR16G16B16A16Sfloat);

	VkQueueInfoFFXAPI qinfo {};
	qinfo.queue       = static_cast<VkQueue>(ctx.queue);
	qinfo.familyIndex = ctx.queue_family;
	qinfo.submitFunc  = &FfxLockedQueueSubmit;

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
	sw_desc.gameQueue         = qinfo;
	sw_desc.asyncComputeQueue = qinfo;
	sw_desc.presentQueue      = qinfo;
	sw_desc.imageAcquireQueue = qinfo;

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

	g_fg.swapchain = vk_sw;
	g_fg.frame_id  = 0;
	g_fg.active    = true;
	*out_swapchain = vk::SwapchainKHR(vk_sw);
	std::fprintf(stderr, "FSR_FG: active on '%s' (%ux%u, %s)\n",
	             ctx.physical_device_properties.deviceName.data(),
	             create_info.imageExtent.width, create_info.imageExtent.height,
	             g_fg.hdr ? "HDR" : "SDR");
	return true;
}
void DestroySwapchain(GraphicContext& ctx, vk::SwapchainKHR swapchain) {
	if (!g_fg.active && g_fg.swapchain_ctx == nullptr && g_fg.fg_ctx == nullptr) return;
	g_fg.active = false;
	if (g_fg.swapchain_ctx != nullptr && g_fg.fn.Dispatch != nullptr) {
		ffxDispatchDescFrameGenerationSwapChainWaitForPresentsVK wait_desc {};
		wait_desc.header.type = FFX_API_DISPATCH_DESC_TYPE_FGSWAPCHAIN_WAIT_FOR_PRESENTS_VK;
		(void)g_fg.fn.Dispatch(&g_fg.swapchain_ctx, &wait_desc.header);
	}
	if (g_fg.fg_ctx != nullptr && g_fg.fn.DestroyContext != nullptr) {
		(void)g_fg.fn.DestroyContext(&g_fg.fg_ctx, nullptr);
		g_fg.fg_ctx = nullptr;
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
	if (!g_fg.active || g_fg.sw_fns.pOutGetSwapchainImagesKHR == nullptr) return vk::Result::eErrorFeatureNotPresent;
	return static_cast<vk::Result>(g_fg.sw_fns.pOutGetSwapchainImagesKHR(
	    static_cast<VkDevice>(device), static_cast<VkSwapchainKHR>(swapchain), count,
	    reinterpret_cast<VkImage*>(images)));
}

vk::Result AcquireNextImage(vk::Device device, vk::SwapchainKHR swapchain, uint64_t timeout,
                            vk::Semaphore semaphore, vk::Fence fence, uint32_t* image_index) {
	if (!g_fg.active || g_fg.sw_fns.pOutAcquireNextImageKHR == nullptr) return vk::Result::eErrorFeatureNotPresent;
	return static_cast<vk::Result>(g_fg.sw_fns.pOutAcquireNextImageKHR(
	    static_cast<VkDevice>(device), static_cast<VkSwapchainKHR>(swapchain), timeout,
	    static_cast<VkSemaphore>(semaphore), static_cast<VkFence>(fence), image_index));
}

vk::Result QueuePresent(vk::Queue queue, const vk::PresentInfoKHR* present_info) {
	if (!g_fg.active || g_fg.sw_fns.pOutQueuePresentKHR == nullptr) return vk::Result::eErrorFeatureNotPresent;
	return static_cast<vk::Result>(g_fg.sw_fns.pOutQueuePresentKHR(
	    static_cast<VkQueue>(queue), reinterpret_cast<const VkPresentInfoKHR*>(present_info)));
}

void NoteFsr3PrepareInputs(vk::CommandBuffer cmd, const StreamlineDlss::SceneAttachment& depth,
                           const StreamlineDlss::SceneAttachment& mvec, const StreamlineDlss::Fsr3Constants& cb) {
	if (!g_fg.active || g_fg.fg_ctx == nullptr || cmd == nullptr) return;
	if (depth.image == nullptr || mvec.image == nullptr || !cb.valid) return;

	std::lock_guard<std::mutex> lk(g_fg.inputs_mu);
	const uint64_t fid = g_fg.frame_id + 1u;

	ffxDispatchDescFrameGenerationPrepareV2 prep {};
	prep.header.type         = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE;
	prep.frameID             = fid;
	prep.commandList         = static_cast<void*>(static_cast<VkCommandBuffer>(cmd));
	prep.renderSize          = {cb.render_w > 0 ? cb.render_w : depth.width, cb.render_h > 0 ? cb.render_h : depth.height};
	prep.jitterOffset        = {cb.jitter[0], cb.jitter[1]};
	prep.motionVectorScale   = {cb.mvec_scale[0] != 0.0f ? cb.mvec_scale[0] : static_cast<float>(prep.renderSize.width),
	                            cb.mvec_scale[1] != 0.0f ? cb.mvec_scale[1] : static_cast<float>(prep.renderSize.height)};
	prep.frameTimeDelta      = (cb.delta_time > 0.1f && cb.delta_time < 500.0f) ? cb.delta_time : 16.667f;
	prep.reset               = false;
	prep.cameraNear          = 0.1f;
	prep.cameraFar           = 10000.0f;
	prep.cameraFovAngleVertical = (cb.tan_half_fov > 0.01f && cb.tan_half_fov < 5.0f)
	                                  ? (2.0f * std::atan(cb.tan_half_fov))
	                                  : 1.0472f;
	prep.viewSpaceToMetersFactor = 1.0f;
	prep.depth               = MakeFfxImageResource(depth, FFX_API_RESOURCE_STATE_COMPUTE_READ);
	prep.motionVectors       = MakeFfxImageResource(mvec, FFX_API_RESOURCE_STATE_COMPUTE_READ);
	prep.cameraUp[1]         = 1.0f;
	prep.cameraRight[0]      = 1.0f;
	prep.cameraForward[2]    = 1.0f;

	if (g_fg.fn.Dispatch(&g_fg.fg_ctx, &prep.header) == FFX_API_RETURN_OK) {
		g_fg.prepared_this_frame = true;
	}
}

void NoteFsr3HudlessColor(const StreamlineDlss::SceneAttachment& hudless) {
	if (!g_fg.active) return;
	std::lock_guard<std::mutex> lk(g_fg.inputs_mu);
	g_fg.hudless = hudless;
}

void OnBeforePresent(vk::CommandBuffer, vk::Image, vk::Format, vk::Extent2D extent, bool) {
	if (!g_fg.active || g_fg.fg_ctx == nullptr || g_fg.swapchain == VK_NULL_HANDLE) return;

	std::lock_guard<std::mutex> lk(g_fg.inputs_mu);
	const uint64_t fid = ++g_fg.frame_id;
	const bool enable_fg = g_fg.prepared_this_frame;
	g_fg.prepared_this_frame = false;

	ffxConfigureDescFrameGeneration cfg {};
	cfg.header.type             = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
	cfg.swapChain               = static_cast<void*>(g_fg.swapchain);
	cfg.frameGenerationCallback = &FfxDispatchCallback;
	cfg.frameGenerationEnabled  = enable_fg;
	cfg.allowAsyncWorkloads     = false;
	cfg.onlyPresentGenerated    = false;
	cfg.generationRect          = {0, 0, static_cast<int32_t>(extent.width), static_cast<int32_t>(extent.height)};
	cfg.frameID                 = fid;
	if (enable_fg && g_fg.hudless.image != nullptr &&
	    g_fg.hudless.width == extent.width && g_fg.hudless.height == extent.height &&
	    g_fg.hudless.format == g_fg.format) {
		cfg.HUDLessColor = MakeFfxImageResource(g_fg.hudless, FFX_API_RESOURCE_STATE_COMPUTE_READ);
	}
	(void)g_fg.fn.Configure(&g_fg.fg_ctx, &cfg.header);
}

void Shutdown() {
	g_fg.active = false;
	if (g_fg.loader_dll != nullptr) {
		FreeLibrary(g_fg.loader_dll);
		g_fg.loader_dll = nullptr;
	}
	g_fg.dll_loaded = false;
	g_fg.tried_load = false;
}

#endif

} // namespace Libs::Graphics::FsrFrameGen