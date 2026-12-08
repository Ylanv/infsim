#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "infsim/block_manager.h"
#include "infsim/policy.h"
#include "infsim/request.h"
#include "infsim/types.h"

namespace infsim {

struct SchedulerConfig {
  std::int32_t max_num_seqs = 256;         // max requests in the running batch
  std::int32_t max_batched_tokens = 4096;  // max tokens processed per step
};

/// What happened during one step.
struct StepPlan {
  std::vector<RequestId> prefill;       // admitted this step (incl. recomputes)
  std::vector<RequestId> decode;        // decoded one token this step
  std::vector<RequestId> preempted;     // freed and put back into waiting
  std::vector<RequestId> finished;      // emitted EOS or hit max_output_length
  std::int32_t num_prefill_tokens = 0;  // sum of prefill lengths (cost model)
  // Sum over this step's decodes of the tokens whose KV each decode reads:
  // prompt + generated (every earlier token plus the one just appended).
  std::int64_t num_context_tokens = 0;
  // KV blocks in use while the step runs: after admission, before finished
  // requests release theirs (for time-weighted utilization).
  std::int32_t num_used_blocks = 0;
};

/// Answers "did request `id` emit EOS with its `generated`-th token?". This is
/// the model's job, so the simulator, which holds the hidden output lengths,
/// supplies it; the scheduler never learns those lengths.
using EosOracle = std::function<bool(RequestId id, std::int32_t generated)>;

/// Checks, before a run, that every request a workload can produce is
/// schedulable: one with prompt_length <= max_prompt and max_output_length
/// <= max_output. Calling this up front means add_request cannot throw
/// halfway through a long simulation.
/// @throws std::invalid_argument if a bound is < 1, or if the largest prefill
///         (max_prompt + max_output - 1 tokens) exceeds max_batched_tokens or
///         the whole KV cache.
void validate_capacity(const SchedulerConfig& cfg, const BlockManager& blocks,
                       std::int32_t max_prompt, std::int32_t max_output);

/// Continuous-batching scheduler with recompute preemption and pluggable
/// admission / preemption policies. It has no clock: the caller passes the
/// current time to step(), and decides how long a step takes.
///
/// KV model: a running request's KV cache holds prompt + generated - 1 tokens
/// (the newest token's KV is written by the next step). So a prefill of
/// prompt + generated tokens and a decode both produce one new token.
class Scheduler {
 public:
  /// @param blocks Not owned; must outlive the scheduler.
  /// @param admission Which waiting request to admit (default: FCFS).
  /// @param preemption Which running request to evict (default: newest).
  /// @throws std::invalid_argument if max_num_seqs < 1,
  ///         max_batched_tokens < max_num_seqs, or a policy is null.
  Scheduler(SchedulerConfig cfg, BlockManager& blocks,
            std::unique_ptr<AdmissionPolicy> admission =
                std::make_unique<FcfsAdmission>(),
            std::unique_ptr<PreemptionPolicy> preemption =
                std::make_unique<PreemptNewest>());

  /// Inserts a new request into waiting, at its arrival position.
  /// @throws std::invalid_argument if a length is < 1 or the request could
  ///         never run (see validate_capacity).
  void add_request(const RequestInfo& info);

  /// Runs one step at time `now`:
  ///  1. Decode every running request, oldest first. If append_token fails,
  ///     preempt the victim chosen by the preemption policy (free its blocks,
  ///     put it back into waiting) and retry. A request may preempt itself,
  ///     or one that already decoded this step (that decode is undone).
  ///  2. Ask the admission policy for requests one at a time until it
  ///     returns nullopt. For each pick, the scheduler checks that the index
  ///     is in range and that the request fits: a free seat (max_num_seqs),
  ///     its prefill within the tokens left (max_batched_tokens minus this
  ///     step's decodes and prefills), and enough free blocks.
  ///  3. Every running request gains one token. Those for which emits_eos()
  ///     is true, or that reach max_output_length, free their blocks and move
  ///     to finished.
  /// @throws std::invalid_argument if emits_eos is empty.
  /// @throws std::logic_error if a policy breaks its contract (bad index,
  ///         a request that does not fit), or if the engine is idle, requests
  ///         are waiting, and the admission policy admits none (the
  ///         simulation could never progress).
  StepPlan step(SimDuration now, const EosOracle& emits_eos);

  bool has_unfinished() const;  // anything waiting or running?

  /// In arrival order (arrival_time, then id).
  const std::vector<Request>& waiting() const { return waiting_; }
  /// In admission order; front() is the oldest.
  const std::vector<Request>& running() const { return running_; }
  /// In completion order.
  const std::vector<Request>& finished() const { return finished_; }

 private:
  void decode_running(StepPlan& plan);
  void admit_waiting(SimDuration now, StepPlan& plan);
  void finish_done(const EosOracle& emits_eos, StepPlan& plan);

  /// Inserts `r` into waiting_ at its arrival position.
  void enqueue(Request r);

  /// Frees running_[index], counts the preemption and moves it to waiting_.
  void preempt(std::size_t index, StepPlan& plan);

  SchedulerConfig cfg_;
  BlockManager& blocks_;
  std::unique_ptr<AdmissionPolicy> admission_;
  std::unique_ptr<PreemptionPolicy> preemption_;
  std::vector<Request> waiting_;
  std::vector<Request> running_;
  std::vector<Request> finished_;
};

}  // namespace infsim
