#include "infsim/scheduler.h"

#include <gtest/gtest.h>

#include <sstream>

TEST(SchedulerTest, BasicSchedulerTest) {
  Scheduler s;
  std::ostringstream out;
  s.print(out);
  EXPECT_EQ(out.str(), "Hello scheduler\n");
}