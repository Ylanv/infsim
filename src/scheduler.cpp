#include "infsim/scheduler.h"

#include <cstdint>
#include <iostream>
#include <queue>
#include <string>
#include <unordered_map>
#include <vector>

#include "infsim/types.h"

Scheduler::Scheduler() {
  // Do nothing for now
}

void Scheduler::print(std::ostream& os) const { os << "Hello scheduler\n"; }

namespace infsim {

struct Request {
  RequestId id;
  std::int64_t arrival_time;
  std::int64_t finish_time;
  int prompt_length;
  int generated_tokens;
  std::int64_t first_token;
  std::int64_t addmission;
  int n_preemptions;
};

}  // namespace infsim
