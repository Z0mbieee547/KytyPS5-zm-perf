#ifndef KYTY_GRAPHICS_PRESENTATION_STREAMLINE_DLSS_H_
#define KYTY_GRAPHICS_PRESENTATION_STREAMLINE_DLSS_H_

#include "graphics/host_gpu/graphicContext.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Libs::Graphics::StreamlineDlss {

struct SceneAttachment {
	vk::Image           image  = nullptr;
	vk::ImageView       view   = nullptr;
	vk::Format          format = vk::Format::eUndefined;
	vk::ImageLayout     layout = vk::ImageLayout::eUndefined;
	vk::ImageUsageFlags usage  = {};
	uint32_t            width  = 0;
	uint32_t            height = 0;
};

// Returns true if KYTY_DLSS_FG=1.
[[nodiscard]] bool FgRequested();
// Returns true if KYTY_DLSS_SR=1.
[[nodiscard]] bool SrRequested();
// Returns true if either KYTY_DLSS_FG=1 or KYTY_DLSS_SR=1 (or forced for --dlss-check).
[[nodiscard]] bool Requested();
// Returns true if Streamline loaded and DLSS-G (Frame Generation) is active on this device.
[[nodiscard]] bool FgActive();
// Returns true if Streamline loaded and DLSS Super Resolution / DLAA is active on this device.
[[nodiscard]] bool SrActive();
// Returns true if either DLSS-G or DLSS-SR is active on this device.
[[nodiscard]] bool Active();
// Human-readable DLSS SR mode name ("Quality", "Balanced", "Performance", "UltraPerf", "DLAA", or "Off").
[[nodiscard]] const char* SrModeName();

struct OverlayStats {
	bool        active          = false; // DLSS Frame Generation active
	uint32_t    target_mult     = 1;
	uint32_t    presented_last  = 1;
	uint32_t    status          = 0;
	bool        has_depth       = false;
	bool        has_mvec        = false;
	uint64_t    total_presented = 0;
	double      fg_fps          = 0.0;
	bool        sr_active       = false; // DLSS Super Resolution / DLAA active
	const char* sr_mode         = "Off";
	uint64_t    sr_evals        = 0;
};
[[nodiscard]] OverlayStats GetOverlayStats() noexcept;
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

// 3. Call AFTER vkCreateDevice & VMA allocator init to verify requested Streamline features on the RTX GPU.
bool OnDeviceCreated(GraphicContext& ctx);

// 4. Optional per-frame scene inputs (depth, motion vectors, jittered color) recorded from FSR 3.
struct Fsr3Constants {
	uint32_t render_w                = 0;
	uint32_t render_h                = 0;
	uint32_t upscale_w               = 0;
	uint32_t upscale_h               = 0;
	float    device_to_view_depth[4] = {};
	float    jitter[2]               = {};
	float    mvec_scale[2]           = {};
	float    mvec_jitter_cancel[2]   = {};
	float    tan_half_fov            = 0.0f;
	float    frame_index             = 0.0f;
	float    delta_time              = 0.0f;
	bool     valid                   = false;
};
void NoteFsr3PrepareInputs(vk::CommandBuffer cmd, const SceneAttachment& depth, const SceneAttachment& mvec,
                           const SceneAttachment& color_in, const Fsr3Constants& cb);
void NoteFsr3HudlessColor(const SceneAttachment& hudless);
void NoteDepthAttachment(const SceneAttachment& depth);
void NoteMotionVectors(const SceneAttachment& mvec);

// 4b. When KYTY_DLSS_SR=1, evaluate Streamline kFeatureDLSS into color_out in place of FSR 3 accumulate.
// Returns true iff DLSS SR succeeded and the caller should skip the game's FSR 3 accumulate dispatch.
bool TryEvaluateDlssSr(vk::CommandBuffer cmd, const SceneAttachment& color_out,
                       const SceneAttachment& color_in_fallback, const SceneAttachment& exposure,
                       const Fsr3Constants* cb_override = nullptr);

// 5. Called during Swapchain::Record right before submitting the present command buffer (DLSS-G only).
void TagFrameForPresent(vk::CommandBuffer cmd, const SceneAttachment& hudless_color, vk::Extent2D swapchain_extent);

// 6. Called right after vkQueuePresentKHR to track/log generated frame counts (DLSS-G only).
void OnAfterPresent();

// 7. Disable DLSS-G / free DLSS-SR resources before swapchain destruction, and call slShutdown after device destruction.
void ShutdownBeforeSwapchain();
void ShutdownAfterDevice();

// Standalone CLI diagnostic (--dlss-check): loads Streamline, creates a minimal Vulkan device, checks RTX DLSS-G & DLSS-SR support.
int RunSelfCheck();

} // namespace Libs::Graphics::StreamlineDlss

#endif // KYTY_GRAPHICS_PRESENTATION_STREAMLINE_DLSS_H_
