#pragma once
#include <cstdint>
#include "infsim/request.h"

namespace infsim {

class BlockManager {
 public:
  /// @throws std::invalid_argument if num_blocks < 1 or block_size < 1.
  BlockManager(std::int32_t num_blocks, std::int32_t block_size);

  /// Blocks needed to hold `num_tokens` tokens: ceil(num_tokens / block_size).
  std::int32_t blocks_needed(std::int32_t num_tokens) const;

  /// True if a new request with `num_tokens` tokens would fit right now.
  bool can_allocate(std::int32_t num_tokens) const;

  /// Allocates blocks for a new request's prompt (prefill).
  /// @return false (and changes nothing) if there are not enough free blocks.
  /// @throws std::logic_error if `id` already holds blocks.
  [[nodiscard]] bool allocate(RequestId id, std::int32_t num_tokens);

  /// Adds one token to `id`; takes a new block only when the last one is full.
  /// @return false (and changes nothing) if a new block is needed but none is
  /// free.
  /// @throws std::logic_error if `id` holds no blocks.
  [[nodiscard]] bool append_token(RequestId id);

  /// Releases all blocks of `id` (finished or preempted).
  /// @throws std::logic_error if `id` holds no blocks.
  void free(RequestId id);

  std::int32_t num_free_blocks() const;
  std::int32_t num_total_blocks() const;
  double utilization() const;  // used blocks / total blocks

  /// The request's block table, in logical order (for tests and debugging).
  const std::vector<BlockId>& block_table(RequestId id) const;
};

}  // namespace infsim