#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "infsim/cost_model.h"
#include "infsim/policy.h"
#include "infsim/request.h"
#include "infsim/scheduler.h"
#include "infsim/types.h"

namespace infsim {

struct SimConfig {
  SchedulerConfig scheduler;
  std::int32_t num_blocks = 0;
  std::int32_t block_size = 16;
};

/// What happened to one request. All times are simulated, from time 0.
/// See README, "Metric definitions".
struct RequestMetrics {
  RequestId id = 0;
  SimDuration arrival{0};
  SimDuration first_admission{0};  // start of its first prefill step
  SimDuration first_token{0};      // end of its first prefill step
  SimDuration finish{0};           // end of the step that emitted EOS
  SimDuration total_waiting{0};    // every waiting period, summed
  std::int32_t prompt_tokens = 0;
  std::int32_t output_tokens = 0;
  std::int32_t num_preemptions = 0;
};

/// One scheduler step.
struct StepRecord {
  SimDuration start{0};
  SimDuration duration{0};
  std::int32_t num_prefills = 0;
  std::int32_t num_decodes = 0;
  std::int32_t num_preempted = 0;
  std::int32_t num_finished = 0;
  std::int32_t prefill_tokens = 0;
  std::int64_t context_tokens = 0;
  std::int32_t used_blocks = 0;  // while the step runs
  std::int32_t total_blocks = 0;
};

struct SimulationResult {
  std::vector<RequestMetrics> requests;  // indexed by request id
  std::vector<StepRecord> steps;         // in time order
};

/// Runs one simulation from time 0 until every request has finished.
///
/// The simulator owns time and the hidden output lengths. Each iteration:
///  1. adds every request with arrival_time <= now (the scheduler only gets
///     its RequestInfo; requests arriving during a step join at the next
///     step boundary),
///  2. if nothing is waiting or running, jumps to the next arrival,
///  3. runs scheduler.step(now, oracle), where the oracle answers EOS from
///     the hidden true_output_length,
///  4. advances now by cost.step_time(plan) and records metrics.
///
/// The block manager and the scheduler are created inside the call, so each
/// run starts from fresh state. Pass fresh policy objects for each run.
///
/// @param workload Request ids must be 0..N-1 in order, arrival times
///        non-decreasing, and 1 <= true_output_length <= max_output_length.
/// @throws std::invalid_argument if the workload or config is invalid, or if
///         some request could never run (checked before the first step, via
///         validate_capacity on the workload's largest prompt and output).
/// @throws std::logic_error if the cost model returns a step time < 1 µs.
SimulationResult simulate(const SimConfig& cfg,
                          const std::vector<RequestSpec>& workload,
                          std::unique_ptr<AdmissionPolicy> admission,
                          std::unique_ptr<PreemptionPolicy> preemption,
                          const CostModel& cost);

}  // namespace infsim
