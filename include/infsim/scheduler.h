#pragma once
#include <iostream>

class Scheduler {
 public:
  Scheduler();

  void print(std::ostream& os = std::cout) const;
};
