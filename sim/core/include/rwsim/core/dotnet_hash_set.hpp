#pragma once

// System.Collections.Generic.HashSet<T> as the game's runtime enumerates it,
// for the sets whose iteration order reaches a result. The set keeps an array
// of slots: Add takes the most recently freed slot, otherwise the next unused
// one, and enumeration walks the used slots in slot order, so the order
// depends only on the sequence of adds and removes, never on hash values.
// Removing the last element resets the slots (HashSet.Remove). The lookup
// index is an unordered_map that is never iterated. As with the C#
// enumerator, the set must not change while it is being enumerated.

#include <cstddef>
#include <functional>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace rwsim::dotnet {

template <class T, class Hash = std::hash<T>>
class HashSet {
  struct Slot {
    T value;
    bool used = false;
    // HashSet.Slot.next: the next free slot while this one is free.
    int next = -1;
  };

 public:
  class const_iterator {
   public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = T;
    using difference_type = std::ptrdiff_t;
    using pointer = const T*;
    using reference = const T&;

    const_iterator() = default;
    reference operator*() const { return (*slots_)[index_].value; }
    pointer operator->() const { return &(*slots_)[index_].value; }
    const_iterator& operator++() {
      ++index_;
      skip_free();
      return *this;
    }
    const_iterator operator++(int) {
      const_iterator copy = *this;
      ++*this;
      return copy;
    }
    friend bool operator==(const const_iterator& a, const const_iterator& b) { return a.index_ == b.index_; }

   private:
    friend class HashSet;
    const_iterator(const std::vector<Slot>* slots, std::size_t index) : slots_(slots), index_(index) { skip_free(); }
    void skip_free() {
      while (index_ < slots_->size() && !(*slots_)[index_].used) ++index_;
    }

    const std::vector<Slot>* slots_ = nullptr;
    std::size_t index_ = 0;
  };

  // HashSet.Add (AddIfNotPresent): false when the value is already present.
  bool add(const T& value) {
    if (index_.contains(value)) return false;
    int slot = free_list_;
    if (slot >= 0) {
      free_list_ = slots_[slot].next;
      slots_[slot] = Slot{value, true, -1};
    } else {
      slot = static_cast<int>(slots_.size());
      slots_.push_back(Slot{value, true, -1});
    }
    index_.emplace(value, slot);
    ++count_;
    return true;
  }

  // HashSet.Remove: the freed slot heads the free list, and the last removal
  // empties the slot array.
  bool remove(const T& value) {
    const auto it = index_.find(value);
    if (it == index_.end()) return false;
    const int slot = it->second;
    index_.erase(it);
    --count_;
    if (count_ == 0) {
      slots_.clear();
      free_list_ = -1;
    } else {
      slots_[slot].used = false;
      slots_[slot].next = free_list_;
      free_list_ = slot;
    }
    return true;
  }

  // HashSet.Clear.
  void clear() {
    slots_.clear();
    index_.clear();
    free_list_ = -1;
    count_ = 0;
  }

  bool contains(const T& value) const { return index_.contains(value); }
  int count() const { return count_; }
  bool empty() const { return count_ == 0; }

  const_iterator begin() const { return const_iterator(&slots_, 0); }
  const_iterator end() const { return const_iterator(&slots_, slots_.size()); }

  // The elements in enumeration order.
  std::vector<T> to_vector() const { return std::vector<T>(begin(), end()); }

 private:
  std::vector<Slot> slots_;
  std::unordered_map<T, int, Hash> index_;
  int free_list_ = -1;
  int count_ = 0;
};

}  // namespace rwsim::dotnet
