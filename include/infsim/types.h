#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace infsim {

using BlockId = std::int32_t;
using RequestId = std::int64_t;
using Token = std::string;
using Sequence = std::vector<Token>;
using SimDuration = std::chrono::microseconds;

}  // namespace infsim
