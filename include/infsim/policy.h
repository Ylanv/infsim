#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "infsim/request.h"
#include "infsim/types.h"

namespace infsim {

// Policies decide; the scheduler (the mechanism) enforces. A policy only sees
// public request data (Request holds no hidden output length), so it cannot
// use knowledge a real server would not have.
//
// Policies may keep state across calls. Create a fresh policy object for each
// simulation run, or state left over from one run changes the next and the
// experiments stop being reproducible.

/// Everything an admission policy may look at when picking a request. The
/// scheduler rebuilds it before each pick, so it reflects the admissions
/// already made in this step.
struct AdmissionContext {
  SimDuration now{0};
  std::int32_t free_blocks = 0;  // after this step's decodes and admissions
  std::int32_t total_blocks = 0;
  std::int32_t block_size = 1;
  std::int32_t token_budget = 0;  // tokens left this step
  std::int32_t seq_budget = 0;    // running slots left
  bool preempted_this_step = false;
  bool engine_idle = false;  // nothing running

  /// Tokens a prefill of `r` processes: its prompt plus, after a preemption,
  /// the tokens it had generated (recompute).
  static std::int32_t prefill_tokens(const Request& r) {
    return r.info.prompt_length + r.generated;
  }

  std::int32_t blocks_needed(const Request& r) const {
    const std::int32_t tokens = prefill_tokens(r);
    return tokens / block_size + (tokens % block_size != 0);
  }

  /// True if admitting `r` now respects every limit the scheduler enforces:
  /// a free seat, enough tokens left in the step, and enough free blocks
  /// (keeping `reserve_blocks` of them free).
  bool fits(const Request& r, std::int32_t reserve_blocks = 0) const {
    return seq_budget > 0 && prefill_tokens(r) <= token_budget &&
           blocks_needed(r) + reserve_blocks <= free_blocks;
  }
};

/// Decides which waiting request to admit next.
class AdmissionPolicy {
 public:
  virtual ~AdmissionPolicy() = default;

  /// Returns the index in `waiting` of the next request to admit, or nullopt
  /// to stop admitting for this step.
  /// @param waiting Non-empty, in arrival order (arrival_time, then id).
  ///        Preempted requests are back at their arrival position.
  /// The scheduler throws std::logic_error if the index is out of range or
  /// the request does not fit (ctx.fits() is false).
  virtual std::optional<std::size_t> next(const AdmissionContext& ctx,
                                          std::span<const Request> waiting) = 0;
};

/// First come, first served: admit the earliest arrival if it fits, else
/// stop (head-of-line blocking). Admits nothing in a step that preempted,
/// like vLLM, so freed memory is not immediately refilled.
class FcfsAdmission final : public AdmissionPolicy {
 public:
  std::optional<std::size_t> next(const AdmissionContext& ctx,
                                  std::span<const Request> waiting) override {
    if (ctx.preempted_this_step || !ctx.fits(waiting.front())) {
      return std::nullopt;
    }
    return 0;
  }
};

/// FCFS with backfill: admit the earliest arrival that fits, skipping ahead
/// of requests that do not. Admits nothing in a step that preempted.
/// Large requests can starve behind a stream of small ones.
class SkipAheadAdmission final : public AdmissionPolicy {
 public:
  std::optional<std::size_t> next(const AdmissionContext& ctx,
                                  std::span<const Request> waiting) override {
    if (ctx.preempted_this_step) return std::nullopt;
    for (std::size_t i = 0; i < waiting.size(); ++i) {
      if (ctx.fits(waiting[i])) return i;
    }
    return std::nullopt;
  }
};

/// Decides which running request to preempt when a block is needed.
class PreemptionPolicy {
 public:
  virtual ~PreemptionPolicy() = default;

  /// Returns the index in `running` of the request to preempt.
  /// @param running Non-empty, in admission order (front is the oldest).
  /// The scheduler throws std::logic_error if the index is out of range.
  virtual std::size_t pick_victim(const std::vector<Request>& running) = 0;
};

/// Preempts the most recently admitted request (vLLM's default).
class PreemptNewest final : public PreemptionPolicy {
 public:
  std::size_t pick_victim(const std::vector<Request>& running) override {
    return running.size() - 1;
  }
};

}  // namespace infsim
