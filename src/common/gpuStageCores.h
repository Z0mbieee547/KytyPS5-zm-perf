#ifndef KYTY_COMMON_GPU_STAGE_CORES_H_
#define KYTY_COMMON_GPU_STAGE_CORES_H_

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string_view>
#include <vector>

namespace Common {

// One logical processor of processor group 0 (Thread::SystemLogicalCpus).
struct LogicalCpu {
	int      logical    = 0; // index in the group (the affinity bit)
	uint32_t core       = 0; // physical core (SMT siblings share it)
	uint8_t  efficiency = 0; // higher: faster core (Intel performance cores)
	uint32_t llc        = 0; // last-level cache it shares (a Ryzen CCD)
	uint64_t llc_bytes  = 0; // that cache's size (the 3D V-Cache CCD is the larger one)
};

enum class CpuSchedulingMode : uint8_t {
	Auto,
	IntelPCore,
	AmdX3dVCache,
	Off,
};

struct CpuSchedulingPlan {
	CpuSchedulingMode  requested = CpuSchedulingMode::Auto;
	CpuSchedulingMode  resolved  = CpuSchedulingMode::Auto; // Auto = symmetric / single-CCD stock
	std::array<int, 4> gpu_stage_cpus {-1, -1, -1, -1};
	std::array<int, 3> extra_helper_cpus {-1, -1, -1};
	std::vector<int>   guest_main_cpus; // preferred logical CPUs for Guest Main/Render thread
	std::vector<int>   background_cpus; // preferred logical CPUs for background shader compiles
};

inline CpuSchedulingMode ParseCpuSchedulingMode(const char* value) {
	if (value == nullptr || value[0] == '\0') return CpuSchedulingMode::Auto;
	const std::string_view sv(value);
	if (sv == "pcore" || sv == "intel_pcore" || sv == "intel") return CpuSchedulingMode::IntelPCore;
	if (sv == "x3d" || sv == "amd_x3d" || sv == "vcache") return CpuSchedulingMode::AmdX3dVCache;
	if (sv == "off" || sv == "none" || sv == "0") return CpuSchedulingMode::Off;
	return CpuSchedulingMode::Auto;
}

inline const char* CpuSchedulingModeName(CpuSchedulingMode mode) {
	switch (mode) {
		case CpuSchedulingMode::Auto: return "auto";
		case CpuSchedulingMode::IntelPCore: return "pcore";
		case CpuSchedulingMode::AmdX3dVCache: return "x3d";
		case CpuSchedulingMode::Off: return "off";
	}
	return "auto";
}

inline std::array<int, 4> ChooseGpuStageCpus(std::span<const LogicalCpu> cpus) {
	constexpr std::array<int, 4> none {-1, -1, -1, -1};
	if (cpus.empty()) return none;
	uint8_t fastest = 0;
	for (const auto& cpu: cpus) fastest = std::max(fastest, cpu.efficiency);
	struct Core {
		int      first = 0;
		uint32_t llc   = 0;
		uint64_t bytes = 0;
	};
	std::map<uint32_t, Core> cores; // by physical core
	for (const auto& cpu: cpus) {
		if (cpu.efficiency != fastest) continue;
		auto [it, added] = cores.try_emplace(cpu.core, Core {cpu.logical, cpu.llc, cpu.llc_bytes});
		if (!added) it->second.first = std::min(it->second.first, cpu.logical);
	}
	std::map<uint32_t, std::vector<Core>> by_llc;
	for (const auto& [index, core]: cores) by_llc[core.llc].push_back(core);
	const std::vector<Core>* group = nullptr;
	for (const auto& [llc, members]: by_llc) {
		if (group == nullptr || members.size() > group->size() ||
		    (members.size() == group->size() && members.front().bytes > group->front().bytes)) {
			group = &members;
		}
	}
	std::vector<Core> chosen = *group;
	std::ranges::sort(chosen, {}, &Core::first);
	if (chosen.size() > 4 && chosen.front().first == 0) chosen.erase(chosen.begin());
	if (chosen.size() < 4) return none;
	return {chosen[0].first, chosen[2].first, chosen[3].first, chosen[1].first};
}

inline CpuSchedulingPlan BuildCpuSchedulingPlan(std::span<const LogicalCpu> cpus,
                                                CpuSchedulingMode           requested = CpuSchedulingMode::Auto) {
	CpuSchedulingPlan plan;
	plan.requested = requested;
	if (requested == CpuSchedulingMode::Off) {
		plan.resolved = CpuSchedulingMode::Off;
		return plan;
	}
	if (cpus.empty()) {
		plan.resolved = CpuSchedulingMode::Auto;
		return plan;
	}

	uint8_t  max_eff       = 0;
	uint8_t  min_eff       = 255;
	uint64_t max_llc_bytes = 0;
	uint64_t min_llc_bytes = UINT64_MAX;
	uint32_t vcache_llc    = 0;
	std::map<uint32_t, uint64_t> llc_sizes;
	for (const auto& cpu: cpus) {
		max_eff = std::max(max_eff, cpu.efficiency);
		min_eff = std::min(min_eff, cpu.efficiency);
		if (cpu.llc_bytes > 0) {
			llc_sizes[cpu.llc] = std::max(llc_sizes[cpu.llc], cpu.llc_bytes);
			if (cpu.llc_bytes > max_llc_bytes) {
				max_llc_bytes = cpu.llc_bytes;
				vcache_llc    = cpu.llc;
			}
			min_llc_bytes = std::min(min_llc_bytes, cpu.llc_bytes);
		}
	}

	const bool is_hybrid = (max_eff > min_eff);
	const bool is_dual_ccd_x3d =
	    (!is_hybrid && llc_sizes.size() >= 2u && max_llc_bytes > min_llc_bytes && min_llc_bytes != UINT64_MAX);

	if (requested == CpuSchedulingMode::Auto) {
		if (is_hybrid) {
			plan.resolved = CpuSchedulingMode::IntelPCore;
		} else if (is_dual_ccd_x3d) {
			plan.resolved = CpuSchedulingMode::AmdX3dVCache;
		} else {
			plan.resolved = CpuSchedulingMode::Auto;
		}
	} else if (requested == CpuSchedulingMode::IntelPCore) {
		plan.resolved = is_hybrid ? CpuSchedulingMode::IntelPCore : CpuSchedulingMode::Auto;
	} else if (requested == CpuSchedulingMode::AmdX3dVCache) {
		plan.resolved = is_dual_ccd_x3d ? CpuSchedulingMode::AmdX3dVCache : CpuSchedulingMode::Auto;
	}

	plan.gpu_stage_cpus = ChooseGpuStageCpus(cpus);

	std::vector<uint32_t> used_cores;
	for (int c: plan.gpu_stage_cpus) {
		if (c < 0) continue;
		for (const auto& l: cpus) {
			if (l.logical == c && std::ranges::find(used_cores, l.core) == used_cores.end()) {
				used_cores.push_back(l.core);
			}
		}
	}

	std::vector<LogicalCpu> spare_phys;
	for (const auto& l: cpus) {
		if (std::ranges::find(used_cores, l.core) != used_cores.end()) continue;
		if (std::ranges::any_of(spare_phys, [&](const auto& a) { return a.core == l.core; })) continue;
		spare_phys.push_back(l);
	}

	if (spare_phys.size() >= 12u) {
		std::vector<LogicalCpu> helper_candidates;
		if (plan.resolved == CpuSchedulingMode::IntelPCore) {
			for (const auto& l: spare_phys) {
				if (l.efficiency < max_eff) helper_candidates.push_back(l);
			}
		} else if (plan.resolved == CpuSchedulingMode::AmdX3dVCache) {
			for (const auto& l: spare_phys) {
				if (l.llc != vcache_llc) helper_candidates.push_back(l);
			}
		}
		if (helper_candidates.size() < 3u) {
			for (const auto& l: spare_phys) {
				if (std::ranges::none_of(helper_candidates, [&](const auto& c) { return c.core == l.core; })) {
					helper_candidates.push_back(l);
				}
			}
		}
		for (size_t i = 0; i < 3u && i < helper_candidates.size(); ++i) {
			plan.extra_helper_cpus[i] = helper_candidates[i].logical;
			used_cores.push_back(helper_candidates[i].core);
		}
	}

	if (plan.resolved == CpuSchedulingMode::IntelPCore) {
		for (const auto& l: cpus) {
			if (l.efficiency == max_eff && std::ranges::find(used_cores, l.core) == used_cores.end()) {
				plan.guest_main_cpus.push_back(l.logical);
			}
		}
		std::vector<int> e_cpus;
		for (const auto& l: cpus) {
			if (l.efficiency < max_eff) e_cpus.push_back(l.logical);
		}
		if (e_cpus.size() >= 8u) plan.background_cpus = std::move(e_cpus);
	} else if (plan.resolved == CpuSchedulingMode::AmdX3dVCache) {
		for (const auto& l: cpus) {
			if (l.llc == vcache_llc && std::ranges::find(used_cores, l.core) == used_cores.end()) {
				plan.guest_main_cpus.push_back(l.logical);
			}
		}
		std::vector<int> non_vcache_cpus;
		for (const auto& l: cpus) {
			if (l.llc != vcache_llc) non_vcache_cpus.push_back(l.logical);
		}
		if (non_vcache_cpus.size() >= 4u) plan.background_cpus = std::move(non_vcache_cpus);
	}

	std::ranges::sort(plan.guest_main_cpus);
	std::ranges::sort(plan.background_cpus);
	return plan;
}

} // namespace Common

#endif // KYTY_COMMON_GPU_STAGE_CORES_H_
