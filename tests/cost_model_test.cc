#include "infsim/cost_model.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <limits>
#include <stdexcept>

#include "infsim/hardware.h"

namespace infsim {
namespace {

using std::chrono::microseconds;

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

StepPlan Plan(std::int32_t prefill_tokens, std::int32_t decodes,
              std::int64_t context_tokens) {
  StepPlan plan;
  plan.num_prefill_tokens = prefill_tokens;
  plan.decode.assign(static_cast<std::size_t>(decodes), RequestId{0});
  plan.num_context_tokens = context_tokens;
  return plan;
}

// ---------------------------------------------------------------------------
// RooflineCostModel
// ---------------------------------------------------------------------------

// Toy constants: memory = 1000 + 0.1 * context, compute = 10 * tokens.
const RooflineCostParams kToy{
    .c0_us = 1000.0, .c_kv_us = 0.1, .c_flop_us = 10.0, .overhead_us = 0.0};

TEST(RooflineCostModelTest, HandComputedMemoryBoundStep) {
  const RooflineCostModel cost(kToy);
  // 20 decodes reading 3000 context tokens:
  // memory = 1000 + 300 = 1300, compute = 10 * 20 = 200 -> 1300 µs.
  EXPECT_EQ(cost.step_time(Plan(0, 20, 3000)), microseconds{1300});
}

TEST(RooflineCostModelTest, HandComputedComputeBoundStep) {
  const RooflineCostModel cost(kToy);
  // A 150-token prefill plus 10 decodes reading 500 context tokens:
  // memory = 1000 + 50 = 1050, compute = 10 * 160 = 1600 -> 1600 µs.
  EXPECT_EQ(cost.step_time(Plan(150, 10, 500)), microseconds{1600});
}

TEST(RooflineCostModelTest, OverheadIsAddedToEveryStep) {
  RooflineCostParams params = kToy;
  params.overhead_us = 25.0;
  const RooflineCostModel cost(params);
  EXPECT_EQ(cost.step_time(Plan(0, 20, 3000)), microseconds{1325});
  EXPECT_EQ(cost.step_time(Plan(150, 10, 500)), microseconds{1625});
}

TEST(RooflineCostModelTest, EmptyStepCostsC0) {
  // E.g. a step in which every running request was preempted.
  const RooflineCostModel cost({.c0_us = 1.0});
  EXPECT_EQ(cost.step_time(StepPlan{}), microseconds{1});
}

TEST(RooflineCostModelTest, DecodeBatchIsFreeOnlyUpToTheRidgePoint) {
  // GTX 1660 preset, ignoring KV reads to isolate the batch effect.
  const RooflineCostModel cost = RooflineCostModel::from_profile(gtx1660_1b());
  const double c0 = cost.params().c0_us;
  const double c_flop = cost.params().c_flop_us;
  EXPECT_NEAR(cost.ridge_tokens(), 52.08, 0.01);  // 12916.7 / 248

  // Below the ridge, a step costs c0 whatever the batch size.
  const SimDuration t1 = cost.step_time(Plan(0, 1, 0));
  const SimDuration t10 = cost.step_time(Plan(0, 10, 0));
  EXPECT_EQ(t1, t10);
  EXPECT_NEAR(static_cast<double>(t10.count()), c0, 0.5);

  // Above it, the step time grows linearly with the batch: 200 decodes take
  // 200 * 248 µs = 49.6 ms, about 4x c0, and 400 take twice as long.
  const SimDuration t200 = cost.step_time(Plan(0, 200, 0));
  const SimDuration t400 = cost.step_time(Plan(0, 400, 0));
  EXPECT_NEAR(static_cast<double>(t200.count()), 200 * c_flop, 0.5);
  EXPECT_GT(t200.count(), 3 * t10.count());
  EXPECT_NEAR(static_cast<double>(t400.count()),
              2.0 * static_cast<double>(t200.count()), 1.0);
}

TEST(RooflineCostModelTest, RoundsOncePerStepToNearestMicrosecond) {
  // Sub-microsecond c_kv must not be lost by rounding each term.
  const RooflineCostModel cost({.c0_us = 10.0, .c_kv_us = 0.066});
  EXPECT_EQ(cost.step_time(Plan(0, 0, 7)), microseconds{10});     // 10.462
  EXPECT_EQ(cost.step_time(Plan(0, 0, 8)), microseconds{11});     // 10.528
  EXPECT_EQ(cost.step_time(Plan(0, 0, 1000)), microseconds{76});  // 76.0
}

TEST(RooflineCostModelTest, RejectsInvalidConstants) {
  EXPECT_THROW(RooflineCostModel({.c0_us = 0.5}), std::invalid_argument);
  EXPECT_THROW(RooflineCostModel({.c0_us = 0.0}), std::invalid_argument);
  EXPECT_THROW(RooflineCostModel({.c0_us = kNaN}), std::invalid_argument);
  EXPECT_THROW(RooflineCostModel({.c0_us = 10, .c_kv_us = kInf}),
               std::invalid_argument);
  EXPECT_THROW(RooflineCostModel({.c0_us = 10, .c_flop_us = -1}),
               std::invalid_argument);
  EXPECT_THROW(RooflineCostModel({.c0_us = 10, .overhead_us = -1}),
               std::invalid_argument);
  EXPECT_NO_THROW(RooflineCostModel({.c0_us = 1.0}));
}

TEST(RooflineCostModelTest, EfficienciesScaleTheConstants) {
  HardwareProfile p = gtx1660_1b();
  const RooflineCostParams peak = RooflineCostModel::from_profile(p).params();
  p.compute_efficiency = 0.5;
  p.bandwidth_efficiency = 0.25;
  p.step_overhead_us = 30.0;
  const RooflineCostParams real = RooflineCostModel::from_profile(p).params();
  EXPECT_DOUBLE_EQ(real.c_flop_us, 2.0 * peak.c_flop_us);
  EXPECT_DOUBLE_EQ(real.c0_us, 4.0 * peak.c0_us);
  EXPECT_DOUBLE_EQ(real.c_kv_us, 4.0 * peak.c_kv_us);
  EXPECT_DOUBLE_EQ(real.overhead_us, 30.0);
}

// ---------------------------------------------------------------------------
// Presets: the numbers in the README
// ---------------------------------------------------------------------------

TEST(HardwareTest, Gtx1660PresetMatchesReadme) {
  const HardwareProfile p = gtx1660_1b();
  EXPECT_DOUBLE_EQ(p.kv_bytes_per_token(), 32 * 1024);  // 32 KiB
  EXPECT_NEAR(p.weight_bytes(), 2.48e9, 1e6);

  const RooflineCostParams c = RooflineCostModel::from_profile(p).params();
  EXPECT_NEAR(c.c0_us, 12'916.7, 0.1);  // 12.9 ms
  EXPECT_NEAR(c.c_flop_us, 248.0, 0.01);
  EXPECT_NEAR(c.c_kv_us, 0.1707, 0.0001);

  EXPECT_EQ(derive_num_blocks(p, 16), 5304);
}

TEST(HardwareTest, A100PresetMatchesReadme) {
  const HardwareProfile p = a100_8b();
  EXPECT_DOUBLE_EQ(p.kv_bytes_per_token(), 128 * 1024);  // 128 KiB
  EXPECT_NEAR(p.weight_bytes(), 16.06e9, 1e6);

  const RooflineCostParams c = RooflineCostModel::from_profile(p).params();
  EXPECT_NEAR(c.c0_us, 7876.4, 0.1);  // 7.88 ms
  EXPECT_NEAR(c.c_flop_us, 51.47, 0.01);
  EXPECT_NEAR(c.c_kv_us, 0.0643, 0.0001);

  EXPECT_EQ(derive_num_blocks(p, 16), 27157);
}

TEST(HardwareTest, DeriveNumBlocksHandComputed) {
  // 1000 B * 0.5 - 100 B weights - 50 B activations = 350 B for KV.
  // KV per token = 2 * 1 layer * 1 head * 1 dim * 1 B = 2 B; 4-token blocks
  // hold 8 B, so floor(350 / 8) = 43 blocks.
  HardwareProfile p{
      .name = "toy",
      .num_params = 100,
      .num_layers = 1,
      .num_kv_heads = 1,
      .head_dim = 1,
      .bytes_per_value = 1.0,
      .memory_bytes = 1000,
      .memory_bandwidth = 1,
      .peak_flops = 1,
      .activation_bytes = 50,
      .gpu_memory_utilization = 0.5,
  };
  EXPECT_EQ(derive_num_blocks(p, 4), 43);
  EXPECT_THROW(derive_num_blocks(p, 0), std::invalid_argument);

  p.num_params = 500;  // weights alone exceed the usable memory
  EXPECT_THROW(derive_num_blocks(p, 4), std::invalid_argument);
}

TEST(HardwareTest, ValidateProfileRejectsBadValues) {
  EXPECT_NO_THROW(validate_profile(gtx1660_1b()));

  auto broken = [](auto mutate) {
    HardwareProfile p = gtx1660_1b();
    mutate(p);
    return p;
  };
  EXPECT_THROW(validate_profile(broken([](auto& p) { p.num_params = 0; })),
               std::invalid_argument);
  EXPECT_THROW(validate_profile(broken([](auto& p) { p.num_layers = -1; })),
               std::invalid_argument);
  EXPECT_THROW(
      validate_profile(broken([](auto& p) { p.memory_bandwidth = kNaN; })),
      std::invalid_argument);
  EXPECT_THROW(
      validate_profile(broken([](auto& p) { p.activation_bytes = -1; })),
      std::invalid_argument);
  EXPECT_THROW(
      validate_profile(broken([](auto& p) { p.compute_efficiency = 0; })),
      std::invalid_argument);
  EXPECT_THROW(
      validate_profile(broken([](auto& p) { p.bandwidth_efficiency = 1.5; })),
      std::invalid_argument);
  EXPECT_THROW(
      validate_profile(broken([](auto& p) { p.step_overhead_us = -1; })),
      std::invalid_argument);
  EXPECT_THROW(
      validate_profile(broken([](auto& p) { p.gpu_memory_utilization = 0; })),
      std::invalid_argument);
  EXPECT_THROW(
      validate_profile(broken([](auto& p) { p.gpu_memory_utilization = 1.1; })),
      std::invalid_argument);
  EXPECT_THROW(RooflineCostModel::from_profile(
                   broken([](auto& p) { p.peak_flops = 0; })),
               std::invalid_argument);
}

}  // namespace
}  // namespace infsim
