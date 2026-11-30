#include "infsim/block_manager.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <iterator>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace infsim {
namespace {

using ::testing::ElementsAre;

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

TEST(BlockManagerTest, ConstructorRejectsInvalidArguments) {
  EXPECT_THROW(BlockManager(0, 16), std::invalid_argument);
  EXPECT_THROW(BlockManager(-1, 16), std::invalid_argument);
  EXPECT_THROW(BlockManager(8, 0), std::invalid_argument);
  EXPECT_THROW(BlockManager(8, -4), std::invalid_argument);
}

TEST(BlockManagerTest, StartsEmpty) {
  BlockManager bm(8, 16);
  EXPECT_EQ(bm.num_total_blocks(), 8);
  EXPECT_EQ(bm.num_free_blocks(), 8);
  EXPECT_DOUBLE_EQ(bm.utilization(), 0.0);
  EXPECT_FALSE(bm.has_allocation(0));
}

// ---------------------------------------------------------------------------
// blocks_needed / can_allocate
// ---------------------------------------------------------------------------

TEST(BlockManagerTest, BlocksNeededIsCeilDivision) {
  BlockManager bm(8, 16);
  EXPECT_EQ(bm.blocks_needed(0), 0);
  EXPECT_EQ(bm.blocks_needed(1), 1);
  EXPECT_EQ(bm.blocks_needed(15), 1);
  EXPECT_EQ(bm.blocks_needed(16), 1);
  EXPECT_EQ(bm.blocks_needed(17), 2);
  EXPECT_EQ(bm.blocks_needed(32), 2);
  EXPECT_EQ(bm.blocks_needed(33), 3);
}

TEST(BlockManagerTest, BlocksNeededDoesNotOverflow) {
  constexpr auto kMax = std::numeric_limits<std::int32_t>::max();
  EXPECT_EQ(BlockManager(1, 1).blocks_needed(kMax), kMax);
  EXPECT_EQ(BlockManager(1, 16).blocks_needed(kMax), kMax / 16 + 1);
}

TEST(BlockManagerTest, BlocksNeededRejectsNegative) {
  BlockManager bm(8, 16);
  EXPECT_THROW(bm.blocks_needed(-1), std::invalid_argument);
  EXPECT_THROW(bm.can_allocate(-1), std::invalid_argument);
}

TEST(BlockManagerTest, CanAllocateComparesAgainstFreeBlocks) {
  BlockManager bm(4, 16);
  EXPECT_TRUE(bm.can_allocate(64));   // exactly 4 blocks
  EXPECT_FALSE(bm.can_allocate(65));  // 5 blocks
  ASSERT_TRUE(bm.allocate(0, 32));
  EXPECT_TRUE(bm.can_allocate(32));
  EXPECT_FALSE(bm.can_allocate(33));
}

// ---------------------------------------------------------------------------
// allocate
// ---------------------------------------------------------------------------

TEST(BlockManagerTest, AllocateTakesCeilBlocksInAscendingOrder) {
  BlockManager bm(8, 16);
  ASSERT_TRUE(bm.allocate(7, 40));  // 3 blocks
  EXPECT_TRUE(bm.has_allocation(7));
  EXPECT_EQ(bm.num_tokens(7), 40);
  EXPECT_THAT(bm.block_table(7), ElementsAre(0, 1, 2));
  EXPECT_EQ(bm.num_free_blocks(), 5);
  EXPECT_DOUBLE_EQ(bm.utilization(), 3.0 / 8.0);

  ASSERT_TRUE(bm.allocate(8, 1));
  EXPECT_THAT(bm.block_table(8), ElementsAre(3));
}

TEST(BlockManagerTest, AllocateCanFillEveryBlock) {
  BlockManager bm(4, 16);
  ASSERT_TRUE(bm.allocate(0, 64));
  EXPECT_EQ(bm.num_free_blocks(), 0);
  EXPECT_DOUBLE_EQ(bm.utilization(), 1.0);
}

TEST(BlockManagerTest, AllocateFailureChangesNothing) {
  BlockManager bm(4, 16);
  ASSERT_TRUE(bm.allocate(0, 40));   // 3 blocks, 1 free
  EXPECT_FALSE(bm.allocate(1, 17));  // needs 2
  EXPECT_FALSE(bm.has_allocation(1));
  EXPECT_EQ(bm.num_free_blocks(), 1);
  EXPECT_THAT(bm.block_table(0), ElementsAre(0, 1, 2));
  // The failed id can still be allocated later.
  EXPECT_TRUE(bm.allocate(1, 16));
}

TEST(BlockManagerTest, AllocateRejectsDuplicateId) {
  BlockManager bm(8, 16);
  ASSERT_TRUE(bm.allocate(0, 10));
  EXPECT_THROW((void)bm.allocate(0, 10), std::logic_error);
  EXPECT_EQ(bm.num_free_blocks(), 7);
}

TEST(BlockManagerTest, AllocateRejectsNonPositiveTokens) {
  BlockManager bm(8, 16);
  EXPECT_THROW((void)bm.allocate(0, 0), std::invalid_argument);
  EXPECT_THROW((void)bm.allocate(0, -3), std::invalid_argument);
  EXPECT_FALSE(bm.has_allocation(0));
}

// ---------------------------------------------------------------------------
// append_token
// ---------------------------------------------------------------------------

TEST(BlockManagerTest, AppendTakesNewBlockOnlyWhenLastIsFull) {
  BlockManager bm(8, 4);
  ASSERT_TRUE(bm.allocate(0, 3));  // 1 block, 3/4 full
  EXPECT_EQ(bm.num_free_blocks(), 7);

  ASSERT_TRUE(bm.append_token(0));  // 4 tokens: still 1 block
  EXPECT_EQ(bm.block_table(0).size(), 1u);
  EXPECT_EQ(bm.num_free_blocks(), 7);

  ASSERT_TRUE(bm.append_token(0));  // 5 tokens: second block
  EXPECT_EQ(bm.block_table(0).size(), 2u);
  EXPECT_EQ(bm.num_free_blocks(), 6);
  EXPECT_EQ(bm.num_tokens(0), 5);

  for (int i = 0; i < 3; ++i) ASSERT_TRUE(bm.append_token(0));  // 8 tokens
  EXPECT_EQ(bm.block_table(0).size(), 2u);
  ASSERT_TRUE(bm.append_token(0));  // 9 tokens
  EXPECT_EQ(bm.block_table(0).size(), 3u);
}

TEST(BlockManagerTest, AppendWithBlockSizeOneTakesBlockEveryToken) {
  BlockManager bm(3, 1);
  ASSERT_TRUE(bm.allocate(0, 1));
  ASSERT_TRUE(bm.append_token(0));
  ASSERT_TRUE(bm.append_token(0));
  EXPECT_EQ(bm.num_free_blocks(), 0);
  EXPECT_FALSE(bm.append_token(0));
}

TEST(BlockManagerTest, AppendFailsWhenFullAndChangesNothing) {
  BlockManager bm(2, 4);
  ASSERT_TRUE(bm.allocate(0, 4));  // block 0 full
  ASSERT_TRUE(bm.allocate(1, 4));  // block 1 full, nothing free

  EXPECT_FALSE(bm.append_token(0));
  EXPECT_EQ(bm.num_tokens(0), 4);
  EXPECT_THAT(bm.block_table(0), ElementsAre(0));
  EXPECT_EQ(bm.num_free_blocks(), 0);
}

TEST(BlockManagerTest, AppendSucceedsWhenFullButLastBlockHasRoom) {
  BlockManager bm(1, 4);
  ASSERT_TRUE(bm.allocate(0, 2));
  EXPECT_EQ(bm.num_free_blocks(), 0);
  EXPECT_TRUE(bm.append_token(0));
  EXPECT_TRUE(bm.append_token(0));
  EXPECT_FALSE(bm.append_token(0));
  EXPECT_EQ(bm.num_tokens(0), 4);
}

TEST(BlockManagerTest, AppendUnknownIdThrows) {
  BlockManager bm(8, 16);
  EXPECT_THROW((void)bm.append_token(42), std::logic_error);
}

// ---------------------------------------------------------------------------
// free
// ---------------------------------------------------------------------------

TEST(BlockManagerTest, FreeReturnsAllBlocksAndForgetsRequest) {
  BlockManager bm(8, 16);
  ASSERT_TRUE(bm.allocate(0, 40));
  bm.free(0);
  EXPECT_FALSE(bm.has_allocation(0));
  EXPECT_EQ(bm.num_free_blocks(), 8);
  EXPECT_DOUBLE_EQ(bm.utilization(), 0.0);
  EXPECT_THROW(bm.block_table(0), std::logic_error);
  EXPECT_THROW(bm.num_tokens(0), std::logic_error);
}

TEST(BlockManagerTest, FreeTwiceThrows) {
  BlockManager bm(8, 16);
  ASSERT_TRUE(bm.allocate(0, 40));
  bm.free(0);
  EXPECT_THROW(bm.free(0), std::logic_error);
  EXPECT_EQ(bm.num_free_blocks(), 8);  // no block returned twice
}

TEST(BlockManagerTest, FreeUnknownIdThrows) {
  BlockManager bm(8, 16);
  EXPECT_THROW(bm.free(0), std::logic_error);
}

TEST(BlockManagerTest, FreedIdCanBeAllocatedAgain) {
  BlockManager bm(4, 16);
  ASSERT_TRUE(bm.allocate(0, 64));
  bm.free(0);  // e.g. preempted with recomputation
  ASSERT_TRUE(bm.allocate(0, 64));
  EXPECT_EQ(bm.num_free_blocks(), 0);
}

TEST(BlockManagerTest, FreedBlocksAreReusedByOthers) {
  BlockManager bm(4, 16);
  ASSERT_TRUE(bm.allocate(0, 32));  // blocks 0, 1
  ASSERT_TRUE(bm.allocate(1, 32));  // blocks 2, 3
  bm.free(0);
  ASSERT_TRUE(bm.allocate(2, 32));
  EXPECT_THAT(bm.block_table(2), ElementsAre(0, 1));
  EXPECT_THAT(bm.block_table(1), ElementsAre(2, 3));
}

// ---------------------------------------------------------------------------
// Randomized invariant check
// ---------------------------------------------------------------------------

// Runs random allocate / append / free operations against a simple model and
// checks after every step that:
//   - every physical block is owned by at most one request,
//   - used + free blocks == total,
//   - each request holds exactly blocks_needed(num_tokens) blocks.
TEST(BlockManagerTest, RandomOperationsKeepInvariants) {
  constexpr std::int32_t kBlocks = 64;
  constexpr std::int32_t kBlockSize = 8;
  BlockManager bm(kBlocks, kBlockSize);
  std::unordered_map<RequestId, std::int32_t> model;  // id -> tokens
  std::mt19937_64 rng(7);
  RequestId next_id = 0;

  for (int step = 0; step < 20'000; ++step) {
    const int op = static_cast<int>(rng() % 3);
    if (op == 0 || model.empty()) {
      const auto tokens = static_cast<std::int32_t>(1 + rng() % 100);
      const bool fits = bm.can_allocate(tokens);
      ASSERT_EQ(bm.allocate(next_id, tokens), fits);
      if (fits) model[next_id] = tokens;
      ++next_id;
    } else {
      auto it = model.begin();
      std::advance(it, static_cast<long>(rng() % model.size()));
      if (op == 1) {
        if (bm.append_token(it->first)) ++it->second;
      } else {
        bm.free(it->first);
        model.erase(it);
      }
    }

    std::set<BlockId> owned;
    std::int32_t used = 0;
    for (const auto& [id, tokens] : model) {
      ASSERT_EQ(bm.num_tokens(id), tokens);
      const auto& table = bm.block_table(id);
      ASSERT_EQ(static_cast<std::int32_t>(table.size()),
                bm.blocks_needed(tokens));
      for (BlockId b : table) {
        ASSERT_GE(b, 0);
        ASSERT_LT(b, kBlocks);
        ASSERT_TRUE(owned.insert(b).second) << "block " << b << " shared";
      }
      used += static_cast<std::int32_t>(table.size());
    }
    ASSERT_EQ(used + bm.num_free_blocks(), kBlocks) << "step " << step;
  }
}

}  // namespace
}  // namespace infsim
