#include "infsim/simulator.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>

#include "infsim/block_manager.h"

namespace infsim {
namespace {

constexpr SimDuration kUnset{-1};

void validate_workload(const std::vector<RequestSpec>& workload) {
  for (std::size_t i = 0; i < workload.size(); ++i) {
    const RequestSpec& spec = workload[i];
    const std::string where = "workload[" + std::to_string(i) + "]";
    if (spec.info.id != static_cast<RequestId>(i)) {
      throw std::invalid_argument(where + ": ids must be 0..N-1 in order");
    }
    if (i > 0 && spec.info.arrival_time < workload[i - 1].info.arrival_time) {
      throw std::invalid_argument(where +
                                  ": arrival times must be non-decreasing");
    }
    if (spec.true_output_length < 1 ||
        spec.true_output_length > spec.info.max_output_length) {
      throw std::invalid_argument(
          where + ": need 1 <= true_output_length <= max_output_length");
    }
  }
}

}  // namespace

SimulationResult simulate(const SimConfig& cfg,
                          const std::vector<RequestSpec>& workload,
                          std::unique_ptr<AdmissionPolicy> admission,
                          std::unique_ptr<PreemptionPolicy> preemption,
                          const CostModel& cost) {
  validate_workload(workload);

  // Destroyed in reverse order: the scheduler goes before the block manager
  // it references.
  BlockManager blocks(cfg.num_blocks, cfg.block_size);
  Scheduler scheduler(cfg.scheduler, blocks, std::move(admission),
                      std::move(preemption));

  // Check every request up front, so add_request cannot throw mid-run.
  if (!workload.empty()) {
    std::int32_t max_prompt = 0;
    std::int32_t max_output = 0;
    for (const RequestSpec& spec : workload) {
      max_prompt = std::max(max_prompt, spec.info.prompt_length);
      max_output = std::max(max_output, spec.info.max_output_length);
    }
    validate_capacity(cfg.scheduler, blocks, max_prompt, max_output);
  }

  // The hidden lengths never leave this function: the scheduler only gets
  // yes/no answers about one token at a time.
  std::vector<std::int32_t> true_output(workload.size());
  for (const RequestSpec& spec : workload) {
    true_output[static_cast<std::size_t>(spec.info.id)] =
        spec.true_output_length;
  }
  const EosOracle emits_eos = [&true_output](RequestId id,
                                             std::int32_t generated) {
    return generated >= true_output[static_cast<std::size_t>(id)];
  };

  SimulationResult result;
  result.requests.resize(workload.size());
  std::vector<SimDuration> waiting_since(workload.size(), kUnset);
  for (const RequestSpec& spec : workload) {
    RequestMetrics& m = result.requests[static_cast<std::size_t>(spec.info.id)];
    m.id = spec.info.id;
    m.arrival = spec.info.arrival_time;
    m.prompt_tokens = spec.info.prompt_length;
    m.first_admission = m.first_token = m.finish = kUnset;
  }
  const auto metrics = [&result](RequestId id) -> RequestMetrics& {
    return result.requests[static_cast<std::size_t>(id)];
  };

  SimDuration now{0};
  std::size_t next = 0;  // next arrival in the workload
  while (next < workload.size() || scheduler.has_unfinished()) {
    while (next < workload.size() && workload[next].info.arrival_time <= now) {
      const RequestInfo& info = workload[next].info;
      scheduler.add_request(info);
      waiting_since[static_cast<std::size_t>(info.id)] = info.arrival_time;
      ++next;
    }
    if (!scheduler.has_unfinished()) {
      now = workload[next].info.arrival_time;  // jump over idle time
      continue;
    }

    const StepPlan plan = scheduler.step(now, emits_eos);
    const SimDuration duration = cost.step_time(plan);
    if (duration < SimDuration{1}) {
      throw std::logic_error("cost model: step time must be >= 1 us");
    }
    const SimDuration end = now + duration;

    // Preempted requests stopped running when this step started. Handle them
    // before prefills, in case a policy readmits one in the same step.
    for (RequestId id : plan.preempted) {
      ++metrics(id).num_preemptions;
      waiting_since[static_cast<std::size_t>(id)] = now;
    }
    for (RequestId id : plan.prefill) {
      RequestMetrics& m = metrics(id);
      m.total_waiting += now - waiting_since[static_cast<std::size_t>(id)];
      // A recompute prefill must not overwrite the first admission or token.
      if (m.first_admission == kUnset) m.first_admission = now;
      if (m.first_token == kUnset) m.first_token = end;
    }
    for (RequestId id : plan.finished) metrics(id).finish = end;

    result.steps.push_back(StepRecord{
        .start = now,
        .duration = duration,
        .num_prefills = static_cast<std::int32_t>(plan.prefill.size()),
        .num_decodes = static_cast<std::int32_t>(plan.decode.size()),
        .num_preempted = static_cast<std::int32_t>(plan.preempted.size()),
        .num_finished = static_cast<std::int32_t>(plan.finished.size()),
        .prefill_tokens = plan.num_prefill_tokens,
        .context_tokens = plan.num_context_tokens,
        .used_blocks = plan.num_used_blocks,
        .total_blocks = blocks.num_total_blocks(),
    });
    now = end;
  }

  for (const Request& r : scheduler.finished()) {
    metrics(r.info.id).output_tokens = r.generated;
  }
  return result;
}

}  // namespace infsim
