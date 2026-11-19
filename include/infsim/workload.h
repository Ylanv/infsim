#pragma once

#include <cstdint>
#include <variant>
#include <vector>

#include "infsim/request.h"

namespace infsim {

// ---- Distribution parameters ----
struct Constant {
  double value;
};
struct Exponential {
  double rate;
};
struct Gamma {
  double shape, scale;
};
struct LogNormal {
  double mu, sigma;
};

// Inter-arrival gaps, in seconds.
using GapDist = std::variant<Exponential, Constant>;

// Token counts.
using LengthDist = std::variant<Gamma, LogNormal, Constant>;

struct WorkloadConfig {
  std::uint64_t seed = 42;
  std::int32_t num_requests = 1000;

  GapDist arrival_gap = Exponential{2.0};
  LengthDist prompt_length = Gamma{2.0, 150.0};
  LengthDist output_length = Gamma{1.5, 100.0};

  std::int32_t prompt_min = 1;
  std::int32_t prompt_max = 2048;
  std::int32_t min_tokens = 1;
  std::int32_t max_tokens = 512;
  std::int32_t context_length = 4096;
};

/// @brief Generates a reproducible synthetic workload.
/// @param cfg Workload parameters; the same cfg (including seed) always yields
///            the same workload.
/// @return Requests sorted by arrival time, with ids 0..num_requests-1.
///         Arrival times are the running sum of the sampled gaps, so the
///         first request arrives after one gap, not at time 0.
/// @throws std::invalid_argument if cfg is invalid (see validate_config).
std::vector<RequestSpec> generate_workload(const WorkloadConfig& cfg);

/// @brief Checks that a workload configuration is valid.
/// @param cfg Configuration to check.
/// @throws std::invalid_argument naming the offending field if:
///   - num_requests < 1, prompt_min < 1, prompt_min > prompt_max,
///     min_tokens < 1, min_tokens > max_tokens;
///   - prompt_max + max_tokens > context_length;
///   - a distribution parameter is invalid (Gamma: shape, scale > 0;
///     LogNormal: mu finite, sigma > 0; Exponential: rate > 0;
///     Constant: length >= 1, gap >= 0; all parameters finite).
void validate_config(const WorkloadConfig& cfg);

}  // namespace infsim
