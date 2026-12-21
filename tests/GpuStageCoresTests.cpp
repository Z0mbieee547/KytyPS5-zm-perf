#include "common/gpuStageCores.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

using Common::LogicalCpu;

void Check(bool value, const char *message) {
  if (!value) {
    std::fprintf(stderr, "GpuStageCoresTests: failed: %s\n", message);
    std::abort();
  }
}

// `cores` physical cores, `smt` logical processors each (siblings adjacent), from logical `first` on.
void AddCores(std::vector<LogicalCpu> &cpus, int first, uint32_t first_core, uint32_t cores, int smt,
              uint8_t efficiency, uint32_t llc, uint64_t llc_bytes) {
  for (uint32_t c = 0; c < cores; c++) {
    for (int s = 0; s < smt; s++) {
      cpus.push_back({first + static_cast<int>(c) * smt + s, first_core + c, efficiency, llc, llc_bytes});
    }
  }
}

void TestRyzen9800X3D() {
  std::vector<LogicalCpu> cpus;
  AddCores(cpus, 0, 0, 8, 2, 0, 0, 96u << 20u);
  Check(Common::ChooseGpuStageCpus(cpus) == std::array<int, 4>{2, 6, 8, 4},
        "9800X3D: not the list measured before (physical cores 1, 3, 4, 2)");
}

void TestTwoCcdsPicksTheLargerCache() {
  std::vector<LogicalCpu> cpus;
  AddCores(cpus, 0, 0, 8, 2, 0, 0, 32u << 20u);   // CCD 0
  AddCores(cpus, 16, 8, 8, 2, 0, 1, 96u << 20u);  // CCD 1 with 3D V-Cache
  Check(Common::ChooseGpuStageCpus(cpus) == std::array<int, 4>{16, 20, 22, 18},
        "two CCDs: the stages are not on the V-Cache CCD");
  std::vector<LogicalCpu> same;
  AddCores(same, 0, 0, 8, 2, 0, 0, 32u << 20u);
  AddCores(same, 16, 8, 8, 2, 0, 1, 32u << 20u);
  Check(Common::ChooseGpuStageCpus(same) == std::array<int, 4>{2, 6, 8, 4},
        "two equal CCDs: not the first one (core 0 left out)");
}

void TestIntelHybridUsesPerformanceCores() {
  std::vector<LogicalCpu> cpus;
  AddCores(cpus, 0, 0, 8, 2, 1, 0, 30u << 20u);   // 8 performance cores with SMT
  AddCores(cpus, 16, 8, 8, 1, 0, 0, 30u << 20u);  // 8 efficient cores
  Check(Common::ChooseGpuStageCpus(cpus) == std::array<int, 4>{2, 6, 8, 4},
        "hybrid: the stages are not on performance cores");
  std::vector<LogicalCpu> few;
  AddCores(few, 0, 0, 2, 2, 1, 0, 12u << 20u);    // 2 performance cores
  AddCores(few, 4, 2, 8, 1, 0, 0, 12u << 20u);    // 8 efficient cores
  Check(Common::ChooseGpuStageCpus(few) == std::array<int, 4>{-1, -1, -1, -1},
        "hybrid with two performance cores: pinned to fewer than four of them");
}

void TestSmallProcessors() {
  std::vector<LogicalCpu> six;
  AddCores(six, 0, 0, 6, 1, 0, 0, 16u << 20u);
  Check(Common::ChooseGpuStageCpus(six) == std::array<int, 4>{1, 3, 4, 2}, "6 cores without SMT: core 0 not left out");
  std::vector<LogicalCpu> four;
  AddCores(four, 0, 0, 4, 2, 0, 0, 8u << 20u);
  Check(Common::ChooseGpuStageCpus(four) == std::array<int, 4>{0, 4, 6, 2},
        "4 cores: core 0 must be used when only four exist");
  std::vector<LogicalCpu> three;
  AddCores(three, 0, 0, 3, 2, 0, 0, 8u << 20u);
  Check(Common::ChooseGpuStageCpus(three) == std::array<int, 4>{-1, -1, -1, -1}, "3 cores: pinned");
  Check(Common::ChooseGpuStageCpus({}) == std::array<int, 4>{-1, -1, -1, -1}, "no information: pinned");
}

