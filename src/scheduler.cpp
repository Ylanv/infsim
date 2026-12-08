#include "infsim/scheduler.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace infsim {
namespace {

void validate_config(const SchedulerConfig& cfg) {
  if (cfg.max_num_seqs < 1) {
    throw std::invalid_argument("max_num_seqs: must be >= 1");
  }
  if (cfg.max_batched_tokens < cfg.max_num_seqs) {
    throw std::invalid_argument("max_batched_tokens: must be >= max_num_seqs");
  }
}

/// Throws std::invalid_argument("<where>: <what>") unless a request with this
/// prompt and output cap can always run, even when preempted just before its
/// last token (a prefill of prompt + max_output - 1 tokens).
void require_schedulable(const SchedulerConfig& cfg, const BlockManager& blocks,
                         std::int32_t prompt, std::int32_t max_output,
                         const std::string& where) {
  if (prompt < 1 || max_output < 1) {
    throw std::invalid_argument(where + ": prompt and max output must be >= 1");
  }
  // Sum in 64 bits so huge lengths cannot overflow before the comparison.
  const std::int64_t largest_prefill =
      std::int64_t{prompt} + std::int64_t{max_output} - 1;
  if (largest_prefill > cfg.max_batched_tokens) {
    throw std::invalid_argument(where +
                                ": largest prefill exceeds max_batched_tokens");
  }
  // Safe narrowing: largest_prefill <= max_batched_tokens, an int32.
  if (blocks.blocks_needed(static_cast<std::int32_t>(largest_prefill)) >
      blocks.num_total_blocks()) {
    throw std::invalid_argument(where +
                                ": largest prefill does not fit in KV cache");
  }
}

bool arrives_before(const Request& a, const Request& b) {
  return std::tie(a.info.arrival_time, a.info.id) <
         std::tie(b.info.arrival_time, b.info.id);
}

}  // namespace

void validate_capacity(const SchedulerConfig& cfg, const BlockManager& blocks,
                       std::int32_t max_prompt, std::int32_t max_output) {
  validate_config(cfg);
  require_schedulable(cfg, blocks, max_prompt, max_output, "capacity");
}

Scheduler::Scheduler(SchedulerConfig cfg, BlockManager& blocks,
                     std::unique_ptr<AdmissionPolicy> admission,
                     std::unique_ptr<PreemptionPolicy> preemption)
    : cfg_(cfg),
      blocks_(blocks),
      admission_(std::move(admission)),
      preemption_(std::move(preemption)) {
  validate_config(cfg_);
  if (!admission_) {
    throw std::invalid_argument("admission: policy must not be null");
  }
  if (!preemption_) {
    throw std::invalid_argument("preemption: policy must not be null");
  }
}

void Scheduler::add_request(const RequestInfo& info) {
  require_schedulable(cfg_, blocks_, info.prompt_length, info.max_output_length,
                      "request " + std::to_string(info.id));
  enqueue(Request{.info = info});
}

StepPlan Scheduler::step(SimDuration now, const EosOracle& emits_eos) {
  if (!emits_eos) {
    throw std::invalid_argument("emits_eos: must not be empty");
  }
  StepPlan plan;
  decode_running(plan);
  admit_waiting(now, plan);
  plan.num_used_blocks = blocks_.num_total_blocks() - blocks_.num_free_blocks();
  finish_done(emits_eos, plan);
  return plan;
}

bool Scheduler::has_unfinished() const {
  return !waiting_.empty() || !running_.empty();
}

