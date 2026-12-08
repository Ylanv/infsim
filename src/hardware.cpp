#include "infsim/hardware.h"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace infsim {
namespace {

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

void require_positive(double x, const char* field) {
  if (!(std::isfinite(x) && x > 0.0)) {
    throw std::invalid_argument(std::string(field) +
                                ": must be finite and > 0");
  }
}

void require_fraction(double x, const char* field) {
  if (!(x > 0.0 && x <= 1.0)) {
    throw std::invalid_argument(std::string(field) + ": must be in (0, 1]");
  }
}

}  // namespace

HardwareProfile gtx1660_1b() {
  return HardwareProfile{
      .name = "gtx1660_1b",
      .num_params = 1.24e9,
      .num_layers = 16,
      .num_kv_heads = 8,
      .head_dim = 64,
      .bytes_per_value = 2.0,
      .memory_bytes = 6 * kGiB,
      .memory_bandwidth = 192e9,
      .peak_flops = 10.0e12,  // FP16 = 2 x FP32 on TU116; to be checked
      .activation_bytes = 0.5 * kGiB,
      .gpu_memory_utilization = 0.9,
  };
}

HardwareProfile a100_8b() {
  return HardwareProfile{
      .name = "a100_8b",
      .num_params = 8.03e9,
      .num_layers = 32,
      .num_kv_heads = 8,
      .head_dim = 128,
      .bytes_per_value = 2.0,
      .memory_bytes = 80 * kGiB,
      .memory_bandwidth = 2.039e12,
      .peak_flops = 312e12,
      .activation_bytes = 4 * kGiB,
      .gpu_memory_utilization = 0.9,
  };
}

void validate_profile(const HardwareProfile& p) {
  require_positive(p.num_params, "num_params");
  require_positive(p.num_layers, "num_layers");
  require_positive(p.num_kv_heads, "num_kv_heads");
  require_positive(p.head_dim, "head_dim");
  require_positive(p.bytes_per_value, "bytes_per_value");
  require_positive(p.memory_bytes, "memory_bytes");
  require_positive(p.memory_bandwidth, "memory_bandwidth");
  require_positive(p.peak_flops, "peak_flops");
  // Activations may be 0 (not reserved), but not negative.
  if (!(std::isfinite(p.activation_bytes) && p.activation_bytes >= 0.0)) {
    throw std::invalid_argument("activation_bytes: must be finite and >= 0");
  }
  require_fraction(p.gpu_memory_utilization, "gpu_memory_utilization");
  require_fraction(p.compute_efficiency, "compute_efficiency");
  require_fraction(p.bandwidth_efficiency, "bandwidth_efficiency");
  if (!(std::isfinite(p.step_overhead_us) && p.step_overhead_us >= 0.0)) {
    throw std::invalid_argument("step_overhead_us: must be finite and >= 0");
  }
}

std::int32_t derive_num_blocks(const HardwareProfile& p,
                               std::int32_t block_size) {
  validate_profile(p);
  if (block_size < 1) {
    throw std::invalid_argument("block_size: must be >= 1");
  }
  const double kv_bytes = p.memory_bytes * p.gpu_memory_utilization -
                          p.weight_bytes() - p.activation_bytes;
  const double blocks =
      std::floor(kv_bytes / (block_size * p.kv_bytes_per_token()));
  if (!(blocks >= 1.0)) {
    throw std::invalid_argument(
        p.name + ": not even one KV block fits next to the weights");
  }
  if (blocks > std::numeric_limits<std::int32_t>::max()) {
    throw std::invalid_argument(p.name + ": too many KV blocks for int32");
  }
  return static_cast<std::int32_t>(blocks);
}

}  // namespace infsim
