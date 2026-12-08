#include "infsim/block_manager.h"

#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>

namespace infsim {
namespace {

std::string id_message(RequestId id, const char* what) {
  return "request " + std::to_string(id) + ": " + what;
}

}  // namespace

BlockManager::BlockManager(std::int32_t num_blocks, std::int32_t block_size)
    : num_blocks_(num_blocks), block_size_(block_size) {
  if (num_blocks < 1) {
    throw std::invalid_argument("num_blocks: must be >= 1");
  }
  if (block_size < 1) {
    throw std::invalid_argument("block_size: must be >= 1");
  }

  // All blocks start free. Push in reverse so blocks are handed out in
  // ascending order (0, 1, 2, ...), which keeps block tables readable.
  free_blocks_.reserve(static_cast<std::size_t>(num_blocks));
  for (BlockId b = num_blocks - 1; b >= 0; --b) {
    free_blocks_.push_back(b);
  }
}

std::int32_t BlockManager::blocks_needed(std::int32_t num_tokens) const {
  if (num_tokens < 0) {
    throw std::invalid_argument("num_tokens: must be >= 0");
  }
  // ceil(num_tokens / block_size_), without overflowing for large num_tokens.
  return num_tokens / block_size_ + (num_tokens % block_size_ != 0);
}

bool BlockManager::can_allocate(std::int32_t num_tokens) const {
  return num_free_blocks() >= blocks_needed(num_tokens);
}

bool BlockManager::allocate(RequestId id, std::int32_t num_tokens) {
  if (num_tokens < 1) {
    throw std::invalid_argument("num_tokens: must be >= 1");
  }
  if (allocations_.contains(id)) {
    throw std::logic_error(id_message(id, "already holds blocks"));
  }
  if (!can_allocate(num_tokens)) return false;

  // Take the top n_blocks entries of the free stack, in pop order. The free
  // list is only shrunk after the allocation is recorded, so if anything
  // throws, no block is lost.
  const auto n_blocks = static_cast<std::size_t>(blocks_needed(num_tokens));
  std::vector<BlockId> blocks(free_blocks_.rbegin(),
                              free_blocks_.rbegin() + n_blocks);
  allocations_.emplace(id, Allocation{std::move(blocks), num_tokens});
  free_blocks_.resize(free_blocks_.size() - n_blocks);
  return true;
}

bool BlockManager::append_token(RequestId id) {
  Allocation& alloc = find_or_throw(id);

  // A request never holds an empty block, so its last block is full exactly
  // when num_tokens == blocks.size() * block_size_.
  const bool last_block_full = alloc.num_tokens % block_size_ == 0;
  if (last_block_full) {
    if (free_blocks_.empty()) return false;
    alloc.blocks.push_back(free_blocks_.back());  // may throw: pop after
    free_blocks_.pop_back();
  }
  ++alloc.num_tokens;
  return true;
}

void BlockManager::free(RequestId id) {
  auto it = allocations_.find(id);
  if (it == allocations_.end()) {
    throw std::logic_error(id_message(id, "holds no blocks"));
  }
  // free_blocks_ has capacity num_blocks_ (reserved in the constructor), so
  // these push_backs never reallocate and cannot throw.
  const std::vector<BlockId>& blocks = it->second.blocks;
  free_blocks_.insert(free_blocks_.end(), blocks.rbegin(), blocks.rend());
  allocations_.erase(it);
}

bool BlockManager::has_allocation(RequestId id) const {
  return allocations_.contains(id);
}

std::int32_t BlockManager::num_tokens(RequestId id) const {
  return find_or_throw(id).num_tokens;
}

std::int32_t BlockManager::num_free_blocks() const {
  return static_cast<std::int32_t>(free_blocks_.size());
}

std::int32_t BlockManager::num_total_blocks() const { return num_blocks_; }

std::int32_t BlockManager::block_size() const { return block_size_; }

double BlockManager::utilization() const {
  return static_cast<double>(num_blocks_ - num_free_blocks()) / num_blocks_;
}

const std::vector<BlockId>& BlockManager::block_table(RequestId id) const {
  return find_or_throw(id).blocks;
}

const BlockManager::Allocation& BlockManager::find_or_throw(
    RequestId id) const {
  auto it = allocations_.find(id);
  if (it == allocations_.end()) {
    throw std::logic_error(id_message(id, "holds no blocks"));
  }
  return it->second;
}

BlockManager::Allocation& BlockManager::find_or_throw(RequestId id) {
  return const_cast<Allocation&>(std::as_const(*this).find_or_throw(id));
}

}  // namespace infsim
