#include "infsim/metrics.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <numeric>
#include <ostream>
#include <stdexcept>

namespace infsim {
namespace {

double us(SimDuration d) { return static_cast<double>(d.count()); }

}  // namespace

double percentile_nearest_rank(std::vector<double> values, double p) {
  if (values.empty()) {
    throw std::invalid_argument("percentile: values must not be empty");
  }
  if (!(p > 0.0 && p <= 100.0)) {
    throw std::invalid_argument("percentile: p must be in (0, 100]");
  }
  std::sort(values.begin(), values.end());
  // p * n first: exact for integer p and n, so ranks like 95 * 100 / 100
  // are not pushed up by rounding.
  const double n = static_cast<double>(values.size());
  const auto rank = static_cast<std::size_t>(std::ceil(p * n / 100.0));
  return values[std::max<std::size_t>(rank, 1) - 1];
}

Distribution describe(std::vector<double> values) {
  if (values.empty()) return Distribution{};
  const double sum = std::accumulate(values.begin(), values.end(), 0.0);
  return Distribution{
      .count = values.size(),
      .mean = sum / static_cast<double>(values.size()),
      .p50 = percentile_nearest_rank(values, 50),
      .p95 = percentile_nearest_rank(values, 95),
      .p99 = percentile_nearest_rank(values, 99),
  };
}

Summary summarize(const SimulationResult& result) {
  Summary s;
  s.num_requests = result.requests.size();
  if (result.requests.empty()) return s;

  std::vector<double> ttft, e2e, tpot, queueing, waiting;
  SimDuration first_arrival = result.requests.front().arrival;
  SimDuration last_finish{0};
  for (const RequestMetrics& m : result.requests) {
    first_arrival = std::min(first_arrival, m.arrival);
    last_finish = std::max(last_finish, m.finish);
    s.output_tokens += m.output_tokens;
    s.num_preemptions += m.num_preemptions;
    ttft.push_back(us(m.first_token - m.arrival));
    e2e.push_back(us(m.finish - m.arrival));
    queueing.push_back(us(m.first_admission - m.arrival));
    waiting.push_back(us(m.total_waiting));
    if (m.output_tokens > 1) {
      tpot.push_back(us(m.finish - m.first_token) / (m.output_tokens - 1));
    }
  }
  s.ttft_us = describe(std::move(ttft));
  s.e2e_us = describe(std::move(e2e));
  s.tpot_us = describe(std::move(tpot));
  s.queueing_us = describe(std::move(queueing));
  s.waiting_us = describe(std::move(waiting));

  s.window = last_finish - first_arrival;
  const double window_s = us(s.window) / 1e6;
  if (window_s > 0) {
    s.tokens_per_s = static_cast<double>(s.output_tokens) / window_s;
    s.requests_per_s = static_cast<double>(s.num_requests) / window_s;
  }

  // Weighted by step duration over busy time; idle gaps are reported apart.
  double busy = 0, used = 0, batch = 0;
  for (const StepRecord& step : result.steps) {
    const double d = us(step.duration);
    busy += d;
    used += d * step.used_blocks / step.total_blocks;
    batch += d * (step.num_prefills + step.num_decodes);
  }
  if (busy > 0) {
    s.kv_utilization = used / busy;
    s.mean_batch_size = batch / busy;
  }
  if (s.window.count() > 0) {
    s.idle_fraction = 1.0 - busy / us(s.window);
  }
  return s;
}

void write_requests_csv(std::ostream& os, const SimulationResult& result) {
  os << "id,arrival_us,first_admission_us,first_token_us,finish_us,"
        "total_waiting_us,prompt_tokens,output_tokens,num_preemptions\n";
  for (const RequestMetrics& m : result.requests) {
    os << m.id << ',' << m.arrival.count() << ',' << m.first_admission.count()
       << ',' << m.first_token.count() << ',' << m.finish.count() << ','
       << m.total_waiting.count() << ',' << m.prompt_tokens << ','
       << m.output_tokens << ',' << m.num_preemptions << '\n';
  }
}

void write_steps_csv(std::ostream& os, const SimulationResult& result) {
  os << "step,start_us,duration_us,num_prefills,num_decodes,num_preempted,"
        "num_finished,prefill_tokens,context_tokens,used_blocks,"
        "total_blocks\n";
  for (std::size_t i = 0; i < result.steps.size(); ++i) {
    const StepRecord& s = result.steps[i];
    os << i << ',' << s.start.count() << ',' << s.duration.count() << ','
       << s.num_prefills << ',' << s.num_decodes << ',' << s.num_preempted
       << ',' << s.num_finished << ',' << s.prefill_tokens << ','
       << s.context_tokens << ',' << s.used_blocks << ',' << s.total_blocks
       << '\n';
  }
}

void write_summary(std::ostream& os, const Summary& s) {
  const auto flags = os.flags();
  const auto precision = os.precision();
  os << std::fixed << std::setprecision(2);

  const auto row = [&os](const char* name, const Distribution& d) {
    os << "  " << std::left << std::setw(14) << name << std::right << " mean "
       << std::setw(10) << d.mean / 1e3 << "  p50 " << std::setw(10)
       << d.p50 / 1e3 << "  p95 " << std::setw(10) << d.p95 / 1e3 << "  p99 "
       << std::setw(10) << d.p99 / 1e3 << "  (n=" << d.count << ")\n";
  };

  os << "requests        " << s.num_requests << "\n"
     << "window          " << us(s.window) / 1e6 << " s\n"
     << "output tokens   " << s.output_tokens << "\n"
     << "throughput      " << s.tokens_per_s << " tokens/s, "
     << s.requests_per_s << " requests/s\n"
     << "preemptions     " << s.num_preemptions << "\n"
     << "KV utilization  " << s.kv_utilization * 100 << " % (busy time)\n"
     << "mean batch      " << s.mean_batch_size << "\n"
     << "idle            " << s.idle_fraction * 100 << " % of window\n"
     << "latencies (ms):\n";
  row("TTFT", s.ttft_us);
  row("E2E", s.e2e_us);
  row("TPOT", s.tpot_us);
  row("queueing", s.queueing_us);
  row("total waiting", s.waiting_us);

  os.flags(flags);
  os.precision(precision);
}

}  // namespace infsim
