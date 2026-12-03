#ifndef KYTY_COMMON_TEMP_SSD_CACHE_H_
#define KYTY_COMMON_TEMP_SSD_CACHE_H_

#include <cstdint>
#include <filesystem>

namespace Common::TempSsdCache {

[[nodiscard]] uint64_t LimitBytes() noexcept;
[[nodiscard]] bool     Enabled() noexcept;
[[nodiscard]] uint64_t UsedBytes() noexcept;
[[nodiscard]] uint64_t PeakUsedBytes() noexcept;
[[nodiscard]] uint64_t TotalWrittenBytes() noexcept;
[[nodiscard]] bool     Tripped() noexcept;
void                   TripFault(const char* reason) noexcept;

[[nodiscard]] std::filesystem::path RootDir();
[[nodiscard]] std::filesystem::path SessionDir();

[[nodiscard]] bool TryReserve(uint64_t bytes) noexcept;
void               Release(uint64_t bytes) noexcept;
void               Shutdown() noexcept;

} // namespace Common::TempSsdCache

#endif // KYTY_COMMON_TEMP_SSD_CACHE_H_