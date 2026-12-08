#include <iostream>

#include "infsim/block_manager.h"
#include "infsim/scheduler.h"

int main() {
  infsim::BlockManager blocks(/*num_blocks=*/2048, /*block_size=*/16);
  infsim::Scheduler scheduler(infsim::SchedulerConfig{}, blocks);
  // TODO: feed generate_workload(...) into the scheduler and run step() until
  //       has_unfinished() is false.
  std::cout << "infsim: simulator not implemented yet\n";
}
