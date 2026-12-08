#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "infsim/types.h"

namespace infsim {

/// Paged KV-cache allocator (PagedAttention-style).
///
/// The cache is split into `num_blocks` fixed-size blocks of `block_size`
/// tokens. Each request owns a block table: the physical blocks holding its
/// tokens, in logical order. A request never holds an empty block.
class BlockManager {
 public:
  /// @throws std::invalid_argument if num_blocks < 1 or block_size < 1.
  BlockManager(std::int32_t num_blocks, std::int32_t block_size);

  /// Blocks needed to hold `num_tokens` tokens: ceil(num_tokens / block_size).
  /// @throws std::invalid_argument if num_tokens < 0.
  std::int32_t blocks_needed(std::int32_t num_tokens) const;

  /// True if a new request with `num_tokens` tokens would fit right now.
  /// @throws std::invalid_argument if num_tokens < 0.
  bool can_allocate(std::int32_t num_tokens) const;

  /// Allocates blocks for a new request's prompt (prefill).
  /// @return false (and changes nothing) if there are not enough free blocks.
  /// @throws std::invalid_argument if num_tokens < 1.
  /// @throws std::logic_error if `id` already holds blocks.
  [[nodiscard]] bool allocate(RequestId id, std::int32_t num_tokens);

  /// Adds one token to `id`; takes a new block only when the last one is full.
  /// @return false (and changes nothing) if a new block is needed but none is
  /// free.
  /// @throws std::logic_error if `id` holds no blocks.
  [[nodiscard]] bool append_token(RequestId id);

  /// Releases all blocks of `id` (finished or preempted). Afterwards `id`
  /// holds nothing and may be allocated again.
  /// @throws std::logic_error if `id` holds no blocks.
  void free(RequestId id);

  /// True if `id` currently holds blocks.
  bool has_allocation(RequestId id) const;

  /// Number of tokens stored for `id`.
  /// @throws std::logic_error if `id` holds no blocks.
  std::int32_t num_tokens(RequestId id) const;

  std::int32_t num_free_blocks() const;
  std::int32_t num_total_blocks() const;
  std::int32_t block_size() const;  // tokens per block
  double utilization() const;       // used blocks / total blocks

  /// The request's block table, in logical order (for tests and debugging).
  /// @throws std::logic_error if `id` holds no blocks.
  const std::vector<BlockId>& block_table(RequestId id) const;

 private:
  struct Allocation {
    std::vector<BlockId> blocks;  // logical block index -> physical block id
    std::int32_t num_tokens = 0;
  };

  const Allocation& find_or_throw(RequestId id) const;
  Allocation& find_or_throw(RequestId id);

  std::int32_t num_blocks_;
  std::int32_t block_size_;
  // Stack of free physical blocks; the next block handed out is back().
  std::vector<BlockId> free_blocks_;
  std::unordered_map<RequestId, Allocation> allocations_;
};

}  // namespace infsim
