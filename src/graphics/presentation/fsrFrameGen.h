#ifndef KYTY_GRAPHICS_PRESENTATION_FSR_FRAME_GEN_H_
#define KYTY_GRAPHICS_PRESENTATION_FSR_FRAME_GEN_H_

#include "graphics/host_gpu/graphicContext.h"
#include "graphics/presentation/streamlineDlss.h"

#include <cstdint>

namespace Libs::Graphics::FsrFrameGen {

// Returns true iff KYTY_FSR_FG=1 (and DLSS FG is not requested).
[[nodiscard]] bool Requested();
// Returns true iff AMD FidelityFX Frame Generation + Swapchain are active.
[[nodiscard]] bool Active();

struct OverlayStats {
	bool     active         = false;
	bool     interpolating  = false;
	bool     has_depth      = false;
	bool     has_mvec       = false;
	uint32_t presented_last = 1;
	double   fg_fps         = 0.0;
	char     provider[32]   = {};
};
[[nodiscard]] OverlayStats GetOverlayStats() noexcept;

// Creates the AMD FSR Frame Generation Vulkan swapchain + FG context.
// Returns false on missing DLLs or error so the caller falls back cleanly to standard vkCreateSwapchainKHR.
bool CreateSwapchain(GraphicContext& ctx, const vk::SwapchainCreateInfoKHR& create_info,
                     vk::SwapchainKHR* out_swapchain);
void DestroySwapchain(GraphicContext& ctx, vk::SwapchainKHR swapchain);

vk::Result GetSwapchainImages(vk::Device device, vk::SwapchainKHR swapchain, uint32_t* count, vk::Image* images);
vk::Result AcquireNextImage(vk::Device device, vk::SwapchainKHR swapchain, uint64_t timeout,
                            vk::Semaphore semaphore, vk::Fence fence, uint32_t* image_index);
vk::Result QueuePresent(vk::Queue queue, const vk::PresentInfoKHR* present_info);

// Captures FSR 3 depth, motion vectors, and HUD-less color from renderCompute.cpp (only called when Active()).
bool NoteFsr3PrepareInputs(vk::CommandBuffer cmd, const StreamlineDlss::SceneAttachment& depth,
                           const StreamlineDlss::SceneAttachment& mvec, const StreamlineDlss::Fsr3Constants& cb);
void NoteFsr3HudlessColor(const StreamlineDlss::SceneAttachment& hudless);
void OnImageDestroyed(vk::Image image);

// Configures FSR FG for the current frame right before present submit.
void OnBeforePresent(vk::CommandBuffer cmd, vk::Image swapchain_image, vk::Format format,
                     vk::Extent2D extent, bool hdr);

void Shutdown();

} // namespace Libs::Graphics::FsrFrameGen

#endif // KYTY_GRAPHICS_PRESENTATION_FSR_FRAME_GEN_H_