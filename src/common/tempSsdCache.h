#ifndef KYTY_COMMON_TEMP_SSD_CACHE_H_
#define KYTY_COMMON_TEMP_SSD_CACHE_H_

#include <cstdint>
#include <filesystem>

namespace Common::TempSsdCache {

// Strict per-session byte cap from KYTY_SSD_TEMP_CACHE_MB (default 4096 MiB, range 0..32768; 0 = disabled).
[[nodiscard]] uint64_t LimitBytes() noexcept;
[[nodiscard]] bool     Enabled() noexcept;
[[nodiscard]] uint64_t UsedBytes() noexcept;

// Root directory (KYTY_SSD_TEMP_CACHE_DIR if set, otherwise "_TempCache").
[[nodiscard]] std::filesystem::path RootDir();

// Lazily creates <RootDir>/session-<pid>, cleans stale dead-PID session-* folders on first use,
// and returns the active session directory (empty if disabled or creation failed).
[[nodiscard]] std::filesystem::path SessionDir();

// Atomic budget reservation: succeeds only if Enabled() && UsedBytes() + bytes <= LimitBytes().
[[nodiscard]] bool TryReserve(uint64_t bytes) noexcept;
void               Release(uint64_t bytes) noexcept;

// Deletes the active session-<pid> directory (if created) and resets usage to 0.
void Shutdown() noexcept;

} // namespace Common::TempSsdCache

#endif // KYTY_COMMON_TEMP_SSD_CACHE_H_