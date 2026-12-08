#include "infsim/scheduler.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "infsim/workload.h"

namespace infsim {
namespace {

using Ids = std::vector<RequestId>;

// The hidden output length must not be reachable from what the scheduler and
// its policies see.
template <class T>
concept HasTrueOutputLength = requires(const T& t) { t.true_output_length; };
static_assert(HasTrueOutputLength<RequestSpec>);
static_assert(!HasTrueOutputLength<RequestInfo>);
static_assert(!HasTrueOutputLength<Request>);

RequestInfo Info(RequestId id, std::int32_t prompt, std::int32_t max_output,
                 std::int64_t arrival_us = 0) {
  return RequestInfo{.id = id,
                     .arrival_time = SimDuration{arrival_us},
                     .prompt_length = prompt,
                     .max_output_length = max_output};
}

// Plays the simulator's role: owns the block manager and the hidden output
// lengths, and answers the scheduler's EOS questions.
class Sim {
 public:
  Sim(std::int32_t num_blocks, std::int32_t block_size,
      SchedulerConfig cfg = SchedulerConfig{},
      std::unique_ptr<AdmissionPolicy> admission =
          std::make_unique<FcfsAdmission>(),
      std::unique_ptr<PreemptionPolicy> preemption =
          std::make_unique<PreemptNewest>())
      : blocks(num_blocks, block_size),
        sched(cfg, blocks, std::move(admission), std::move(preemption)) {}

  // Adds a request whose true output length is `output`; its public cap is
  // `max_output` (defaults to the true length).
  void Add(RequestId id, std::int32_t prompt, std::int32_t output,
           std::int64_t arrival_us = 0, std::int32_t max_output = 0) {
    sched.add_request(
        Info(id, prompt, max_output > 0 ? max_output : output, arrival_us));
    true_output[id] = output;
  }

  StepPlan Step() {
    return sched.step(now, [this](RequestId id, std::int32_t generated) {
      return generated >= true_output.at(id);
    });
  }

  // Steps until something is preempted (at most 100 steps).
  StepPlan StepUntilPreemption() {
    StepPlan plan;
    for (int k = 0; k < 100 && plan.preempted.empty(); ++k) plan = Step();
    return plan;
  }

  Ids WaitingIds() const {
    Ids ids;
    for (const auto& r : sched.waiting()) ids.push_back(r.info.id);
    return ids;
  }
  Ids RunningIds() const {
    Ids ids;
    for (const auto& r : sched.running()) ids.push_back(r.info.id);
    return ids;
  }

  BlockManager blocks;
  Scheduler sched;
  SimDuration now{0};
  std::unordered_map<RequestId, std::int32_t> true_output;
};

// ---------------------------------------------------------------------------
// Test policies
// ---------------------------------------------------------------------------

class PreemptOldest final : public PreemptionPolicy {
 public:
  std::size_t pick_victim(const std::vector<Request>&) override { return 0; }
};

class PreemptOutOfRange final : public PreemptionPolicy {
 public:
  std::size_t pick_victim(const std::vector<Request>& running) override {
    return running.size();
  }
};

// Returns a fixed answer and records every context it is shown.
class ScriptedAdmission final : public AdmissionPolicy {
 public:
  explicit ScriptedAdmission(std::optional<std::size_t> answer)
      : answer_(answer) {}
  std::optional<std::size_t> next(const AdmissionContext& ctx,
                                  std::span<const Request>) override {
    seen.push_back(ctx);
    return answer_;
  }
  std::vector<AdmissionContext> seen;

 private:
  std::optional<std::size_t> answer_;
};

// Records contexts, then behaves like FCFS.
class RecordingFcfs final : public AdmissionPolicy {
 public:
  explicit RecordingFcfs(std::vector<AdmissionContext>* seen) : seen_(seen) {}
  std::optional<std::size_t> next(const AdmissionContext& ctx,
                                  std::span<const Request> waiting) override {
    seen_->push_back(ctx);
    return fcfs_.next(ctx, waiting);
  }

