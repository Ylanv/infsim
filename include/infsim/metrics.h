#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <vector>

#include "infsim/simulator.h"
#include "infsim/types.h"

namespace infsim {

/// Mean and nearest-rank percentiles of a set of values (microseconds).
struct Distribution {
  std::size_t count = 0;
  double mean = 0;
  double p50 = 0;
  double p95 = 0;
  double p99 = 0;
};

/// Nearest-rank percentile: the value at rank ceil(p / 100 * n) of the sorted
/// values (1-based).
/// @throws std::invalid_argument if `values` is empty or p is not in (0, 100].
double percentile_nearest_rank(std::vector<double> values, double p);

/// All zeros (count 0) if `values` is empty.
Distribution describe(std::vector<double> values);

/// Run-level metrics. See README, "Metric definitions".
struct Summary {
  std::size_t num_requests = 0;
  SimDuration window{0};  // first arrival -> last finish
  std::int64_t output_tokens = 0;
  std::int64_t num_preemptions = 0;
  double tokens_per_s = 0;
  double requests_per_s = 0;

  Distribution ttft_us;  // first token - arrival
  Distribution e2e_us;   // finish - arrival
  Distribution tpot_us;  // (finish - first token) / (output - 1); output > 1
  Distribution queueing_us;  // first admission - arrival
  Distribution waiting_us;   // total waiting time

  double kv_utilization = 0;   // used/total blocks, weighted by step duration
  double mean_batch_size = 0;  // prefills + decodes, weighted by duration
  double idle_fraction = 0;    // share of the window with nothing running
};

Summary summarize(const SimulationResult& result);

/// One line per request, integers only (times in microseconds), so the same
/// run always produces byte-identical files.
void write_requests_csv(std::ostream& os, const SimulationResult& result);

/// One line per step, integers only (utilization as used/total blocks).
void write_steps_csv(std::ostream& os, const SimulationResult& result);

/// Human-readable summary.
void write_summary(std::ostream& os, const Summary& s);

}  // namespace infsim
