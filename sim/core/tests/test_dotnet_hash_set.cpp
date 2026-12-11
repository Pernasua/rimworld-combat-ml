// The HashSet slot order. Each expected order follows HashSet.AddIfNotPresent
// (the free-list head first, else slot lastIndex++) and HashSet.Remove (the
// freed slot becomes the free-list head; the last removal resets lastIndex and
// the free list), with enumeration in slot order.

#include <vector>

#include "rwsim/core/dotnet_hash_set.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("hash set enumerates adds in slot order") {
  dotnet::HashSet<int> set;
  CHECK(set.add(1));
  CHECK(set.add(2));
  CHECK(set.add(3));
  // Slots 0, 1, 2.
  CHECK(set.to_vector() == std::vector<int>({1, 2, 3}));
  CHECK_EQ(set.count(), 3);
  CHECK(set.contains(2));
  CHECK(!set.contains(4));
  // A duplicate changes nothing.
  CHECK(!set.add(2));
  CHECK(set.to_vector() == std::vector<int>({1, 2, 3}));
}

TEST_CASE("hash set reuses the most recently freed slot") {
  dotnet::HashSet<int> set;
  set.add(1);
  set.add(2);
  set.add(3);
  CHECK(set.remove(2));
  // Slot 1 is free: [1, -, 3].
  CHECK(set.to_vector() == std::vector<int>({1, 3}));
  set.add(4);
  // 4 takes slot 1: [1, 4, 3].
  CHECK(set.to_vector() == std::vector<int>({1, 4, 3}));
  set.remove(1);
  set.remove(4);
  // Free list: slot 1 (freed last), then slot 0.
  set.add(5);
  CHECK(set.to_vector() == std::vector<int>({5, 3}));
  set.add(6);
  CHECK(set.to_vector() == std::vector<int>({6, 5, 3}));
  CHECK(!set.remove(7));
  CHECK_EQ(set.count(), 3);
}

TEST_CASE("hash set resets its slots when the last element is removed") {
  dotnet::HashSet<int> set;
  set.add(1);
  set.add(2);
  set.remove(1);
  set.remove(2);
  CHECK(set.empty());
  // Without the reset, 3 would take slot 1 (the free-list head) and 4 slot 0,
  // giving [4, 3]; after it both append from slot 0.
  set.add(3);
  set.add(4);
  CHECK(set.to_vector() == std::vector<int>({3, 4}));
  set.clear();
  CHECK(set.empty());
  set.add(5);
  CHECK(set.to_vector() == std::vector<int>({5}));
  int seen = 0;
  for (int value : set) seen += value;
  CHECK_EQ(seen, 5);
}