 private:
  std::vector<AdmissionContext>* seen_;
  FcfsAdmission fcfs_;
};

// ---------------------------------------------------------------------------
// Construction, capacity and add_request
// ---------------------------------------------------------------------------

TEST(SchedulerTest, StartsEmpty) {
  Sim sim(16, 4);
  EXPECT_FALSE(sim.sched.has_unfinished());
  EXPECT_TRUE(sim.sched.waiting().empty());
  EXPECT_TRUE(sim.sched.running().empty());
  EXPECT_TRUE(sim.sched.finished().empty());

  const StepPlan plan = sim.Step();  // nothing to do: a no-op
  EXPECT_TRUE(plan.prefill.empty());
  EXPECT_TRUE(plan.decode.empty());
}

TEST(SchedulerTest, ConstructorRejectsInvalidConfig) {
  BlockManager blocks(16, 4);
  EXPECT_THROW(Scheduler({.max_num_seqs = 0, .max_batched_tokens = 10}, blocks),
               std::invalid_argument);
  EXPECT_THROW(Scheduler({.max_num_seqs = 10, .max_batched_tokens = 9}, blocks),
               std::invalid_argument);
  EXPECT_NO_THROW(
      Scheduler({.max_num_seqs = 10, .max_batched_tokens = 10}, blocks));
}

TEST(SchedulerTest, ConstructorRejectsNullPolicies) {
  BlockManager blocks(16, 4);
  EXPECT_THROW(Scheduler(SchedulerConfig{}, blocks, nullptr),
               std::invalid_argument);
  EXPECT_THROW(Scheduler(SchedulerConfig{}, blocks,
                         std::make_unique<FcfsAdmission>(), nullptr),
               std::invalid_argument);
}

TEST(SchedulerTest, ValidateCapacityChecksTheWorstRequest) {
  BlockManager blocks(4, 4);  // 16 KV tokens
  const SchedulerConfig cfg{.max_num_seqs = 4, .max_batched_tokens = 20};

  // 10 + 7 - 1 = 16: exactly fits.
  EXPECT_NO_THROW(validate_capacity(cfg, blocks, 10, 7));
  // 10 + 8 - 1 = 17 > 16 KV tokens.
  EXPECT_THROW(validate_capacity(cfg, blocks, 10, 8), std::invalid_argument);
  // 15 + 7 - 1 = 21 > max_batched_tokens (and KV).
  BlockManager big(100, 4);
  EXPECT_THROW(validate_capacity(cfg, big, 15, 7), std::invalid_argument);
  EXPECT_NO_THROW(validate_capacity(cfg, big, 14, 7));  // 20: exactly fits

  EXPECT_THROW(validate_capacity(cfg, blocks, 0, 5), std::invalid_argument);
  EXPECT_THROW(validate_capacity(cfg, blocks, 5, 0), std::invalid_argument);
  EXPECT_THROW(validate_capacity({.max_num_seqs = 0}, blocks, 1, 1),
               std::invalid_argument);
}

TEST(SchedulerTest, ValidateCapacityMatchesTheWorkloadBounds) {
  WorkloadConfig wc;             // prompt_max 2048, max_tokens 512
  BlockManager blocks(160, 16);  // 2560 tokens >= 2048 + 512 - 1
  const SchedulerConfig cfg{.max_num_seqs = 64, .max_batched_tokens = 2559};
  ASSERT_NO_THROW(validate_capacity(cfg, blocks, wc.prompt_max, wc.max_tokens));

  // Then no generated request can be rejected mid-run.
  Scheduler s(cfg, blocks);
  for (const auto& spec : generate_workload(wc)) {
    ASSERT_NO_THROW(s.add_request(spec.info));
  }
}

TEST(SchedulerTest, AddRequestRejectsRequestsThatCanNeverRun) {
  BlockManager blocks(4, 4);  // 16 KV tokens
  Scheduler s({.max_num_seqs = 4, .max_batched_tokens = 20}, blocks);
  constexpr auto kMax = std::numeric_limits<std::int32_t>::max();

  EXPECT_THROW(s.add_request(Info(0, 0, 5)), std::invalid_argument);
  EXPECT_THROW(s.add_request(Info(0, 5, 0)), std::invalid_argument);
  EXPECT_THROW(s.add_request(Info(0, 15, 7)), std::invalid_argument);
  EXPECT_THROW(s.add_request(Info(0, 10, 8)), std::invalid_argument);
  EXPECT_THROW(s.add_request(Info(0, kMax, kMax)), std::invalid_argument);
  EXPECT_TRUE(s.waiting().empty());

  EXPECT_NO_THROW(s.add_request(Info(0, 10, 7)));
}

TEST(SchedulerTest, StepRejectsEmptyOracle) {
  BlockManager blocks(16, 4);
  Scheduler s(SchedulerConfig{}, blocks);
  EXPECT_THROW(s.step(SimDuration{0}, EosOracle{}), std::invalid_argument);
}

// ---------------------------------------------------------------------------
// Request lifecycle and EOS
// ---------------------------------------------------------------------------

TEST(SchedulerTest, SingleRequestPrefillsDecodesAndFinishes) {
  Sim sim(16, 4);
  sim.Add(0, 5, 3);

  StepPlan plan = sim.Step();  // prefill: produces token 1
  EXPECT_EQ(plan.prefill, Ids{0});
  EXPECT_EQ(plan.num_prefill_tokens, 5);
  EXPECT_TRUE(plan.decode.empty());
  EXPECT_EQ(plan.num_context_tokens, 0);  // prefills read no context
  EXPECT_EQ(sim.sched.running().front().generated, 1);
  EXPECT_EQ(sim.blocks.num_tokens(0), 5);  // prompt + generated - 1

  plan = sim.Step();  // decode: token 2
  EXPECT_EQ(plan.decode, Ids{0});
  EXPECT_EQ(plan.num_context_tokens, 6);  // prompt 5 + generated 1
  EXPECT_TRUE(plan.prefill.empty());
  EXPECT_EQ(sim.blocks.num_tokens(0), 6);

  plan = sim.Step();  // decode: token 3, EOS
  EXPECT_EQ(plan.finished, Ids{0});
  // Measured before the finished request released its 2 blocks.
  EXPECT_EQ(plan.num_used_blocks, 2);
  EXPECT_FALSE(sim.sched.has_unfinished());
  ASSERT_EQ(sim.sched.finished().size(), 1u);
  EXPECT_EQ(sim.sched.finished().front().generated, 3);
  EXPECT_FALSE(sim.blocks.has_allocation(0));
  EXPECT_EQ(sim.blocks.num_free_blocks(), 16);
}

TEST(SchedulerTest, OutputOfOneFinishesInPrefillStep) {
  Sim sim(16, 4);
  sim.Add(0, 5, 1);
  const StepPlan plan = sim.Step();
  EXPECT_EQ(plan.prefill, Ids{0});
  EXPECT_EQ(plan.finished, Ids{0});
  EXPECT_FALSE(sim.sched.has_unfinished());
}

TEST(SchedulerTest, EosBeforeMaxOutputFinishesEarly) {
  Sim sim(16, 4);
  sim.Add(0, 4, /*output=*/2, /*arrival_us=*/0, /*max_output=*/10);
  sim.Step();
  EXPECT_EQ(sim.Step().finished, Ids{0});
  EXPECT_EQ(sim.sched.finished().front().generated, 2);
}

TEST(SchedulerTest, MaxOutputStopsRequestWithoutEos) {
  BlockManager blocks(16, 4);
  Scheduler s(SchedulerConfig{}, blocks);
  s.add_request(Info(0, 4, 3));
  const auto never = [](RequestId, std::int32_t) { return false; };
  s.step(SimDuration{0}, never);
  s.step(SimDuration{0}, never);
  ASSERT_EQ(s.step(SimDuration{0}, never).finished, Ids{0});
  EXPECT_EQ(s.finished().front().generated, 3);
}

TEST(SchedulerTest, OracleIsAskedAboutEachNewToken) {
  BlockManager blocks(16, 4);
  Scheduler s(SchedulerConfig{}, blocks);
  s.add_request(Info(7, 4, 10));
  std::vector<std::pair<RequestId, std::int32_t>> asked;
  const auto oracle = [&](RequestId id, std::int32_t generated) {
    asked.emplace_back(id, generated);
    return generated == 2;
  };
  s.step(SimDuration{0}, oracle);
  s.step(SimDuration{0}, oracle);
  EXPECT_EQ(asked,
            (std::vector<std::pair<RequestId, std::int32_t>>{{7, 1}, {7, 2}}));
  EXPECT_FALSE(s.has_unfinished());
}

TEST(SchedulerTest, NeighboursFinishingTogetherAreAllRemoved) {
  Sim sim(16, 4);
  for (RequestId id = 0; id < 3; ++id) sim.Add(id, 2, 2);
  sim.Step();
  EXPECT_EQ(sim.Step().finished, (Ids{0, 1, 2}));
  EXPECT_TRUE(sim.sched.running().empty());
}

// ---------------------------------------------------------------------------
// FCFS admission
// ---------------------------------------------------------------------------

TEST(SchedulerTest, WaitingIsInArrivalOrderNotInsertionOrder) {
  Sim sim(16, 4);
  sim.Add(0, 1, 5, /*arrival_us=*/30);
  sim.Add(1, 1, 5, /*arrival_us=*/10);
  sim.Add(2, 1, 5, /*arrival_us=*/20);
  sim.Add(3, 1, 5, /*arrival_us=*/10);  // tie: lower id first
  EXPECT_EQ(sim.WaitingIds(), (Ids{1, 3, 2, 0}));
  EXPECT_EQ(sim.Step().prefill, (Ids{1, 3, 2, 0}));
}

TEST(SchedulerTest, AdmissionRespectsMaxNumSeqs) {
  Sim sim(100, 4, {.max_num_seqs = 2, .max_batched_tokens = 100});
  for (RequestId id = 0; id < 3; ++id) sim.Add(id, 4, 5);
  EXPECT_EQ(sim.Step().prefill, (Ids{0, 1}));
  EXPECT_TRUE(sim.Step().prefill.empty());  // batch still full
  EXPECT_EQ(sim.WaitingIds(), Ids{2});
}

TEST(SchedulerTest, FcfsStopsAtFirstRequestThatDoesNotFit) {
  Sim sim(100, 4, {.max_num_seqs = 8, .max_batched_tokens = 20});
  sim.Add(0, 15, 5);
  sim.Add(1, 8, 5);  // 15 + 8 > 20
  sim.Add(2, 1, 5);  // would fit, but must not skip ahead of 1
  const StepPlan plan = sim.Step();
  EXPECT_EQ(plan.prefill, Ids{0});
  EXPECT_EQ(plan.num_prefill_tokens, 15);
  EXPECT_EQ(sim.WaitingIds(), (Ids{1, 2}));
}

TEST(SchedulerTest, DecodesCountAgainstTokenBudget) {
  Sim sim(100, 4, {.max_num_seqs = 8, .max_batched_tokens = 10});
  sim.Add(0, 2, 5);
  sim.Add(1, 2, 5);
  sim.Step();        // both prefilled (4 tokens)
  sim.Add(2, 9, 2);  // 2 decodes + 9 > 10
  const StepPlan plan = sim.Step();
  EXPECT_EQ(plan.decode, (Ids{0, 1}));
  EXPECT_TRUE(plan.prefill.empty());
  EXPECT_EQ(sim.WaitingIds(), Ids{2});
}

TEST(SchedulerTest, AdmissionStopsWhenKvCacheIsFull) {
  Sim sim(4, 4);
  sim.Add(0, 12, 2);  // 3 blocks
  sim.Add(1, 5, 2);   // 2 blocks: only 1 left
  EXPECT_EQ(sim.Step().prefill, Ids{0});
  EXPECT_EQ(sim.WaitingIds(), Ids{1});
}

// ---------------------------------------------------------------------------
// Skip-ahead admission
// ---------------------------------------------------------------------------

TEST(SchedulerTest, SkipAheadAdmitsSmallerRequestsBehindABlockedOne) {
  Sim sim(100, 4, {.max_num_seqs = 8, .max_batched_tokens = 20},
          std::make_unique<SkipAheadAdmission>());
  sim.Add(0, 15, 5);
  sim.Add(1, 8, 5);  // does not fit after 0
  sim.Add(2, 3, 5);  // fits: skips ahead of 1
  sim.Add(3, 3, 5);  // 15 + 3 + 3 > 20: does not fit
  const StepPlan plan = sim.Step();
  EXPECT_EQ(plan.prefill, (Ids{0, 2}));
  EXPECT_EQ(sim.WaitingIds(), (Ids{1, 3}));  // still in arrival order
}

TEST(SchedulerTest, SkipAheadAdmitsNothingInAPreemptingStep) {
  Sim sim(4, 4, SchedulerConfig{}, std::make_unique<SkipAheadAdmission>());
  sim.Add(0, 4, 9);
  sim.Add(1, 4, 9);
  for (int k = 0; k < 5; ++k) sim.Step();  // both now hold 2 full blocks
  sim.Add(2, 1, 1, /*arrival_us=*/1);      // needs 1 block

  // 0 needs a block: 1 is preempted, 0 takes one of its two blocks. One block
  // is free and 2 would fit, but nothing is admitted in a preempting step.
  StepPlan plan = sim.Step();
  ASSERT_EQ(plan.preempted, Ids{1});
  EXPECT_TRUE(plan.prefill.empty());
  EXPECT_EQ(sim.WaitingIds(), (Ids{1, 2}));

  // Next step: 1 (9 tokens, 3 blocks) does not fit; 2 skips ahead of it.
  plan = sim.Step();
  EXPECT_EQ(plan.prefill, Ids{2});
}

// ---------------------------------------------------------------------------
// The mechanism enforces the policy's picks
// ---------------------------------------------------------------------------

TEST(SchedulerTest, AdmissionContextReflectsTheStep) {
  std::vector<AdmissionContext> seen;
  Sim sim(10, 4, {.max_num_seqs = 3, .max_batched_tokens = 50},
          std::make_unique<RecordingFcfs>(&seen));
  sim.Add(0, 4, 5);
  sim.Add(1, 4, 5);
  sim.now = SimDuration{123};
  sim.Step();

  ASSERT_EQ(seen.size(), 2u);  // asked once per pick; waiting then empty
  EXPECT_EQ(seen[0].now, SimDuration{123});
  EXPECT_EQ(seen[0].free_blocks, 10);
  EXPECT_EQ(seen[0].total_blocks, 10);
  EXPECT_EQ(seen[0].block_size, 4);
  EXPECT_EQ(seen[0].token_budget, 50);
  EXPECT_EQ(seen[0].seq_budget, 3);
  EXPECT_TRUE(seen[0].engine_idle);
  EXPECT_FALSE(seen[0].preempted_this_step);
  // After admitting request 0 (4 tokens, 1 block):
  EXPECT_EQ(seen[1].free_blocks, 9);
  EXPECT_EQ(seen[1].token_budget, 46);
  EXPECT_EQ(seen[1].seq_budget, 2);
  EXPECT_FALSE(seen[1].engine_idle);

  // Next step: two decodes come off the token budget first.
  seen.clear();
  sim.Add(2, 4, 5);
  sim.Step();
  ASSERT_FALSE(seen.empty());
  EXPECT_EQ(seen[0].token_budget, 48);
  EXPECT_EQ(seen[0].seq_budget, 1);
}

TEST(SchedulerTest, PickOutOfRangeThrows) {
  Sim sim(16, 4, SchedulerConfig{}, std::make_unique<ScriptedAdmission>(5));
  sim.Add(0, 4, 5);
  EXPECT_THROW(sim.Step(), std::logic_error);
}

TEST(SchedulerTest, PickThatExceedsTokenBudgetThrows) {
  Sim sim(100, 4, {.max_num_seqs = 8, .max_batched_tokens = 10},
          std::make_unique<ScriptedAdmission>(0));
  sim.Add(0, 6, 2);
  sim.Add(1, 6, 2);  // second pick: 6 + 6 > 10
  EXPECT_THROW(sim.Step(), std::logic_error);
}

TEST(SchedulerTest, PickWithNoFreeSeatThrows) {
  Sim sim(100, 4, {.max_num_seqs = 1, .max_batched_tokens = 100},
          std::make_unique<ScriptedAdmission>(0));
  sim.Add(0, 2, 5);
  sim.Add(1, 2, 5);  // tiny, but the only seat is taken
  EXPECT_THROW(sim.Step(), std::logic_error);
}

TEST(SchedulerTest, PickWithoutEnoughFreeBlocksThrows) {
  Sim sim(4, 4, {.max_num_seqs = 8, .max_batched_tokens = 100},
          std::make_unique<ScriptedAdmission>(0));
  sim.Add(0, 12, 2);  // 3 blocks
  sim.Add(1, 5, 2);   // 2 blocks: only 1 left
  EXPECT_THROW(sim.Step(), std::logic_error);
}

TEST(SchedulerTest, IdleGuardThrowsWhenPolicyNeverAdmits) {
  Sim sim(16, 4, SchedulerConfig{},
          std::make_unique<ScriptedAdmission>(std::nullopt));
  sim.Add(0, 4, 5);
  EXPECT_THROW(sim.Step(), std::logic_error);
}

// ---------------------------------------------------------------------------
// Preemption (recompute)
// ---------------------------------------------------------------------------

TEST(SchedulerTest, PreemptsNewestAndRequeuesItByArrival) {
  Sim sim(4, 4);  // 16 KV tokens
  sim.Add(0, 4, 9);
  sim.Add(1, 4, 9);

  const StepPlan plan = sim.StepUntilPreemption();
  EXPECT_EQ(plan.preempted, Ids{1});
  EXPECT_EQ(plan.decode, Ids{0});
  EXPECT_TRUE(plan.prefill.empty());  // FCFS: no admission when preempting
  EXPECT_FALSE(sim.blocks.has_allocation(1));
  EXPECT_EQ(sim.RunningIds(), Ids{0});

  // A later arrival queues behind the preempted request.
  sim.Add(2, 1, 1, /*arrival_us=*/1);
  EXPECT_EQ(sim.WaitingIds(), (Ids{1, 2}));
  EXPECT_EQ(sim.sched.waiting().front().num_preemptions, 1);
}

TEST(SchedulerTest, PreemptedRequestRecomputesPromptAndGenerated) {
  Sim sim(4, 4);
  sim.Add(0, 4, 9);
  sim.Add(1, 4, 9);
  sim.StepUntilPreemption();
  const std::int32_t generated = sim.sched.waiting().front().generated;
  ASSERT_GT(generated, 0);

  StepPlan plan;
  for (int k = 0; k < 100 && plan.prefill.empty(); ++k) plan = sim.Step();
  EXPECT_EQ(plan.prefill, Ids{1});
  EXPECT_EQ(plan.num_prefill_tokens, 4 + generated);
}

TEST(SchedulerTest, NewestRequestCanPreemptItself) {
  Sim sim(2, 4);     // 8 KV tokens
  sim.Add(0, 3, 6);  // 1 block, room for one more token
  sim.Add(1, 4, 5);  // 1 full block; cache now full
  sim.Step();
  // 0 decodes into its own block. 1 needs a new block, and the newest
  // running request (the victim) is 1 itself.
  const StepPlan plan = sim.Step();
  EXPECT_EQ(plan.decode, Ids{0});
  EXPECT_EQ(plan.preempted, Ids{1});
  EXPECT_EQ(sim.RunningIds(), Ids{0});
  EXPECT_EQ(sim.WaitingIds(), Ids{1});
}

TEST(SchedulerTest, VictimThatAlreadyDecodedHasItsDecodeUndone) {
  Sim sim(3, 4, SchedulerConfig{}, std::make_unique<FcfsAdmission>(),
          std::make_unique<PreemptOldest>());
  sim.Add(0, 5, 8);  // 2 blocks, room in the second
  sim.Add(1, 4, 8);  // 1 full block; cache now full
  sim.Step();

  // 0 decodes first. 1 then needs a block, and the oldest (0) is evicted
  // although it already decoded: that decode must be undone.
  const StepPlan plan = sim.Step();
  EXPECT_EQ(plan.preempted, Ids{0});
  EXPECT_EQ(plan.decode, Ids{1});
  EXPECT_EQ(sim.RunningIds(), Ids{1});
  EXPECT_FALSE(sim.blocks.has_allocation(0));
  EXPECT_EQ(sim.sched.waiting().front().generated, 1);  // its prefill token
  // Only 1's decode counts: 0's was undone. 1 read prompt 4 + generated 1.
  EXPECT_EQ(plan.num_context_tokens, 5);
  const Request& r1 = sim.sched.running().front();
  EXPECT_EQ(sim.blocks.num_tokens(1), r1.info.prompt_length + r1.generated - 1);
}

TEST(SchedulerTest, OutOfRangeVictimThrows) {
  Sim sim(2, 2, SchedulerConfig{}, std::make_unique<FcfsAdmission>(),
          std::make_unique<PreemptOutOfRange>());
  sim.Add(0, 2, 3);
  sim.Add(1, 2, 3);
  sim.Step();
  EXPECT_THROW(sim.Step(), std::logic_error);
}

// ---------------------------------------------------------------------------
// Randomized invariants, for several policy combinations
// ---------------------------------------------------------------------------

struct PolicyCase {
  std::string name;
  std::unique_ptr<AdmissionPolicy> (*admission)();
  std::unique_ptr<PreemptionPolicy> (*preemption)();
};

class SchedulerRandomTest : public ::testing::TestWithParam<PolicyCase> {};

// Runs full workloads on a small cache (so preemption is frequent) and checks
// after every step that:
//   - each running request's KV holds prompt + generated - 1 tokens,
//   - waiting stays in arrival order,
//   - a step's prefill / decode / preempted sets are disjoint,
// and at the end that every request finished at its true output length and
// every block was returned.
TEST_P(SchedulerRandomTest, RunsEveryRequestToCompletion) {
  for (std::uint64_t seed = 0; seed < 10; ++seed) {
    WorkloadConfig wc;
    wc.seed = seed;
    wc.num_requests = 300;
    wc.prompt_max = 200;
    wc.max_tokens = 100;
    wc.context_length = 300;

    BlockManager blocks(40, 8);  // 320 KV tokens
    const SchedulerConfig cfg{.max_num_seqs = 16, .max_batched_tokens = 512};
    ASSERT_NO_THROW(
        validate_capacity(cfg, blocks, wc.prompt_max, wc.max_tokens));
    // A fresh policy per run, as the policy contract requires.
    Scheduler s(cfg, blocks, GetParam().admission(), GetParam().preemption());

    std::unordered_map<RequestId, std::int32_t> true_output;
    for (const auto& spec : generate_workload(wc)) {
      s.add_request(spec.info);
      true_output[spec.info.id] = spec.true_output_length;
    }
    const EosOracle oracle = [&](RequestId id, std::int32_t generated) {
      return generated >= true_output.at(id);
    };

    int steps = 0;
    while (s.has_unfinished()) {
      const StepPlan plan = s.step(SimDuration{steps}, oracle);
      ASSERT_LT(++steps, 1'000'000) << "no progress, seed " << seed;

      for (const auto& r : s.running()) {
        ASSERT_EQ(blocks.num_tokens(r.info.id),
                  r.info.prompt_length + r.generated - 1);
      }
      ASSERT_TRUE(
          std::is_sorted(s.waiting().begin(), s.waiting().end(),
                         [](const Request& a, const Request& b) {
                           return std::tie(a.info.arrival_time, a.info.id) <
                                  std::tie(b.info.arrival_time, b.info.id);
                         }));
      std::set<RequestId> seen;
      for (const Ids* ids : {&plan.prefill, &plan.decode, &plan.preempted}) {
        for (RequestId id : *ids) ASSERT_TRUE(seen.insert(id).second);
      }
    }

    ASSERT_EQ(s.finished().size(), 300u);
    for (const auto& r : s.finished()) {
      ASSERT_EQ(r.generated, true_output.at(r.info.id));
    }
    ASSERT_EQ(blocks.num_free_blocks(), blocks.num_total_blocks());
  }
}

INSTANTIATE_TEST_SUITE_P(
    Policies, SchedulerRandomTest,
    ::testing::Values(PolicyCase{"FcfsNewest",
                                 []() -> std::unique_ptr<AdmissionPolicy> {
                                   return std::make_unique<FcfsAdmission>();
                                 },
                                 []() -> std::unique_ptr<PreemptionPolicy> {
                                   return std::make_unique<PreemptNewest>();
                                 }},
                      PolicyCase{
                          "SkipAheadNewest",
                          []() -> std::unique_ptr<AdmissionPolicy> {
                            return std::make_unique<SkipAheadAdmission>();
                          },
                          []() -> std::unique_ptr<PreemptionPolicy> {
                            return std::make_unique<PreemptNewest>();
                          }},
                      PolicyCase{"FcfsOldest",
                                 []() -> std::unique_ptr<AdmissionPolicy> {
                                   return std::make_unique<FcfsAdmission>();
                                 },
                                 []() -> std::unique_ptr<PreemptionPolicy> {
                                   return std::make_unique<PreemptOldest>();
                                 }}),
    [](const ::testing::TestParamInfo<PolicyCase>& info) {
      return info.param.name;
    });

}  // namespace
}  // namespace infsim
