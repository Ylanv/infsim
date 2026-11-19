#include "infsim/workload.h"

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace infsim {
namespace {

template <class... Ts>
struct overloaded : Ts... {
  using Ts::operator()...;
};

/// @brief Draws n values from dist and converts each one with convert.
/// @param dist A standard library distribution (e.g. gamma, lognormal,
///             exponential).
/// @param n Number of values to draw.
/// @param gen Random engine; its state advances with each draw.
/// @param convert Turns a raw double sample into the result type.
/// @return A vector of n values, each convert(dist(gen)).
template <class Dist, std::invocable<double> Convert>
auto sample_n(Dist dist, std::int32_t n, std::mt19937_64& gen,
              Convert convert) {
  using T = std::invoke_result_t<Convert, double>;
  std::vector<T> values(static_cast<std::size_t>(n));
  for (auto& val : values) {
    val = convert(dist(gen));
  }
  return values;
}

/// @brief Draws n lengths from the distribution described by d.
std::vector<std::int32_t> generate_lengths(const LengthDist& d, std::int32_t n,
                                           std::mt19937_64& gen,
                                           std::int32_t lo, std::int32_t hi) {
  // Clamp between [lo,hi] and round to nearest int.
  auto convert = [lo, hi](double value) {
    const double clamped =
        std::clamp(value, static_cast<double>(lo), static_cast<double>(hi));
    return static_cast<std::int32_t>(std::lround(clamped));
  };

  // One branch per kind of distribution: Gamma, LogNormal, Constant.
  return std::visit(
      overloaded{
          [n, &gen, convert](const Gamma& g) {
            return sample_n(std::gamma_distribution<>(g.shape, g.scale), n, gen,
                            convert);
          },
          [n, &gen, convert](const LogNormal& l) {
            return sample_n(std::lognormal_distribution<>(l.mu, l.sigma), n,
                            gen, convert);
          },
          [n, convert](const Constant& c) {
            return std::vector<std::int32_t>(static_cast<std::size_t>(n),
                                             convert(c.value));
          },
      },
      d);
}

/// @brief Draws n arrival times: the running sum of n inter-arrival gaps
///        drawn from d. The first request arrives after the first gap.
std::vector<SimDuration> generate_arrival_times(const GapDist& d,
                                                std::int32_t n,
                                                std::mt19937_64& gen) {
  // Gaps are sampled in seconds (double) and stored in SimDuration units.
  auto convert = [](double seconds) {
    return std::chrono::duration_cast<SimDuration>(
        std::chrono::duration<double>(seconds));
  };

  std::vector<SimDuration> times =
      std::visit(overloaded{
                     [n, &gen, convert](const Exponential& e) {
                       return sample_n(std::exponential_distribution<>(e.rate),
                                       n, gen, convert);
                     },
                     [n, convert](const Constant& c) {
                       return std::vector<SimDuration>(
                           static_cast<std::size_t>(n), convert(c.value));
                     },
                 },
                 d);

  // Turn gaps into arrival times, in place: times[i] = gap[0] + ... + gap[i].
  std::partial_sum(times.begin(), times.end(), times.begin());
  return times;
}

/// Throws std::invalid_argument("<field>: <message>") if `ok` is false.
void require(bool ok, std::string_view field, std::string_view message) {
  if (!ok) {
    throw std::invalid_argument(std::string(field) + ": " +
                                std::string(message));
  }
}

/// True for finite x > 0. Written as a positive test so NaN fails it.
bool is_positive(double x) { return std::isfinite(x) && x > 0.0; }

void validate_length_dist(const LengthDist& dist, std::string_view field) {
  std::visit(overloaded{
                 [field](const Gamma& g) {
                   require(is_positive(g.shape), field,
                           "Gamma shape must be finite and > 0");
                   require(is_positive(g.scale), field,
                           "Gamma scale must be finite and > 0");
                 },
                 [field](const LogNormal& l) {
                   require(std::isfinite(l.mu), field,
                           "LogNormal mu must be finite");
                   require(is_positive(l.sigma), field,
                           "LogNormal sigma must be finite and > 0");
                 },
                 [field](const Constant& c) {
                   require(std::isfinite(c.value) && c.value >= 1.0, field,
                           "Constant length must be finite and >= 1");
                 },
             },
             dist);
}

void validate_gap_dist(const GapDist& dist, std::string_view field) {
  std::visit(overloaded{
                 [field](const Exponential& e) {
                   require(is_positive(e.rate), field,
                           "Exponential rate must be finite and > 0");
                 },
                 [field](const Constant& c) {
                   require(std::isfinite(c.value) && c.value >= 0.0, field,
                           "Constant gap must be finite and >= 0");
                 },
             },
             dist);
}

}  // namespace

void validate_config(const WorkloadConfig& cfg) {
  require(cfg.num_requests >= 1, "num_requests", "must be >= 1");
  require(cfg.prompt_min >= 1, "prompt_min", "must be >= 1");
  require(cfg.prompt_min <= cfg.prompt_max, "prompt_max",
          "must be >= prompt_min");
  require(cfg.min_tokens >= 1, "min_tokens", "must be >= 1");
  require(cfg.min_tokens <= cfg.max_tokens, "max_tokens",
          "must be >= min_tokens");

  // Sum in 64 bits so huge values cannot overflow int32 before the comparison.
  const std::int64_t longest_request =
      std::int64_t{cfg.prompt_max} + std::int64_t{cfg.max_tokens};
  require(longest_request <= cfg.context_length, "context_length",
          "must be >= prompt_max + max_tokens");

  validate_gap_dist(cfg.arrival_gap, "arrival_gap");
  validate_length_dist(cfg.prompt_length, "prompt_length");
  validate_length_dist(cfg.output_length, "output_length");
}

std::vector<RequestSpec> generate_workload(const WorkloadConfig& cfg) {
  validate_config(cfg);

  // One engine per random stream: changing one distribution (e.g. the prompt
  // lengths) must not shift the random numbers seen by the other streams, so
  // that experiments change exactly one variable at a time.
  std::mt19937_64 gen_prompt(cfg.seed);
  std::mt19937_64 gen_output(cfg.seed + 1);
  std::mt19937_64 gen_gap(cfg.seed + 2);

  std::vector<std::int32_t> prompt_lengths =
      generate_lengths(cfg.prompt_length, cfg.num_requests, gen_prompt,
                       cfg.prompt_min, cfg.prompt_max);
  std::vector<std::int32_t> output_lengths =
      generate_lengths(cfg.output_length, cfg.num_requests, gen_output,
                       cfg.min_tokens, cfg.max_tokens);
  std::vector<SimDuration> arrival_times =
      generate_arrival_times(cfg.arrival_gap, cfg.num_requests, gen_gap);

  std::vector<RequestSpec> requests;
  requests.reserve(static_cast<std::size_t>(cfg.num_requests));
  for (std::size_t i = 0; i < arrival_times.size(); ++i) {
    requests.push_back(RequestSpec{
        .id = static_cast<RequestId>(i),
        .prompt_length = prompt_lengths[i],
        .true_output_length = output_lengths[i],
        .arrival_time = arrival_times[i],
    });
  }
  return requests;
}

}  // namespace infsim
