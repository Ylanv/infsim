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

class RequestQueue {
  std::queue<Request> q;

 public:
  RequestQueue();

  /*
  Return next request
  */
  Request next();

  /*
  Return size
  */
  int size();
};

struct BlockTable {
  std::vector<BlockId> blockAddr;
};

class BlockManager {
  std::unordered_map<RequestId, BlockTable> blockTable;
  std::vector<BlockId> freeBlock;

 public:
  BlockManager();

  /*
  Return true if there is enough free block
  to fit store num_token.
  */
  bool hasSpace(int num_token);

  /*
  Allocate block for a request
  */
  void allocate(Request r);

  /*
  Append one token, in case where it need a new block
  and there is no free left should call evict and handle it
  How does we modelise the fact that there is no space ?

  Error or optional ?
  */
  void append(RequestId id, Token t);

  /*
  Free a request :
  */
  void free(RequestId id);

  /*
  Choose which currently running request
  should be swapped when there is no free block left.

  return : RequestId of the evicted request
  */
  RequestId evict();

  /*
  Swap request block to CPU memory. Can throw error if
  CPU side throw an error
  */
  void swap(RequestId id);

  /*
  Return number of free block
  */
  int freeSize();
};

}  // namespace infsim
