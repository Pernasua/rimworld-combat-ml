// The .NET introsort port. The expected orders of tied elements were derived
// by hand from ArraySortHelper<T> (see the comments) and confirmed with a C#
// console program run on the .NET 10.0.10 arm64 runtime, whose
// List<T>.Sort(Comparison<T>) runs the same algorithm as the game's mscorlib.

#include <cstdint>
#include <limits>
#include <vector>

#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

namespace {

struct Item {
  int key;
  int id;
};

std::vector<int> ids_after_sort(std::vector<Item> items) {
  dotnet::sort(items, [](const Item& a, const Item& b) { return dotnet::compare_to(a.key, b.key); });
  std::vector<int> ids;
  for (const Item& item : items) ids.push_back(item.id);
  return ids;
}

bool sorted_by_key(const std::vector<Item>& items) {
  for (std::size_t i = 1; i < items.size(); ++i) {
    if (items[i - 1].key > items[i].key) return false;
  }
  return true;
}

}  // namespace

TEST_CASE("Introsort leaves tied elements in the order of one partition and two insertion sorts") {
  // 17 elements with keys 1,0,1,0,...,1 (ids 0..16). The median of positions
  // 0, 8 and 16 swaps nothing (all key 1); the pivot (id 8) is parked at
  // position 15 and id 15 moves to position 8. The left scan stops at each key
  // 1 and the right scan at every element, since nothing sorts after the
  // pivot. The scans swap positions 2 and 14, 4 and 13, 6 and 12, then 10 and
  // 11, and cross (left at 11, right at 10); the pivot returns to position 11
  // and id 10 goes to position 15. The parts [0, 10] (ids 0, 1, 14, 3, 13, 5,
  // 12, 7, 15, 9, 11) and [12, 16] (ids 6, 4, 2, 10, 16) are insertion sorted,
  // which keeps ties in their current order.
  std::vector<Item> items;
  for (int i = 0; i < 17; ++i) items.push_back({i % 2 == 0 ? 1 : 0, i});
  const std::vector<int> expected{1, 3, 13, 5, 7, 15, 9, 11, 0, 14, 12, 8, 6, 4, 2, 10, 16};
  CHECK(ids_after_sort(items) == expected);
}

TEST_CASE("Introsort permutes equal keys through the partition exchange") {
  // 17 equal keys: the pivot id 8 moves to position 15 (id 15 to position 8),
  // the scans stop at every element, so positions 1..7 swap with 14..8, then
  // the pivot swap puts id 8 back at position 8 and id 7 at position 15. Both
  // halves are insertion sorted and keep that order.
  std::vector<Item> items;
  for (int i = 0; i < 17; ++i) items.push_back({0, i});
  const std::vector<int> expected{0, 14, 13, 12, 11, 10, 9, 15, 8, 6, 5, 4, 3, 2, 1, 7, 16};
  CHECK(ids_after_sort(items) == expected);
}

TEST_CASE("Introsort uses insertion sort for 4 to 16 elements, which is stable") {
  for (int n = 4; n <= 16; ++n) {
    std::vector<Item> items;
    for (int i = 0; i < n; ++i) items.push_back({(i * 7) % 3, i});
    const std::vector<int> ids = ids_after_sort(items);
    // Equal keys keep their id order: ids with the same key appear in increasing order.
    std::vector<int> last_id_for_key(3, -1);
    bool stable = true;
    for (const int id : ids) {
      const int key = (id * 7) % 3;
      if (id < last_id_for_key[static_cast<std::size_t>(key)]) stable = false;
      last_id_for_key[static_cast<std::size_t>(key)] = id;
    }
    CHECK(stable);
  }
}

TEST_CASE("Introsort sorts 3 elements by compare and swap, which is unstable") {
  // Keys 1,1,0 (ids 0,1,2): positions 0 and 1 tie and stay, 0 and 2 swap, then
  // 1 and 2 tie and stay, so the equal keys come out reversed. Insertion sort
  // would give ids 2,0,1.
  const std::vector<int> expected{2, 1, 0};
  CHECK(ids_after_sort({{1, 0}, {1, 1}, {0, 2}}) == expected);
  // Two elements swap only when the first sorts after the second.
  const std::vector<int> expected_pair{0, 1};
  CHECK(ids_after_sort({{5, 0}, {5, 1}}) == expected_pair);
}

