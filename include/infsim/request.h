#pragma once

#include <chrono>
#include <cstdint>

#include "infsim/types.h"

namespace infsim {

/// What a real server knows about a request when it arrives. This is all the
/// scheduler and its policies ever see.
struct RequestInfo {
  RequestId id;
  SimDuration arrival_time;
  std::int32_t prompt_length;
  std::int32_t max_output_length;  // the user's max_tokens: a public cap
};

/// A generated request: its public info plus the hidden ground truth.
/// Only the simulator may read true_output_length (to emit EOS); it must
/// never reach the scheduler.
struct RequestSpec {
  RequestInfo info;
  std::int32_t true_output_length;  // <= info.max_output_length
};

/// A request's live state inside the scheduler. Which container it sits in
/// (waiting / running / finished) is its status; there is no status field.
struct Request {
  RequestInfo info;
  std::int32_t generated = 0;        // output tokens produced so far
  std::int32_t num_preemptions = 0;  // times it was preempted (recompute)
};

}  // namespace infsim
