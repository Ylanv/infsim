#include "infsim/simulator.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "infsim/cost_model.h"
#include "infsim/metrics.h"
#include "infsim/workload.h"

namespace infsim {
namespace {

using std::chrono::microseconds;

// memory = 1000 + 1 * context, compute = 10 * tokens.
const RooflineCostModel kToyCost({.c0_us = 1000.0,
                                  .c_kv_us = 1.0,
                                  .c_flop_us = 10.0});

RequestSpec Spec(RequestId id, std::int32_t prompt, std::int32_t output,
                 std::int64_t arrival_us = 0, std::int32_t max_output = 0) {
  return RequestSpec{
      .info = {.id = id,
               .arrival_time = SimDuration{arrival_us},
               .prompt_length = prompt,
               .max_output_length = max_output > 0 ? max_output : output},
      .true_output_length = output};
}

SimConfig Config(std::int32_t num_blocks, std::int32_t block_size,
                 SchedulerConfig scheduler = SchedulerConfig{}) {
  return SimConfig{.scheduler = scheduler,
                   .num_blocks = num_blocks,
                   .block_size = block_size};
}

SimulationResult Simulate(const SimConfig& cfg,
                          const std::vector<RequestSpec>& workload,
                          const CostModel& cost = kToyCost,
                          std::unique_ptr<AdmissionPolicy> admission =
                              std::make_unique<FcfsAdmission>()) {
  return simulate(cfg, workload, std::move(admission),
                  std::make_unique<PreemptNewest>(), cost);
}

std::string RequestsCsv(const SimulationResult& r) {
  std::ostringstream os;
  write_requests_csv(os, r);
  return os.str();
}

std::string StepsCsv(const SimulationResult& r) {
  std::ostringstream os;
  write_steps_csv(os, r);
  return os.str();
}

// A contended workload: high arrival rate, small KV cache, so requests queue
// and get preempted.
std::vector<RequestSpec> BusyWorkload(std::uint64_t seed) {
  WorkloadConfig wc;
  wc.seed = seed;
  wc.num_requests = 400;
  wc.arrival_gap = Exponential{200.0};  // 200 requests/s
  wc.prompt_max = 400;
  wc.max_tokens = 200;
  wc.context_length = 600;
  return generate_workload(wc);
}

const SimConfig kBusyConfig =
    Config(60, 16, {.max_num_seqs = 32, .max_batched_tokens = 1024});

// ---------------------------------------------------------------------------
// Acceptance tests
// ---------------------------------------------------------------------------

TEST(SimulatorTest, OneRequestMatchesHandComputation) {
  // Prompt 150, 3 output tokens, arrives at 500 µs.
  //   idle until 500
  //   step 1 (prefill): max(1000, 10 * 150 = 1500)        = 1500 -> 2000
  //   step 2 (decode):  max(1000 + 151, 10 * 1 = 10)      = 1151 -> 3151
  //   step 3 (decode):  max(1000 + 152, 10)               = 1152 -> 4303
  const SimulationResult r = Simulate(Config(100, 4), {Spec(0, 150, 3, 500)});

  ASSERT_EQ(r.requests.size(), 1u);
  const RequestMetrics& m = r.requests[0];
  EXPECT_EQ(m.arrival, microseconds{500});
  EXPECT_EQ(m.first_admission, microseconds{500});
  EXPECT_EQ(m.first_token, microseconds{2000});
  EXPECT_EQ(m.finish, microseconds{4303});
  EXPECT_EQ(m.total_waiting, microseconds{0});
  EXPECT_EQ(m.output_tokens, 3);
  EXPECT_EQ(m.num_preemptions, 0);

  ASSERT_EQ(r.steps.size(), 3u);
  EXPECT_EQ(r.steps[0].duration, microseconds{1500});
  EXPECT_EQ(r.steps[1].duration, microseconds{1151});
  EXPECT_EQ(r.steps[2].duration, microseconds{1152});
  EXPECT_EQ(r.steps[1].context_tokens, 151);
  EXPECT_EQ(r.steps[0].used_blocks, 38);  // ceil(150 / 4)

  const Summary s = summarize(r);
  EXPECT_DOUBLE_EQ(s.ttft_us.p50, 1500);
  EXPECT_DOUBLE_EQ(s.e2e_us.p50, 3803);
  EXPECT_DOUBLE_EQ(s.tpot_us.p50, (4303.0 - 2000.0) / 2);
  EXPECT_EQ(s.window, microseconds{3803});

  EXPECT_EQ(RequestsCsv(r),
            "id,arrival_us,first_admission_us,first_token_us,finish_us,"
            "total_waiting_us,prompt_tokens,output_tokens,num_preemptions\n"
            "0,500,500,2000,4303,0,150,3,0\n");
}

TEST(SimulatorTest, ClockJumpsOverIdleGaps) {
  // Request 0 runs 0 -> 2011 µs; request 1 arrives much later.
  const SimulationResult r =
      Simulate(Config(100, 4), {Spec(0, 10, 2, 0), Spec(1, 10, 2, 1'000'000)});

  EXPECT_EQ(r.requests[0].finish, microseconds{2011});  // 1000 + 1011
  EXPECT_EQ(r.requests[1].first_admission, microseconds{1'000'000});
  EXPECT_EQ(r.requests[1].finish, microseconds{1'002'011});
  ASSERT_EQ(r.steps.size(), 4u);  // no steps spent idling
  EXPECT_EQ(r.steps[2].start, microseconds{1'000'000});

  const Summary s = summarize(r);
  EXPECT_NEAR(s.idle_fraction, 1.0 - 4022.0 / 1'002'011.0, 1e-12);
}

TEST(SimulatorTest, EveryRequestFinishesExactlyOnceWithItsTrueLength) {
  for (std::uint64_t seed = 0; seed < 5; ++seed) {
    const auto workload = BusyWorkload(seed);
    const SimulationResult r = Simulate(
        kBusyConfig, workload, RooflineCostModel::from_profile(gtx1660_1b()));

    std::int64_t finished = 0, preempted = 0;
    for (const StepRecord& step : r.steps) {
      finished += step.num_finished;
      preempted += step.num_preempted;
    }
    EXPECT_EQ(finished, static_cast<std::int64_t>(workload.size()));
    EXPECT_GT(preempted, 0) << "workload should be contended";

    std::int64_t preemptions = 0;
    for (const RequestSpec& spec : workload) {
      const RequestMetrics& m =
          r.requests[static_cast<std::size_t>(spec.info.id)];
      EXPECT_EQ(m.output_tokens, spec.true_output_length);
      EXPECT_LE(m.arrival, m.first_admission);
      EXPECT_LT(m.first_admission, m.first_token);
      EXPECT_LE(m.first_token, m.finish);
      EXPECT_GE(m.total_waiting, m.first_admission - m.arrival);
      preemptions += m.num_preemptions;
    }
    EXPECT_EQ(preemptions, preempted);
  }
}

TEST(SimulatorTest, NoUnsetTimestampReachesTheOutput) {
  // The simulator marks "not set yet" as -1 internally; every request
  // finishes, so no -1 (or any negative value) may reach the metrics or CSV.
  const SimulationResult r =
      Simulate(kBusyConfig, BusyWorkload(2),
               RooflineCostModel::from_profile(gtx1660_1b()));
  for (const RequestMetrics& m : r.requests) {
    EXPECT_GE(m.arrival.count(), 0);
    EXPECT_GE(m.first_admission.count(), 0);
    EXPECT_GE(m.first_token.count(), 0);
    EXPECT_GE(m.finish.count(), 0);
    EXPECT_GE(m.total_waiting.count(), 0);
  }
  EXPECT_EQ(RequestsCsv(r).find('-'), std::string::npos);
  EXPECT_EQ(StepsCsv(r).find('-'), std::string::npos);
}

TEST(SimulatorTest, ClockNeverGoesBackAndMemoryIsNeverExceeded) {
  const SimulationResult r =
      Simulate(kBusyConfig, BusyWorkload(1),
               RooflineCostModel::from_profile(gtx1660_1b()));
  ASSERT_FALSE(r.steps.empty());
  for (std::size_t i = 0; i < r.steps.size(); ++i) {
    const StepRecord& step = r.steps[i];
    EXPECT_GE(step.duration, microseconds{1});
    EXPECT_GE(step.used_blocks, 0);
    EXPECT_LE(step.used_blocks, step.total_blocks);
    if (i > 0) {
      const StepRecord& prev = r.steps[i - 1];
      EXPECT_GE(step.start, prev.start + prev.duration) << "step " << i;
    }
  }
}

TEST(SimulatorTest, SameConfigGivesByteIdenticalCsvs) {
  const RooflineCostModel cost = RooflineCostModel::from_profile(gtx1660_1b());
  const SimulationResult a = Simulate(kBusyConfig, BusyWorkload(3), cost);
  const SimulationResult b = Simulate(kBusyConfig, BusyWorkload(3), cost);
  EXPECT_EQ(RequestsCsv(a), RequestsCsv(b));
  EXPECT_EQ(StepsCsv(a), StepsCsv(b));

  const SimulationResult c = Simulate(kBusyConfig, BusyWorkload(4), cost);
  EXPECT_NE(RequestsCsv(a), RequestsCsv(c));
}

TEST(SimulatorTest, AdmissionPolicyChangesTheOutcome) {
  // 10 blocks of 4 tokens. Request 0 takes 5 blocks; request 1 needs 7 and
  // cannot fit beside it; request 2 needs 1.
  const std::vector<RequestSpec> workload = {Spec(0, 20, 10), Spec(1, 25, 2),
                                             Spec(2, 4, 2)};
  const SimulationResult fcfs = Simulate(Config(10, 4), workload);
  const SimulationResult skip =
      Simulate(Config(10, 4), workload, kToyCost,
               std::make_unique<SkipAheadAdmission>());

  // FCFS: 2 waits behind 1, which waits for 0 to finish.
  EXPECT_GT(fcfs.requests[2].first_admission, microseconds{0});
  // Skip-ahead: 2 is admitted at once, beside 0.
  EXPECT_EQ(skip.requests[2].first_admission, microseconds{0});
  EXPECT_LT(summarize(skip).ttft_us.mean, summarize(fcfs).ttft_us.mean);
}

// ---------------------------------------------------------------------------
// Waiting time with preemption
// ---------------------------------------------------------------------------

TEST(SimulatorTest, TotalWaitingCountsWaitingAfterPreemption) {
  // 16 KV tokens: two 4-token prompts with 9 outputs collide (see the
  // scheduler tests); request 1 is preempted once and later recomputed.
  const SimulationResult r =
      Simulate(Config(4, 4), {Spec(0, 4, 9), Spec(1, 4, 9)});

  const RequestMetrics& m0 = r.requests[0];
  const RequestMetrics& m1 = r.requests[1];
  EXPECT_EQ(m0.num_preemptions, 0);
  EXPECT_EQ(m0.total_waiting, microseconds{0});
  ASSERT_EQ(m1.num_preemptions, 1);

  std::size_t preempt = 0;
  while (r.steps[preempt].num_preempted == 0) ++preempt;
  std::size_t readmit = preempt + 1;
  while (r.steps[readmit].num_prefills == 0) ++readmit;
  EXPECT_EQ(m1.total_waiting,
            (m1.first_admission - m1.arrival) +
                (r.steps[readmit].start - r.steps[preempt].start));

  // The recompute did not overwrite the first admission or first token.
  EXPECT_EQ(m1.first_admission, microseconds{0});
  EXPECT_EQ(m1.first_token, r.steps[0].start + r.steps[0].duration);
  EXPECT_EQ(m1.output_tokens, 9);
}

// ---------------------------------------------------------------------------
// Validation
// ---------------------------------------------------------------------------

TEST(SimulatorTest, RejectsInvalidWorkloads) {
  const SimConfig cfg = Config(100, 4);
  EXPECT_THROW(Simulate(cfg, {Spec(1, 4, 2)}),
               std::invalid_argument);  // id != 0
  EXPECT_THROW(Simulate(cfg, {Spec(0, 4, 2, 10), Spec(1, 4, 2, 5)}),
               std::invalid_argument);  // arrivals go back
  EXPECT_THROW(Simulate(cfg, {Spec(0, 4, /*output=*/5, 0, /*max_output=*/3)}),
               std::invalid_argument);  // true > max
  EXPECT_THROW(Simulate(cfg, {Spec(0, 4, 0)}), std::invalid_argument);
}

TEST(SimulatorTest, RejectsUnschedulableWorkloadBeforeRunning) {
  // 4 blocks of 4 = 16 tokens; the second request needs 20 + 1 - 1 = 20.
  EXPECT_THROW(
      Simulate(Config(4, 4), {Spec(0, 4, 2), Spec(1, 20, 1, 1'000'000)}),
      std::invalid_argument);
}

class ZeroCost final : public CostModel {
 public:
  SimDuration step_time(const StepPlan&) const override {
    return SimDuration{0};
  }
};

TEST(SimulatorTest, RejectsCostModelThatStopsTheClock) {
  EXPECT_THROW(Simulate(Config(100, 4), {Spec(0, 4, 2)}, ZeroCost{}),
               std::logic_error);
}

TEST(SimulatorTest, EmptyWorkloadRunsNoSteps) {
  const SimulationResult r = Simulate(Config(100, 4), {});
  EXPECT_TRUE(r.requests.empty());
  EXPECT_TRUE(r.steps.empty());
}

// ---------------------------------------------------------------------------
// Metrics
// ---------------------------------------------------------------------------

TEST(MetricsTest, NearestRankPercentiles) {
  std::vector<double> v(100);
  std::iota(v.begin(), v.end(), 1.0);  // 1..100
  std::reverse(v.begin(), v.end());    // order must not matter
  EXPECT_EQ(percentile_nearest_rank(v, 50), 50);
  EXPECT_EQ(percentile_nearest_rank(v, 95), 95);
  EXPECT_EQ(percentile_nearest_rank(v, 99), 99);
  EXPECT_EQ(percentile_nearest_rank(v, 100), 100);
  EXPECT_EQ(percentile_nearest_rank(v, 0.5), 1);

  EXPECT_EQ(percentile_nearest_rank({7.0}, 99), 7);
  EXPECT_EQ(percentile_nearest_rank({1, 2, 3, 4}, 50), 2);  // rank 2
  EXPECT_EQ(percentile_nearest_rank({1, 2, 3, 4}, 51), 3);  // rank 3

  EXPECT_THROW(percentile_nearest_rank({}, 50), std::invalid_argument);
  EXPECT_THROW(percentile_nearest_rank({1}, 0), std::invalid_argument);
  EXPECT_THROW(percentile_nearest_rank({1}, 101), std::invalid_argument);
}

TEST(MetricsTest, UtilizationAndBatchAreWeightedByStepDuration) {
  // One 100 µs step at 90 % with batch 8, nine 10 µs steps at 10 % with
  // batch 1: a plain average would give 18 % and 1.7.
  SimulationResult r;
  r.requests.push_back(RequestMetrics{.finish = microseconds{190}});
  r.steps.push_back(StepRecord{.duration = microseconds{100},
                               .num_decodes = 8,
                               .used_blocks = 9,
                               .total_blocks = 10});
  for (int i = 0; i < 9; ++i) {
    r.steps.push_back(StepRecord{.duration = microseconds{10},
                                 .num_decodes = 1,
                                 .used_blocks = 1,
                                 .total_blocks = 10});
  }
  const Summary s = summarize(r);
  EXPECT_NEAR(s.kv_utilization, 99.0 / 190.0, 1e-12);  // 52 %
  EXPECT_NEAR(s.mean_batch_size, 890.0 / 190.0, 1e-12);
  EXPECT_NEAR(s.idle_fraction, 0.0, 1e-12);
}

TEST(MetricsTest, LatencyDefinitionsAndThroughput) {
  SimulationResult r;
  r.requests.push_back(RequestMetrics{.id = 0,
                                      .arrival = microseconds{0},
                                      .first_admission = microseconds{10},
                                      .first_token = microseconds{20},
                                      .finish = microseconds{120},
                                      .total_waiting = microseconds{30},
                                      .output_tokens = 11});
  // An output of 1 token has no TPOT.
  r.requests.push_back(RequestMetrics{.id = 1,
                                      .arrival = microseconds{500'000},
                                      .first_admission = microseconds{500'000},
                                      .first_token = microseconds{500'050},
                                      .finish = microseconds{500'050},
                                      .output_tokens = 1});
  const Summary s = summarize(r);
  EXPECT_EQ(s.tpot_us.count, 1u);
  EXPECT_DOUBLE_EQ(s.tpot_us.mean, 10.0);  // (120 - 20) / (11 - 1)
  EXPECT_EQ(s.ttft_us.count, 2u);
  EXPECT_DOUBLE_EQ(s.ttft_us.mean, (20.0 + 50.0) / 2);
  EXPECT_DOUBLE_EQ(s.queueing_us.mean, 5.0);  // (10 + 0) / 2
  EXPECT_DOUBLE_EQ(s.waiting_us.p99, 30.0);
  EXPECT_DOUBLE_EQ(s.e2e_us.p99, 120.0);

  // Window: first arrival (0) to last finish (0.50005 s); 12 output tokens.
  EXPECT_EQ(s.window, microseconds{500'050});
  EXPECT_EQ(s.output_tokens, 12);
  EXPECT_NEAR(s.tokens_per_s, 12 / 0.50005, 1e-9);
  EXPECT_NEAR(s.requests_per_s, 2 / 0.50005, 1e-9);
}

}  // namespace
}  // namespace infsim
