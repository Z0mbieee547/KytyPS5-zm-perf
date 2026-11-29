#ifndef KYTY_GRAPHICS_PRESENTATION_STREAMLINE_DLSS_H_
#define KYTY_GRAPHICS_PRESENTATION_STREAMLINE_DLSS_H_

#include "graphics/host_gpu/graphicContext.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Libs::Graphics::StreamlineDlss {

struct SceneAttachment {
	vk::Image       image  = nullptr;
	vk::ImageView   view   = nullptr;
	vk::Format      format = vk::Format::eUndefined;
	vk::ImageLayout layout = vk::ImageLayout::eUndefined;
	uint32_t        width  = 0;
	uint32_t        height = 0;
};

// Returns true if KYTY_DLSS_FG=1 (or forced for --dlss-check).
[[nodiscard]] bool Requested();
// Returns true if Streamline loaded and DLSS-G is active on this device.
[[nodiscard]] bool Active();
// Configured frame multiplier (2, 3, or 4).
[[nodiscard]] uint32_t TargetMultiplier();
// Resolved Streamline bin\x64 directory.
[[nodiscard]] std::string ResolvedDirectory();

// 1. Call BEFORE vkCreateInstance; if active, replaces get_instance_proc_addr with Streamline's interposer.
bool InitBeforeVulkan(PFN_vkGetInstanceProcAddr& get_instance_proc_addr, bool force_check = false);

// 2. Append Streamline's required Vulkan instance / device extensions (deduplicated against available).
void AppendInstanceExtensions(std::vector<const char*>& required,
                              const std::vector<vk::ExtensionProperties>& available);
void AppendDeviceExtensions(std::vector<const char*>& required,
                            const std::vector<vk::ExtensionProperties>& available);

// 3. Call AFTER vkCreateDevice & VMA allocator init to verify kFeatureDLSS_G on the RTX GPU.
bool OnDeviceCreated(GraphicContext& ctx);

// 4. Optional per-frame scene inputs (depth & motion vectors) recorded before present.
void NoteDepthAttachment(const SceneAttachment& depth);
void NoteMotionVectors(const SceneAttachment& mvec);

// 5. Called during Swapchain::Record right before submitting the present command buffer.
void TagFrameForPresent(vk::CommandBuffer cmd, const SceneAttachment& hudless_color, vk::Extent2D swapchain_extent);

// 6. Called right after vkQueuePresentKHR to track/log generated frame counts.
void OnAfterPresent();

// 7. Disable DLSS-G before swapchain destruction, and call slShutdown after device destruction.
void ShutdownBeforeSwapchain();
void ShutdownAfterDevice();

// Standalone CLI diagnostic (--dlss-check): loads Streamline, creates a minimal Vulkan device, checks RTX DLSS-G support.
int RunSelfCheck();

} // namespace Libs::Graphics::StreamlineDlss

#endif // KYTY_GRAPHICS_PRESENTATION_STREAMLINE_DLSS_H_
