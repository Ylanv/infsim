#include "infsim/cost_model.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace infsim {
namespace {

constexpr double kMicrosPerSecond = 1e6;

void require_non_negative(double x, const char* field) {
  if (!(std::isfinite(x) && x >= 0.0)) {
    throw std::invalid_argument(std::string(field) +
                                ": must be finite and >= 0");
  }
}

}  // namespace

RooflineCostModel::RooflineCostModel(RooflineCostParams params)
    : params_(params) {
  require_non_negative(params_.c0_us, "c0_us");
  require_non_negative(params_.c_kv_us, "c_kv_us");
  require_non_negative(params_.c_flop_us, "c_flop_us");
  require_non_negative(params_.overhead_us, "overhead_us");
  // Every step must take time, so the clock strictly increases.
  if (params_.c0_us < 1.0) {
    throw std::invalid_argument("c0_us: must be >= 1");
  }
}

RooflineCostModel RooflineCostModel::from_profile(const HardwareProfile& p) {
  validate_profile(p);
  const double bandwidth = p.memory_bandwidth * p.bandwidth_efficiency;
  const double flops = p.peak_flops * p.compute_efficiency;
  return RooflineCostModel(RooflineCostParams{
      .c0_us = p.weight_bytes() / bandwidth * kMicrosPerSecond,
      .c_kv_us = p.kv_bytes_per_token() / bandwidth * kMicrosPerSecond,
      .c_flop_us = 2.0 * p.num_params / flops * kMicrosPerSecond,
      .overhead_us = p.step_overhead_us,
  });
}

SimDuration RooflineCostModel::step_time(const StepPlan& plan) const {
  const double memory_us =
      params_.c0_us +
      params_.c_kv_us * static_cast<double>(plan.num_context_tokens);
  const double tokens = static_cast<double>(plan.num_prefill_tokens) +
                        static_cast<double>(plan.decode.size());
  const double compute_us = params_.c_flop_us * tokens;
  // Round once per step; c0 >= 1 keeps the result >= 1 µs.
  return SimDuration{
      std::llround(params_.overhead_us + std::max(memory_us, compute_us))};
}

double RooflineCostModel::ridge_tokens() const {
  if (params_.c_flop_us == 0.0) return std::numeric_limits<double>::infinity();
  return params_.c0_us / params_.c_flop_us;
}

}  // namespace infsim