void Scheduler::decode_running(StepPlan& plan) {
  // Decode oldest first. Use an index, not a range-for: preempt() erases from
  // running_, which would invalidate iterators. Each preemption frees at least
  // one block, so the retry loop ends.
  std::size_t i = 0;
  while (i < running_.size()) {
    const RequestId id = running_[i].info.id;
    if (blocks_.append_token(id)) {
      plan.decode.push_back(id);
      plan.num_context_tokens += blocks_.num_tokens(id);
      ++i;
      continue;
    }

    const std::size_t victim = preemption_->pick_victim(running_);
    if (victim >= running_.size()) {
      throw std::logic_error("preemption: victim index out of range");
    }
    if (victim < i) {
      // The victim already decoded this step: undo that decode (its KV is
      // unchanged since). Erasing it shifts the current request down by one,
      // so follow it.
      const RequestId victim_id = running_[victim].info.id;
      std::erase(plan.decode, victim_id);
      plan.num_context_tokens -= blocks_.num_tokens(victim_id);
      --i;
    }
    // victim == i: the current request is gone and the next one moves into
    // slot i. victim > i: retry the current request with the freed blocks.
    preempt(victim, plan);
  }
}

void Scheduler::admit_waiting(SimDuration now, StepPlan& plan) {
  std::int32_t token_budget =
      cfg_.max_batched_tokens - static_cast<std::int32_t>(plan.decode.size());

  while (!waiting_.empty()) {
    const AdmissionContext ctx{
        .now = now,
        .free_blocks = blocks_.num_free_blocks(),
        .total_blocks = blocks_.num_total_blocks(),
        .block_size = blocks_.block_size(),
        .token_budget = token_budget,
        .seq_budget =
            cfg_.max_num_seqs - static_cast<std::int32_t>(running_.size()),
        .preempted_this_step = !plan.preempted.empty(),
        .engine_idle = running_.empty(),
    };
    const std::optional<std::size_t> pick = admission_->next(ctx, waiting_);
    if (!pick) break;

    // The policy proposes; the mechanism enforces every limit.
    if (*pick >= waiting_.size()) {
      throw std::logic_error("admission: index out of range");
    }
    const auto it = waiting_.begin() + static_cast<std::ptrdiff_t>(*pick);
    if (!ctx.fits(*it)) {
      throw std::logic_error(
          "admission: picked request " + std::to_string(it->info.id) +
          " does not fit (seats, token budget or free blocks)");
    }
    const std::int32_t num_tokens = AdmissionContext::prefill_tokens(*it);
    if (!blocks_.allocate(it->info.id, num_tokens)) {
      // ctx.fits() checked free blocks, so this cannot happen.
      throw std::logic_error("admission: allocation failed after fits()");
    }
    token_budget -= num_tokens;
    plan.prefill.push_back(it->info.id);
    plan.num_prefill_tokens += num_tokens;
    running_.push_back(std::move(*it));
    waiting_.erase(it);
  }

  // Idle guard: with nothing running, no step can free memory or change the
  // state, so a policy that admits nothing now would stall the simulation.
  if (running_.empty() && !waiting_.empty()) {
    throw std::logic_error(
        "admission: engine is idle with requests waiting, but the policy "
        "admitted none; the simulation could never progress");
  }
}

void Scheduler::finish_done(const EosOracle& emits_eos, StepPlan& plan) {
  // Everyone still running ran this step and produced one token. A request
  // stops on EOS, or at its max_output_length like a real server.
  for (Request& r : running_) ++r.generated;
  const auto done = std::stable_partition(
      running_.begin(), running_.end(), [&emits_eos](const Request& r) {
        const bool stops = emits_eos(r.info.id, r.generated) ||
                           r.generated >= r.info.max_output_length;
        return !stops;
      });
  for (auto it = done; it != running_.end(); ++it) {
    blocks_.free(it->info.id);
    plan.finished.push_back(it->info.id);
    finished_.push_back(std::move(*it));
  }
  running_.erase(done, running_.end());
}

void Scheduler::enqueue(Request r) {
  const auto pos =
      std::upper_bound(waiting_.begin(), waiting_.end(), r, arrives_before);
  waiting_.insert(pos, std::move(r));
}

void Scheduler::preempt(std::size_t index, StepPlan& plan) {
  const auto it = running_.begin() + static_cast<std::ptrdiff_t>(index);
  blocks_.free(it->info.id);
  ++it->num_preemptions;
  plan.preempted.push_back(it->info.id);
  Request victim = std::move(*it);
  running_.erase(it);
  enqueue(std::move(victim));
}

}  // namespace infsim