TEST_CASE("Introsort tie orders match the C# run for longer inputs") {
  // Both sequences were printed by the C# program: 40 items with key i % 5,
  // and 100 items whose keys come from the LCG below.
  std::vector<Item> mod5;
  for (int i = 0; i < 40; ++i) mod5.push_back({i % 5, i});
  const std::vector<int> expected_mod5{0,  30, 25, 5,  20, 15, 35, 10, 26, 21, 31, 16, 1,  36, 11, 6,  12, 27, 2,  37,
                                       22, 17, 7,  32, 18, 23, 3,  8,  28, 33, 13, 38, 34, 19, 24, 14, 9,  4,  29, 39};
  CHECK(ids_after_sort(mod5) == expected_mod5);

  std::vector<Item> lcg;
  std::uint32_t s = 12345u;
  for (int i = 0; i < 100; ++i) {
    s = s * 1103515245u + 12345u;
    lcg.push_back({static_cast<int>((s >> 16) % 7u), i});
  }
  const std::vector<int> expected_lcg{
      0,  86, 74, 69, 57, 55, 52, 22, 21, 18, 15, 12, 99, 1,  92, 5,  70, 51, 26, 23, 71, 39, 81, 19, 43,
      78, 77, 46, 82, 33, 63, 47, 6,  73, 48, 30, 4,  25, 24, 94, 20, 59, 17, 66, 72, 58, 68, 61, 54, 13,
      85, 89, 90, 91, 29, 93, 27, 8,  96, 14, 40, 87, 95, 97, 65, 56, 49, 10, 11, 36, 42, 45, 16, 9,  32,
      38, 64, 80, 41, 76, 67, 2,  60, 3,  53, 44, 79, 7,  28, 31, 35, 88, 50, 37, 98, 84, 83, 75, 34, 62};
  CHECK(ids_after_sort(lcg) == expected_lcg);
}

TEST_CASE("Heapsort runs at depth limit zero and rotates equal keys") {
  // With every key equal, DownHeap never moves anything, so the heap phase is
  // the plain sequence of swaps of position 0 with positions 16, 15, ..., 1:
  // a rotation of the ids one place to the left.
  std::vector<Item> items;
  for (int i = 0; i < 17; ++i) items.push_back({0, i});
  dotnet::introsort(items.begin(), items.end(),
                    [](const Item& a, const Item& b) { return dotnet::compare_to(a.key, b.key); }, 0);
  std::vector<int> ids;
  for (const Item& item : items) ids.push_back(item.id);
  const std::vector<int> expected{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 0};
  CHECK(ids == expected);

  std::vector<Item> reversed;
  for (int i = 0; i < 40; ++i) reversed.push_back({40 - i, i});
  dotnet::introsort(reversed.begin(), reversed.end(),
                    [](const Item& a, const Item& b) { return dotnet::compare_to(a.key, b.key); }, 0);
  CHECK(sorted_by_key(reversed));
}

TEST_CASE("Introsort sorts a long pseudo random input") {
  std::vector<Item> items;
  std::uint32_t s = 2024u;
  for (int i = 0; i < 5000; ++i) {
    s = s * 1664525u + 1013904223u;
    items.push_back({static_cast<int>(s >> 20), i});
  }
  dotnet::sort(items, [](const Item& a, const Item& b) { return dotnet::compare_to(a.key, b.key); });
  CHECK(sorted_by_key(items));
  CHECK_EQ(items.size(), std::size_t{5000});
}

TEST_CASE("Depth limit is twice FloorLog2PlusOne of the count") {
  // GenRadial sorts 25600 cells: 15 halvings reach zero, so the limit is 30.
  CHECK_EQ(dotnet::introsort_depth_limit(25600), 30);
  CHECK_EQ(dotnet::introsort_depth_limit(17), 10);
  CHECK_EQ(dotnet::introsort_depth_limit(16), 10);
  CHECK_EQ(dotnet::introsort_depth_limit(15), 8);
  CHECK_EQ(dotnet::introsort_depth_limit(1), 2);
}

TEST_CASE("compare_to follows Int32.CompareTo and Single.CompareTo") {
  CHECK_EQ(dotnet::compare_to(1, 2), -1);
  CHECK_EQ(dotnet::compare_to(2, 2), 0);
  CHECK_EQ(dotnet::compare_to(3, 2), 1);
  const float nan = std::numeric_limits<float>::quiet_NaN();
  CHECK_EQ(dotnet::compare_to(1.0f, 2.0f), -1);
  CHECK_EQ(dotnet::compare_to(2.0f, 2.0f), 0);
  CHECK_EQ(dotnet::compare_to(nan, 1.0f), -1);
  CHECK_EQ(dotnet::compare_to(1.0f, nan), 1);
  CHECK_EQ(dotnet::compare_to(nan, nan), 0);
}
