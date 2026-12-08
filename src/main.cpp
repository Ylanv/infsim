// Runs one simulation and writes its results:
//
//   inf [--preset gtx1660_1b|a100_8b] [--admission fcfs|skip-ahead]
//       [--requests N] [--rate REQ_PER_S] [--seed S] [--out DIR]
//       [--num-blocks N]
//
// Writes DIR/requests.csv and DIR/steps.csv, and prints a summary.
//
// The defaults are a smoke test: a light load with no memory pressure, under
// which every admission policy behaves the same. Experiments must create
// memory pressure (a higher --rate, or a smaller --num-blocks); see README,
// "Experiments".

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

#include "infsim/cost_model.h"
#include "infsim/hardware.h"
#include "infsim/metrics.h"
#include "infsim/policy.h"
#include "infsim/simulator.h"
#include "infsim/workload.h"

namespace {

using namespace infsim;

constexpr std::int32_t kBlockSize = 16;

std::map<std::string, std::string> parse_args(int argc, char** argv) {
  std::map<std::string, std::string> args = {
      {"preset", "gtx1660_1b"}, {"admission", "fcfs"},
      {"requests", "1000"},     {"rate", "2"},
      {"seed", "42"},           {"out", "results"},
      {"num-blocks", "preset"},  // "preset": derived from the profile
  };
  for (int i = 1; i < argc; i += 2) {
    const std::string key = argv[i];
    if (key.rfind("--", 0) != 0 || !args.contains(key.substr(2)) ||
        i + 1 >= argc) {
      throw std::invalid_argument("bad argument: " + key);
    }
    args[key.substr(2)] = argv[i + 1];
  }
  return args;
}

HardwareProfile preset(const std::string& name) {
  if (name == "gtx1660_1b") return gtx1660_1b();
  if (name == "a100_8b") return a100_8b();
  throw std::invalid_argument("unknown preset: " + name);
}

std::unique_ptr<AdmissionPolicy> admission(const std::string& name) {
  if (name == "fcfs") return std::make_unique<FcfsAdmission>();
  if (name == "skip-ahead") return std::make_unique<SkipAheadAdmission>();
  throw std::invalid_argument("unknown admission policy: " + name);
}

void write_file(const std::filesystem::path& path, const auto& write) {
  std::ofstream file(path);
  if (!file) throw std::runtime_error("cannot write " + path.string());
  write(file);
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const auto args = parse_args(argc, argv);
    const HardwareProfile profile = preset(args.at("preset"));

    WorkloadConfig workload_cfg;
    workload_cfg.seed = std::stoull(args.at("seed"));
    workload_cfg.num_requests = std::stoi(args.at("requests"));
    workload_cfg.arrival_gap = Exponential{std::stod(args.at("rate"))};
    const auto workload = generate_workload(workload_cfg);

    const SimConfig sim_cfg{
        .scheduler = SchedulerConfig{},
        .num_blocks = args.at("num-blocks") == "preset"
                          ? derive_num_blocks(profile, kBlockSize)
                          : std::stoi(args.at("num-blocks")),
        .block_size = kBlockSize,
    };
    const RooflineCostModel cost = RooflineCostModel::from_profile(profile);
    const SimulationResult result =
        simulate(sim_cfg, workload, admission(args.at("admission")),
                 std::make_unique<PreemptNewest>(), cost);

    const std::filesystem::path out = args.at("out");
    std::filesystem::create_directories(out);
    write_file(out / "requests.csv",
               [&](std::ostream& os) { write_requests_csv(os, result); });
    write_file(out / "steps.csv",
               [&](std::ostream& os) { write_steps_csv(os, result); });

    std::cout << "preset " << profile.name << ", admission "
              << args.at("admission") << ", " << sim_cfg.num_blocks
              << " KV blocks of " << kBlockSize << " tokens\n";
    const Summary summary = summarize(result);
    std::cout << "offered load    " << args.at("rate")
              << " requests/s (achieved " << summary.requests_per_s
              << "; well below the offered load means overloaded: the queue "
                 "grows and latencies measure the backlog)\n";
    write_summary(std::cout, summary);
    std::cout << "wrote " << (out / "requests.csv").string() << " and "
              << (out / "steps.csv").string() << "\n";
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << "\n";
    return EXIT_FAILURE;
  }
}
