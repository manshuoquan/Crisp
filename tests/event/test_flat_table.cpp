// Unit tests: CtFlatTable (E1 flat dispatch tables, docs 08 §4 T1/T2).
//
// Part of the CRISP event subsystem (crisp::event::detail). Verifies binary
// search correctness, key ordering, COW-copy independence and the
// unordered_map-compatible operator[] (existing key returns existing value).
// Hand-written test doubles only (no mock framework).

#include "event/ct_flat_table.h"

#include <cstdint>
#include <vector>

#include "test_harness.h"

using crisp::event::detail::CtFlatTable;

namespace {

TEST_CASE(flat_table_find_handles_empty_and_single_element)
{
    CtFlatTable<int> empty;
    EXPECT_TRUE(empty.find(0u) == nullptr); // lower_bound on empty range
    EXPECT_EQ(empty.size(), 0u);

    CtFlatTable<int> single;
    single[42u] = 7;
    EXPECT_TRUE(single.find(41u) == nullptr); // below the only key
    const int* found = single.find(42u);
    EXPECT_TRUE(found != nullptr);
    if (found != nullptr)
        EXPECT_EQ(*found, 7);
    EXPECT_TRUE(single.find(43u) == nullptr); // above the only key
}

TEST_CASE(flat_table_find_returns_correct_values)
{
    CtFlatTable<std::vector<int>> table;
    // Insert in shuffled order; keys 10/20/30/40/50.
    table[40u].push_back(4);
    table[10u].push_back(1);
    table[30u].push_back(3);
    table[50u].push_back(5);
    table[20u].push_back(2);

    EXPECT_EQ(table.size(), 5u);
    for (std::uint64_t key = 10; key <= 50; key += 10) {
        const std::vector<int>* value = table.find(key);
        EXPECT_TRUE(value != nullptr);
        if (value != nullptr) {
            EXPECT_EQ(value->size(), 1u);
            EXPECT_EQ((*value)[0], static_cast<int>(key / 10));
        }
    }
    EXPECT_TRUE(table.find(0u) == nullptr);
    EXPECT_TRUE(table.find(25u) == nullptr); // between keys -> not found
    EXPECT_TRUE(table.find(60u) == nullptr); // past last key
}

TEST_CASE(flat_table_is_ordered_after_shuffled_insert)
{
    CtFlatTable<int> table;
    table[50u] = 5;
    table[10u] = 1;
    table[30u] = 3;
    table[20u] = 2;
    table[40u] = 4;

    std::uint64_t prev = 0;
    bool first = true;
    for (const auto& slot : table) {
        if (!first)
            EXPECT_TRUE(prev < slot.first); // strictly ascending
        prev = slot.first;
        first = false;
    }
    EXPECT_EQ(table.size(), 5u);
}

TEST_CASE(flat_table_cow_copy_is_independent)
{
    CtFlatTable<std::vector<int>> original;
    original[10u].push_back(1);
    original[20u].push_back(2);

    // COW copy: a full value copy, then mutate the copy (docs §3 D2).
    CtFlatTable<std::vector<int>> copy = original;
    copy[10u].push_back(99);
    copy[30u].push_back(3);

    const std::vector<int>* o10 = original.find(10u);
    const std::vector<int>* c10 = copy.find(10u);
    EXPECT_TRUE(o10 != nullptr && c10 != nullptr);
    if (o10 && c10) {
        EXPECT_EQ(o10->size(), 1u);
        EXPECT_EQ(c10->size(), 2u);
        EXPECT_EQ((*o10)[0], 1);
        EXPECT_EQ((*c10)[1], 99);
    }
    EXPECT_TRUE(original.find(30u) == nullptr);
    EXPECT_TRUE(copy.find(30u) != nullptr);
    EXPECT_EQ(original.size(), 2u);
    EXPECT_EQ(copy.size(), 3u);
}

TEST_CASE(flat_table_operator_brackets_existing_key_returns_same_value)
{
    // unordered_map::[] semantics (docs §3 D6): repeated registration must
    // append to the EXISTING vector, never create a duplicate key/slot.
    CtFlatTable<std::vector<int>> table;
    table[10u].push_back(1);
    table[10u].push_back(2);
    table[20u].push_back(3);
    table[10u].push_back(4);

    EXPECT_EQ(table.size(), 2u); // still two keys
    const std::vector<int>* value = table.find(10u);
    EXPECT_TRUE(value != nullptr);
    if (value != nullptr) {
        EXPECT_EQ(value->size(), 3u);
        EXPECT_EQ((*value)[0], 1);
        EXPECT_EQ((*value)[1], 2);
        EXPECT_EQ((*value)[2], 4);
    }
}

} // namespace
