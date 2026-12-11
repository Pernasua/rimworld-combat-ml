#pragma once

// .NET's List<T>.Sort(Comparison<T>) as the game's runtime runs it:
// System.Collections.Generic.ArraySortHelper<T>.IntrospectiveSort. The sort is
// unstable, so wherever the game sorts a list whose comparison can tie, the
// final order of the tied elements depends on this exact algorithm: compare
// and swap for 2 and 3 elements, insertion sort for partitions of 4 to 16,
// median-of-three quicksort partitioning above that, heapsort once the
// recursion depth limit is reached. The game's mscorlib and modern .NET start
// from the same depth limit (introsort_depth_limit); introsort() takes the
// limit explicitly so a test can show where the heapsort fallback matters.

#include <concepts>
#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

namespace rwsim::dotnet {

// Comparison<T> / IComparer<T>.Compare: negative when a sorts before b, zero when they tie.
template <class Compare, class T>
concept Comparison = requires(Compare& cmp, const T& a, const T& b) {
  { cmp(a, b) } -> std::convertible_to<int>;
};

// ArraySortHelper<T>.IntrosortSizeThreshold.
inline constexpr int kIntrosortSizeThreshold = 16;

namespace detail {

template <class It, class Compare>
void swap_if_greater(It keys, int a, int b, Compare& cmp) {
  // ArraySortHelper<T>.SwapIfGreater.
  if (a != b && cmp(keys[a], keys[b]) > 0) std::swap(keys[a], keys[b]);
}

template <class It, class Compare>
void insertion_sort(It keys, int lo, int hi, Compare& cmp) {
  // ArraySortHelper<T>.InsertionSort: shifts while the new element sorts strictly before.
  for (int i = lo; i < hi; ++i) {
    int j = i;
    auto t = std::move(keys[i + 1]);
    while (j >= lo && cmp(t, keys[j]) < 0) {
      keys[j + 1] = std::move(keys[j]);
      --j;
    }
    keys[j + 1] = std::move(t);
  }
}

template <class It, class Compare>
void down_heap(It keys, int i, int n, int lo, Compare& cmp) {
  // ArraySortHelper<T>.DownHeap with 1-based heap indices.
  auto d = std::move(keys[lo + i - 1]);
  while (i <= n / 2) {
    int child = 2 * i;
    if (child < n && cmp(keys[lo + child - 1], keys[lo + child]) < 0) ++child;
    if (!(cmp(d, keys[lo + child - 1]) < 0)) break;
    keys[lo + i - 1] = std::move(keys[lo + child - 1]);
    i = child;
  }
  keys[lo + i - 1] = std::move(d);
}

template <class It, class Compare>
void heapsort(It keys, int lo, int hi, Compare& cmp) {
  // ArraySortHelper<T>.Heapsort.
  const int n = hi - lo + 1;
  for (int i = n / 2; i >= 1; --i) down_heap(keys, i, n, lo, cmp);
  for (int i = n; i > 1; --i) {
    std::swap(keys[lo], keys[lo + i - 1]);
    down_heap(keys, 1, i - 1, lo, cmp);
  }
}

template <class It, class Compare>
int pick_pivot_and_partition(It keys, int lo, int hi, Compare& cmp) {
  // ArraySortHelper<T>.PickPivotAndPartition: median of lo, middle and hi,
  // pivot parked at hi - 1, both scans stop on elements that tie with it.
  const int middle = lo + (hi - lo) / 2;
  swap_if_greater(keys, lo, middle, cmp);
  swap_if_greater(keys, lo, hi, cmp);
  swap_if_greater(keys, middle, hi, cmp);
  auto pivot = keys[middle];
  std::swap(keys[middle], keys[hi - 1]);
  int left = lo;
  int right = hi - 1;
  while (left < right) {
    while (cmp(keys[++left], pivot) < 0) {
    }
    while (cmp(pivot, keys[--right]) < 0) {
    }
    if (left >= right) break;
    std::swap(keys[left], keys[right]);
  }
  if (left != hi - 1) std::swap(keys[left], keys[hi - 1]);
  return left;
}

template <class It, class Compare>
void intro_sort(It keys, int lo, int hi, int depth_limit, Compare& cmp) {
  // ArraySortHelper<T>.IntroSort: recurse into the right part, loop on the left.
  while (hi > lo) {
    const int partition_size = hi - lo + 1;
    if (partition_size <= kIntrosortSizeThreshold) {
      if (partition_size == 1) return;
      if (partition_size == 2) {
        swap_if_greater(keys, lo, hi, cmp);
        return;
      }
      if (partition_size == 3) {
        swap_if_greater(keys, lo, hi - 1, cmp);
        swap_if_greater(keys, lo, hi, cmp);
        swap_if_greater(keys, hi - 1, hi, cmp);
        return;
      }
      insertion_sort(keys, lo, hi, cmp);
      return;
    }
    if (depth_limit == 0) {
      heapsort(keys, lo, hi, cmp);
      return;
    }
    --depth_limit;
    const int p = pick_pivot_and_partition(keys, lo, hi, cmp);
    intro_sort(keys, p + 1, hi, depth_limit, cmp);
    hi = p - 1;
  }
}

}  // namespace detail

// The limit ArraySortHelper<T>.IntrospectiveSort passes for a list of count
// elements: 2 * IntrospectiveSortUtilities.FloorLog2PlusOne(count), where
// FloorLog2PlusOne counts the halvings that take count to zero.
constexpr int introsort_depth_limit(std::size_t count) {
  int halvings = 0;
  while (count >= 1) {
    count /= 2;
    ++halvings;
  }
  return 2 * halvings;
}

template <std::random_access_iterator It, Comparison<std::iter_value_t<It>> Compare>
void introsort(It first, It last, Compare cmp, int depth_limit) {
  const auto count = last - first;
  if (count < 2) return;
  detail::intro_sort(first, 0, static_cast<int>(count) - 1, depth_limit, cmp);
}

// List<T>.Sort(Comparison<T>).
template <std::random_access_iterator It, Comparison<std::iter_value_t<It>> Compare>
void sort(It first, It last, Compare cmp) {
  introsort(first, last, std::move(cmp), introsort_depth_limit(static_cast<std::size_t>(last - first)));
}

template <class T, Comparison<T> Compare>
void sort(std::vector<T>& items, Compare cmp) {
  sort(items.begin(), items.end(), std::move(cmp));
}

// Int32.CompareTo and Single.CompareTo (NaN sorts before every number and ties with NaN).
constexpr int compare_to(int a, int b) { return a < b ? -1 : (a > b ? 1 : 0); }
constexpr int compare_to(float a, float b) {
  if (a < b) return -1;
  if (a > b) return 1;
  if (a == b) return 0;
  if (a != a) return b != b ? 0 : -1;
  return 1;
}

}  // namespace rwsim::dotnet
