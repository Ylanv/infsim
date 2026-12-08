#include "infsim/workload.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace infsim {
namespace {

using std::chrono::microseconds;

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// Small default config so tests run fast.
WorkloadConfig SmallConfig() {
  WorkloadConfig cfg;
  cfg.num_requests = 200;
  return cfg;
}

// Asserts that validate_config throws std::invalid_argument and that the
// message starts with "<field>:".
void ExpectInvalid(const WorkloadConfig& cfg, const std::string& field) {
  try {
    validate_config(cfg);
    ADD_FAILURE() << "expected std::invalid_argument for " << field;
  } catch (const std::invalid_argument& e) {
    EXPECT_EQ(std::string(e.what()).rfind(field + ":", 0), 0u)
        << "message was: " << e.what();
  }
}

// ---------------------------------------------------------------------------
// validate_config
// ---------------------------------------------------------------------------

TEST(ValidateConfigTest, DefaultConfigIsValid) {
  EXPECT_NO_THROW(validate_config(WorkloadConfig{}));
}

struct InvalidCase {
  std::string name;
  std::function<void(WorkloadConfig&)> mutate;
  std::string field;
};

class ValidateConfigInvalidTest : public ::testing::TestWithParam<InvalidCase> {
};

TEST_P(ValidateConfigInvalidTest, Throws) {
  WorkloadConfig cfg;
  GetParam().mutate(cfg);
  ExpectInvalid(cfg, GetParam().field);
}

TEST_P(ValidateConfigInvalidTest, GenerateWorkloadAlsoThrows) {
  WorkloadConfig cfg;
  GetParam().mutate(cfg);
  EXPECT_THROW(generate_workload(cfg), std::invalid_argument);
}

INSTANTIATE_TEST_SUITE_P(
    AllFields, ValidateConfigInvalidTest,
    ::testing::Values(
        // Integer fields.
        InvalidCase{"ZeroRequests", [](auto& c) { c.num_requests = 0; },
                    "num_requests"},
        InvalidCase{"NegativeRequests", [](auto& c) { c.num_requests = -5; },
                    "num_requests"},
        InvalidCase{"ZeroPromptMin", [](auto& c) { c.prompt_min = 0; },
                    "prompt_min"},
        InvalidCase{"PromptMinAboveMax",
                    [](auto& c) {
                      c.prompt_min = 100;
                      c.prompt_max = 99;
                    },
                    "prompt_max"},
        InvalidCase{"ZeroMinTokens", [](auto& c) { c.min_tokens = 0; },
                    "min_tokens"},
        InvalidCase{"MinTokensAboveMax",
                    [](auto& c) {
                      c.min_tokens = 10;
                      c.max_tokens = 9;
                    },
                    "max_tokens"},
        InvalidCase{"ContextTooSmall",
                    [](auto& c) {
                      c.prompt_max = 2048;
                      c.max_tokens = 512;
                      c.context_length = 2559;
                    },
                    "context_length"},
        InvalidCase{"ContextSumWouldOverflowInt32",
                    [](auto& c) {
                      c.prompt_max = std::numeric_limits<std::int32_t>::max();
                      c.max_tokens = std::numeric_limits<std::int32_t>::max();
                      c.context_length =
                          std::numeric_limits<std::int32_t>::max();
                    },
                    "context_length"},
        // Arrival gap distribution.
        InvalidCase{"ExponentialZeroRate",
                    [](auto& c) { c.arrival_gap = Exponential{0.0}; },
                    "arrival_gap"},
        InvalidCase{"ExponentialNegativeRate",
                    [](auto& c) { c.arrival_gap = Exponential{-1.0}; },
                    "arrival_gap"},
        InvalidCase{"ExponentialNaNRate",
                    [](auto& c) { c.arrival_gap = Exponential{kNaN}; },
                    "arrival_gap"},
        InvalidCase{"ExponentialInfRate",
                    [](auto& c) { c.arrival_gap = Exponential{kInf}; },
                    "arrival_gap"},
        InvalidCase{"ConstantNegativeGap",
                    [](auto& c) { c.arrival_gap = Constant{-0.1}; },
                    "arrival_gap"},
        InvalidCase{"ConstantNaNGap",
                    [](auto& c) { c.arrival_gap = Constant{kNaN}; },
                    "arrival_gap"},
        // Length distributions.
        InvalidCase{"GammaZeroShape",
                    [](auto& c) { c.prompt_length = Gamma{0.0, 1.0}; },
                    "prompt_length"},
        InvalidCase{"GammaNegativeScale",
                    [](auto& c) { c.prompt_length = Gamma{1.0, -1.0}; },
                    "prompt_length"},
        InvalidCase{"GammaInfScale",
                    [](auto& c) { c.output_length = Gamma{1.0, kInf}; },
                    "output_length"},
        InvalidCase{"LogNormalNaNMu",
                    [](auto& c) { c.prompt_length = LogNormal{kNaN, 1.0}; },
                    "prompt_length"},
        InvalidCase{"LogNormalZeroSigma",
                    [](auto& c) { c.output_length = LogNormal{1.0, 0.0}; },
                    "output_length"},
        InvalidCase{"ConstantLengthBelowOne",
                    [](auto& c) { c.output_length = Constant{0.5}; },
                    "output_length"},
        InvalidCase{"ConstantLengthInf",
                    [](auto& c) { c.prompt_length = Constant{kInf}; },
                    "prompt_length"}),
    [](const ::testing::TestParamInfo<InvalidCase>& info) {
      return info.param.name;
    });

TEST(ValidateConfigTest, BoundaryValuesAreValid) {
  WorkloadConfig cfg;
  cfg.num_requests = 1;
  cfg.prompt_min = cfg.prompt_max = 1;
  cfg.min_tokens = cfg.max_tokens = 1;
  cfg.context_length = 2;  // exactly prompt_max + max_tokens
  cfg.arrival_gap = Constant{0.0};
  cfg.prompt_length = Constant{1.0};
  cfg.output_length = LogNormal{-3.0, 0.5};  // negative mu is fine
  EXPECT_NO_THROW(validate_config(cfg));
}

// ---------------------------------------------------------------------------
// generate_workload: structural guarantees
// ---------------------------------------------------------------------------

TEST(GenerateWorkloadTest, ReturnsRequestedCountWithSequentialIds) {
  const WorkloadConfig cfg = SmallConfig();
  const auto reqs = generate_workload(cfg);
  ASSERT_EQ(reqs.size(), static_cast<std::size_t>(cfg.num_requests));
  for (std::size_t i = 0; i < reqs.size(); ++i) {
    EXPECT_EQ(reqs[i].info.id, static_cast<RequestId>(i));
  }
}

TEST(GenerateWorkloadTest, ArrivalsAreSortedAndStrictlyPositive) {
  const auto reqs = generate_workload(SmallConfig());
  EXPECT_GT(reqs.front().info.arrival_time, microseconds{0});
  for (std::size_t i = 1; i < reqs.size(); ++i) {
    EXPECT_LE(reqs[i - 1].info.arrival_time, reqs[i].info.arrival_time)
        << "i=" << i;
  }
}

TEST(GenerateWorkloadTest, LengthsStayWithinBounds) {
  WorkloadConfig cfg = SmallConfig();
  cfg.num_requests = 2000;
  // Heavy-tailed distributions so both clamps are actually exercised.
  cfg.prompt_length = LogNormal{5.0, 2.0};
  cfg.output_length = LogNormal{4.0, 2.0};
  cfg.prompt_min = 16;
  cfg.prompt_max = 1024;
  cfg.min_tokens = 8;
  cfg.max_tokens = 256;

  bool hit_prompt_min = false, hit_prompt_max = false;
  for (const auto& r : generate_workload(cfg)) {
    ASSERT_GE(r.info.prompt_length, cfg.prompt_min);
    ASSERT_LE(r.info.prompt_length, cfg.prompt_max);
    ASSERT_GE(r.true_output_length, cfg.min_tokens);
    ASSERT_LE(r.true_output_length, cfg.max_tokens);
    hit_prompt_min |= r.info.prompt_length == cfg.prompt_min;
    hit_prompt_max |= r.info.prompt_length == cfg.prompt_max;
  }
  EXPECT_TRUE(hit_prompt_min);
  EXPECT_TRUE(hit_prompt_max);
}

TEST(GenerateWorkloadTest, MaxOutputLengthIsMaxTokens) {
  WorkloadConfig cfg = SmallConfig();
  cfg.max_tokens = 64;
  for (const auto& r : generate_workload(cfg)) {
    EXPECT_EQ(r.info.max_output_length, 64);
    EXPECT_LE(r.true_output_length, r.info.max_output_length);
  }
}

TEST(GenerateWorkloadTest, SingleRequest) {
  WorkloadConfig cfg;
  cfg.num_requests = 1;
  const auto reqs = generate_workload(cfg);
  ASSERT_EQ(reqs.size(), 1u);
  EXPECT_EQ(reqs[0].info.id, 0);
}

// ---------------------------------------------------------------------------
// generate_workload: Constant distributions give exact, predictable output
// ---------------------------------------------------------------------------

TEST(GenerateWorkloadTest, ConstantDistributionsAreExact) {
  WorkloadConfig cfg;
  cfg.num_requests = 5;
  cfg.arrival_gap = Constant{0.25};
  cfg.prompt_length = Constant{100.0};
  cfg.output_length = Constant{40.0};

  const auto reqs = generate_workload(cfg);
  ASSERT_EQ(reqs.size(), 5u);
  for (std::size_t i = 0; i < reqs.size(); ++i) {
    EXPECT_EQ(reqs[i].info.prompt_length, 100);
    EXPECT_EQ(reqs[i].true_output_length, 40);
    // First request arrives after one gap, not at t=0.
    EXPECT_EQ(reqs[i].info.arrival_time,
              microseconds{250'000 * static_cast<std::int64_t>(i + 1)});
  }
}

TEST(GenerateWorkloadTest, ConstantLengthIsRoundedToNearest) {
  WorkloadConfig cfg;
  cfg.num_requests = 1;
  cfg.prompt_length = Constant{10.4};
  cfg.output_length = Constant{10.6};
  const auto reqs = generate_workload(cfg);
  EXPECT_EQ(reqs[0].info.prompt_length, 10);
  EXPECT_EQ(reqs[0].true_output_length, 11);
}

TEST(GenerateWorkloadTest, ConstantLengthIsClampedToRange) {
  WorkloadConfig cfg;
  cfg.num_requests = 1;
  cfg.prompt_length = Constant{1e9};
  cfg.output_length = Constant{1.0};
  cfg.min_tokens = 5;
  const auto reqs = generate_workload(cfg);
  EXPECT_EQ(reqs[0].info.prompt_length, cfg.prompt_max);
  EXPECT_EQ(reqs[0].true_output_length, cfg.min_tokens);
}

TEST(GenerateWorkloadTest, ZeroGapPutsAllArrivalsAtZero) {
  WorkloadConfig cfg = SmallConfig();
  cfg.arrival_gap = Constant{0.0};
  for (const auto& r : generate_workload(cfg)) {
    EXPECT_EQ(r.info.arrival_time, microseconds{0});
  }
}

// ---------------------------------------------------------------------------
// Reproducibility and stream independence
// ---------------------------------------------------------------------------

bool SameRequest(const RequestSpec& a, const RequestSpec& b) {
  return a.info.id == b.info.id &&
         a.info.prompt_length == b.info.prompt_length &&
         a.true_output_length == b.true_output_length &&
         a.info.arrival_time == b.info.arrival_time &&
         a.info.max_output_length == b.info.max_output_length;
}

std::vector<std::int32_t> Prompts(const std::vector<RequestSpec>& v) {
  std::vector<std::int32_t> out;
  for (const auto& r : v) out.push_back(r.info.prompt_length);
  return out;
}
std::vector<std::int32_t> Outputs(const std::vector<RequestSpec>& v) {
  std::vector<std::int32_t> out;
  for (const auto& r : v) out.push_back(r.true_output_length);
  return out;
}
std::vector<microseconds> Arrivals(const std::vector<RequestSpec>& v) {
  std::vector<microseconds> out;
  for (const auto& r : v) out.push_back(r.info.arrival_time);
  return out;
}

TEST(GenerateWorkloadTest, SameConfigIsDeterministic) {
  const WorkloadConfig cfg = SmallConfig();
  const auto a = generate_workload(cfg);
  const auto b = generate_workload(cfg);
  ASSERT_EQ(a.size(), b.size());
  for (std::size_t i = 0; i < a.size(); ++i) {
    EXPECT_TRUE(SameRequest(a[i], b[i])) << "i=" << i;
  }
}

TEST(GenerateWorkloadTest, DifferentSeedsDiffer) {
  WorkloadConfig a = SmallConfig(), b = SmallConfig();
  a.seed = 1;
  b.seed = 2;
  const auto wa = generate_workload(a);
  const auto wb = generate_workload(b);
  EXPECT_NE(Prompts(wa), Prompts(wb));
  EXPECT_NE(Outputs(wa), Outputs(wb));
  EXPECT_NE(Arrivals(wa), Arrivals(wb));
}

TEST(GenerateWorkloadTest, ChangingPromptDistDoesNotAffectOtherStreams) {
  WorkloadConfig base = SmallConfig();
  WorkloadConfig changed = base;
  changed.prompt_length = LogNormal{5.0, 1.0};

  const auto a = generate_workload(base);
  const auto b = generate_workload(changed);
  EXPECT_NE(Prompts(a), Prompts(b));
  EXPECT_EQ(Outputs(a), Outputs(b));
  EXPECT_EQ(Arrivals(a), Arrivals(b));
}

TEST(GenerateWorkloadTest, ChangingArrivalDistDoesNotAffectLengths) {
  WorkloadConfig base = SmallConfig();
  WorkloadConfig changed = base;
  changed.arrival_gap = Exponential{10.0};

  const auto a = generate_workload(base);
  const auto b = generate_workload(changed);
  EXPECT_EQ(Prompts(a), Prompts(b));
  EXPECT_EQ(Outputs(a), Outputs(b));
  EXPECT_NE(Arrivals(a), Arrivals(b));
}

TEST(GenerateWorkloadTest, PrefixIsStableWhenAddingRequests) {
  WorkloadConfig small = SmallConfig();
  WorkloadConfig large = small;
  large.num_requests = small.num_requests * 2;

  const auto a = generate_workload(small);
  const auto b = generate_workload(large);
  for (std::size_t i = 0; i < a.size(); ++i) {
    EXPECT_TRUE(SameRequest(a[i], b[i])) << "i=" << i;
  }
}

TEST(GenerateWorkloadTest, AdjacentSeedsDoNotShareStreams) {
  // Seed s's output stream must not equal seed s+1's prompt stream. Use the
  // same distribution for both so a shared engine would give equal values.
  WorkloadConfig a = SmallConfig(), b = SmallConfig();
  a.prompt_length = a.output_length = b.prompt_length = b.output_length =
      Gamma{2.0, 100.0};
  a.max_tokens = b.max_tokens = 2048;
  a.context_length = b.context_length = 4096;
  a.seed = 42;
  b.seed = 43;
  EXPECT_NE(Outputs(generate_workload(a)), Prompts(generate_workload(b)));
}

// ---------------------------------------------------------------------------
// Arrival-time overflow
// ---------------------------------------------------------------------------

TEST(GenerateWorkloadTest, HugeConstantGapThrows) {
  WorkloadConfig cfg = SmallConfig();
  cfg.arrival_gap = Constant{1e16};  // 1e22 us: a single gap overflows
  EXPECT_THROW(generate_workload(cfg), std::invalid_argument);
}

TEST(GenerateWorkloadTest, RunningSumOverflowThrows) {
  WorkloadConfig cfg = SmallConfig();
  // One gap (~5.8e18 us) fits, but the sum of two does not.
  cfg.arrival_gap = Constant{5.8e12};
  try {
    generate_workload(cfg);
    ADD_FAILURE() << "expected std::invalid_argument";
  } catch (const std::invalid_argument& e) {
    EXPECT_EQ(std::string(e.what()).rfind("arrival_gap:", 0), 0u)
        << "message was: " << e.what();
  }
}

TEST(GenerateWorkloadTest, TinyExponentialRateThrows) {
  WorkloadConfig cfg = SmallConfig();
  cfg.arrival_gap = Exponential{1e-20};  // mean gap 1e20 s
  EXPECT_THROW(generate_workload(cfg), std::invalid_argument);
}

TEST(GenerateWorkloadTest, GapIsRoundedToNearestMicrosecond) {
  WorkloadConfig cfg;
  cfg.num_requests = 1;
  cfg.arrival_gap = Constant{0.9999996e-6};  // 0.9999996 us
  EXPECT_EQ(generate_workload(cfg)[0].info.arrival_time, microseconds{1});
}

// ---------------------------------------------------------------------------
// Statistical sanity (loose tolerances; catches swapped parameters etc.)
// ---------------------------------------------------------------------------

TEST(GenerateWorkloadStatsTest, MeansMatchDistributions) {
  WorkloadConfig cfg;
  cfg.num_requests = 20'000;
  cfg.arrival_gap = Exponential{4.0};        // mean gap 0.25 s
  cfg.prompt_length = Gamma{2.0, 50.0};      // mean 100, far from clamps
  cfg.output_length = LogNormal{3.0, 0.25};  // mean exp(3 + 0.03125)
  cfg.prompt_max = 2048;
  cfg.max_tokens = 512;

  const auto reqs = generate_workload(cfg);
  double prompt_sum = 0, output_sum = 0;
  for (const auto& r : reqs) {
    prompt_sum += r.info.prompt_length;
    output_sum += r.true_output_length;
  }
  const double n = static_cast<double>(reqs.size());
  const double mean_gap_s =
      std::chrono::duration<double>(reqs.back().info.arrival_time).count() / n;

  EXPECT_NEAR(prompt_sum / n, 100.0, 3.0);
  EXPECT_NEAR(output_sum / n, std::exp(3.0 + 0.25 * 0.25 / 2), 1.0);
  EXPECT_NEAR(mean_gap_s, 0.25, 0.01);
}

}  // namespace
}  // namespace infsim
