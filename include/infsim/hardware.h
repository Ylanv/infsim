#pragma once

#include <cstdint>
#include <string>

namespace infsim {

/// A model running on a GPU: the numbers the cost model and the KV-cache size
/// are derived from. See README, "Timing assumptions and metric definitions".
struct HardwareProfile {
  std::string name;

  // Model.
  double num_params = 0;
  std::int32_t num_layers = 0;
  std::int32_t num_kv_heads = 0;
  std::int32_t head_dim = 0;
  double bytes_per_value = 2.0;  // FP16 weights and KV cache

  // GPU.
  double memory_bytes = 0;
  double memory_bandwidth = 0;  // bytes per second
  double peak_flops = 0;        // FP16 FLOP per second
  double activation_bytes = 0;  // reserved for activations (assumed)
  double gpu_memory_utilization = 0.9;

  // Fractions of the peak values real kernels reach, in (0, 1]. Spec values
  // use 1.0; calibration (Step 7) fits these two factors to measurements.
  double compute_efficiency = 1.0;
  double bandwidth_efficiency = 1.0;
  // Fixed cost per step (kernel launches, CPU scheduling), in microseconds.
  double step_overhead_us = 0;

  double weight_bytes() const { return num_params * bytes_per_value; }

  /// K and V, for every layer and KV head.
  double kv_bytes_per_token() const {
    return 2.0 * num_layers * num_kv_heads * head_dim * bytes_per_value;
  }
};

/// Llama-3.2-1B on a GTX 1660 (6 GiB). Spec values, to be replaced by
/// measurements (Step 7). The default preset.
HardwareProfile gtx1660_1b();

/// Llama-3-8B on an A100-80GB SXM. Spec-derived, not validated.
HardwareProfile a100_8b();

/// @throws std::invalid_argument naming the field if a value is not finite
///         and > 0, activation_bytes or step_overhead_us is negative, or
///         gpu_memory_utilization or an efficiency is not in (0, 1].
void validate_profile(const HardwareProfile& p);

/// KV-cache blocks that fit next to the weights and activations:
/// floor((memory * utilization - weights - activations)
///       / (block_size * kv_bytes_per_token)).
/// @throws std::invalid_argument if the profile is invalid, block_size < 1,
///         or not even one block fits.
std::int32_t derive_num_blocks(const HardwareProfile& p,
                               std::int32_t block_size);

}  // namespace infsim
