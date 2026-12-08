#pragma once

#include "infsim/hardware.h"
#include "infsim/scheduler.h"
#include "infsim/types.h"

namespace infsim {

/// How long a step takes. An interface so that a calibrated model (Step 7)
/// can replace the first, spec-derived one.
class CostModel {
 public:
  virtual ~CostModel() = default;

  /// Duration of the step described by `plan`; at least 1 µs, so the
  /// simulation clock strictly increases.
  virtual SimDuration step_time(const StepPlan& plan) const = 0;
};

/// Constants of the roofline model, in microseconds.
struct RooflineCostParams {
  double c0_us = 0;        // per step: reading the weights once (memory)
  double c_kv_us = 0;      // per context token read by a decode (memory)
  double c_flop_us = 0;    // per token processed, prefill or decode (compute)
  double overhead_us = 0;  // per step: kernel launches, CPU scheduling
};

/// Roofline model: memory traffic and compute overlap on a GPU, so the slower
/// of the two sets the step time:
///
///   memory  = c0 + c_kv * num_context_tokens
///   compute = c_flop * (num_prefill_tokens + num_decodes)
///   t       = overhead + max(memory, compute)
///
/// Computed in double and rounded to the nearest microsecond once per step.
/// See README, "Step cost model".
class RooflineCostModel final : public CostModel {
 public:
  /// @throws std::invalid_argument if c0_us < 1, or a constant is negative
  ///         or not finite.
  explicit RooflineCostModel(RooflineCostParams params);

  /// Derives the constants from a profile's specs and efficiency factors:
  ///   c0       = weight bytes / effective bandwidth
  ///   c_kv     = KV bytes per token / effective bandwidth
  ///   c_flop   = 2 * params / effective FLOP/s
  ///   overhead = profile.step_overhead_us
  /// @throws std::invalid_argument if the profile is invalid.
  static RooflineCostModel from_profile(const HardwareProfile& profile);

  SimDuration step_time(const StepPlan& plan) const override;

  const RooflineCostParams& params() const { return params_; }

  /// Tokens per step above which a pure-decode step (ignoring KV reads)
  /// becomes compute-bound: c0 / c_flop. Infinite if c_flop is 0.
  double ridge_tokens() const;

 private:
  RooflineCostParams params_;
};

}  // namespace infsim
