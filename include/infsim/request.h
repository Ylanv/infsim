#pragma once

#include <chrono>
#include <cstdint>

#include "infsim/types.h"

namespace infsim {

struct RequestSpec {
  RequestId id;
  std::int32_t prompt_length;
  std::int32_t true_output_length;
  SimDuration arrival_time;
};

}  // namespace infsim