void TestCrossCpuSchedulingPlans() {
  // 1. Intel Core Ultra 7 270K Plus (8P + 16E, no HT; P-cores at 0,1,10,11,12,13,22,23)
  std::vector<LogicalCpu> arrow;
  const int p_ids[] = {0, 1, 10, 11, 12, 13, 22, 23};
  for (int i = 0; i < 24; ++i) {
    bool is_p = std::find(std::begin(p_ids), std::end(p_ids), i) != std::end(p_ids);
    arrow.push_back({i, static_cast<uint32_t>(i), static_cast<uint8_t>(is_p ? 1 : 0), 0, 36u << 20u});
  }
  const auto p_plan = Common::BuildCpuSchedulingPlan(arrow, Common::CpuSchedulingMode::Auto);
  Check(p_plan.resolved == Common::CpuSchedulingMode::IntelPCore, "270K Plus Auto resolves to IntelPCore");
  Check(p_plan.gpu_stage_cpus == std::array<int, 4>{1, 11, 12, 10}, "270K Plus GPU stages on P-cores");
  Check(p_plan.extra_helper_cpus == std::array<int, 3>{2, 3, 4}, "270K Plus helpers on E-cores (not P-core 0)");
  Check(p_plan.guest_main_cpus == std::vector<int>{0, 13, 22, 23}, "270K Plus Guest Main on 4 remaining P-cores");
  Check(p_plan.background_cpus.size() == 16u, "270K Plus background shader compiles on 16 E-cores");

  // 2. AMD Ryzen 9 9950X3D (CCD0 = 8c/16t 96MB V-Cache, CCD1 = 8c/16t 32MB)
  std::vector<LogicalCpu> x3d;
  AddCores(x3d, 0, 0, 8, 2, 0, 0, 96u << 20u);
  AddCores(x3d, 16, 8, 8, 2, 0, 1, 32u << 20u);
  const auto x_plan = Common::BuildCpuSchedulingPlan(x3d, Common::CpuSchedulingMode::Auto);
  Check(x_plan.resolved == Common::CpuSchedulingMode::AmdX3dVCache, "9950X3D Auto resolves to AmdX3dVCache");
  Check(x_plan.gpu_stage_cpus == std::array<int, 4>{2, 6, 8, 4}, "9950X3D GPU stages on V-Cache CCD0");
  Check(x_plan.extra_helper_cpus == std::array<int, 3>{16, 18, 20}, "9950X3D helpers on non-V-Cache CCD1");
  Check(x_plan.guest_main_cpus.size() == 8u && x_plan.guest_main_cpus.front() == 0 && x_plan.guest_main_cpus.back() == 15,
        "9950X3D Guest Main stays on remaining V-Cache CCD0 threads");
  Check(x_plan.background_cpus.size() == 16u && x_plan.background_cpus.front() == 16,
        "9950X3D background shader compiles on CCD1");

  // 3. AMD 9800X3D (single CCD) resolves to Auto (symmetric stock)
  std::vector<LogicalCpu> single_x3d;
  AddCores(single_x3d, 0, 0, 8, 2, 0, 0, 96u << 20u);
  const auto s_plan = Common::BuildCpuSchedulingPlan(single_x3d, Common::CpuSchedulingMode::Auto);
  Check(s_plan.resolved == Common::CpuSchedulingMode::Auto, "9800X3D Auto stays symmetric stock");
  Check(s_plan.guest_main_cpus.empty(), "9800X3D does not restrict Guest Main");

  // 4. Off mode disables all pinning
  const auto off_plan = Common::BuildCpuSchedulingPlan(arrow, Common::CpuSchedulingMode::Off);
  Check(off_plan.resolved == Common::CpuSchedulingMode::Off, "Off mode resolves to Off");
  Check(off_plan.gpu_stage_cpus == std::array<int, 4>{-1, -1, -1, -1}, "Off disables GPU stage pinning");
  Check(off_plan.extra_helper_cpus == std::array<int, 3>{-1, -1, -1}, "Off disables helper pinning");
  Check(off_plan.guest_main_cpus.empty() && off_plan.background_cpus.empty(), "Off leaves all sets empty");
}

} // namespace

int main() {
  TestRyzen9800X3D();
  TestTwoCcdsPicksTheLargerCache();
  TestIntelHybridUsesPerformanceCores();
  TestSmallProcessors();
  TestCrossCpuSchedulingPlans();
  std::printf("GpuStageCoresTests: ok\n");
  return 0;
}
