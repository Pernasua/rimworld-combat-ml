#pragma once

// The defs of one type in load order, as Verse.DefDatabase<T> holds them. A def's
// index is its position here. Defs never move once created, so pointers to them
// stay valid for the life of the pack.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace rwsim {

namespace registry_detail {
struct NameHash {
  using is_transparent = void;
  std::size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
};
}  // namespace registry_detail

template <class T>
class Registry {
 public:
  Registry() = default;
  Registry(const Registry&) = delete;
  Registry& operator=(const Registry&) = delete;

  // Appends a def with this name. Names are unique within a type; the pack has
  // already applied mod replacement, so a repeat is an error.
  T& create(std::string_view name) {
    if (defs_.size() >= 0xFFFF) throw std::length_error(std::string(T::kTypeName) + ": too many defs");
    auto [it, inserted] = by_name_.try_emplace(std::string(name), defs_.size());
    if (!inserted) {
      throw std::invalid_argument(std::string(T::kTypeName) + " " + std::string(name) + " is defined twice");
    }
    T& def = defs_.emplace_back();
    def.def_name = std::string(name);
    def.index = static_cast<std::uint16_t>(defs_.size() - 1);
    return def;
  }

  // Lookup by exact name, as DefDatabase<T>.GetNamedSilentFail.
  const T* find(std::string_view name) const {
    const auto it = by_name_.find(name);
    return it == by_name_.end() ? nullptr : &defs_[it->second];
  }
  T* find(std::string_view name) {
    const auto it = by_name_.find(name);
    return it == by_name_.end() ? nullptr : &defs_[it->second];
  }

  // Throws std::out_of_range naming the type and name.
  const T& get(std::string_view name) const {
    if (const T* def = find(name)) return *def;
    throw std::out_of_range("no " + std::string(T::kTypeName) + " named " + std::string(name));
  }

  std::size_t size() const { return defs_.size(); }
  const T& at(std::size_t index) const { return defs_.at(index); }
  T& at(std::size_t index) { return defs_.at(index); }

  auto begin() const { return defs_.begin(); }
  auto end() const { return defs_.end(); }
  auto begin() { return defs_.begin(); }
  auto end() { return defs_.end(); }

 private:
  std::deque<T> defs_;
  std::unordered_map<std::string, std::size_t, registry_detail::NameHash, std::equal_to<>> by_name_;
};

}  // namespace rwsim
