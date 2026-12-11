#pragma once

// The loaded defs: one registry per def type in RWSIM_REGISTERED_DEF_TYPES (the
// vanilla RWSIM_PACK_DEF_TYPES, then Combat Extended's RWSIM_CE_PACK_DEF_TYPES,
// which only a pack set with the CE overlay fills), bound from
// a rwsim-defs-1 pack (docs/data-pack.md) and then resolved the way the game's
// ResolveReferences pass derives data (BodyDef part caches and the like).
//
// A pack set (pack_set.hpp) layers rwsim-mod-pack-1 overlay packs on the
// vanilla pack before any def is made: the merged def lists are the game's
// DefDatabase with the mods loaded, so Def::index, the binding and the
// resolve pass see one database in the game's order.
//
// A consumer includes the headers of the def types it reads; this header only
// forward-declares them.

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/data/ce_def_fwd.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/data/registry.hpp"
#include "rwsim/data/ruleset.hpp"

namespace rwsim {

struct BindReport;

class DataPack {
 public:
  // Binds a parsed pack. Throws BindError for a value the binder cannot read or a
  // form the game would also fail on. Conditions the game only logs (a missing
  // def reference, an unknown Class) are counted in report when one is given.
  static std::shared_ptr<const DataPack> load(const Json& pack, BindReport* report = nullptr);
  static std::shared_ptr<const DataPack> load_file(const std::string& path, BindReport* report = nullptr);
  // The pack set of the vanilla pack and the overlay packs layered on it in
  // order (docs/data-pack.md, "Overlay packs"). Throws std::invalid_argument
  // for an overlay that is no rwsim-mod-pack-1 document, was made against
  // another vanilla pack, removes a def the lists lack or declares a ruleset
  // another overlay contradicts; the rest as load.
  static std::shared_ptr<const DataPack> load(const Json& pack, std::span<const ModPack> mod_packs,
                                              BindReport* report = nullptr);
  // The vanilla pack file with the overlay pack files mod_packs, each named by
  // its path relative to the vanilla pack's folder, layered on it. An
  // unreadable file throws std::runtime_error naming it, an overlay that is
  // not JSON std::invalid_argument.
  static std::shared_ptr<const DataPack> load_set(const std::filesystem::path& vanilla_file,
                                                  std::span<const std::string> mod_packs,
                                                  BindReport* report = nullptr);

  DataPack(const DataPack&) = delete;
  DataPack& operator=(const DataPack&) = delete;
  ~DataPack();

  // Defined for the types in RWSIM_REGISTERED_DEF_TYPES.
  template <class T>
  const Registry<T>& defs() const;
  template <class T>
  const T* find(std::string_view name) const {
    return defs<T>().find(name);
  }
  template <class T>
  const T& get(std::string_view name) const {
    return defs<T>().get(name);
  }

  const std::string& game_version() const { return game_version_; }
  const std::string& assembly_version() const { return assembly_version_; }
  // The vanilla pack's source_hash (docs/data-pack.md): the SHA-256 of
  // everything its content depends on; empty for a pack that carries none.
  // The overlay packs of a pack set are named by mod_packs.
  const std::string& source_hash() const { return source_hash_; }
  // The active mods: the vanilla pack's, then each overlay pack's not yet
  // listed, in load order.
  const std::vector<std::string>& mods() const { return mods_; }
  // The pack set's ruleset: combat_extended exactly when an overlay pack
  // declares it.
  Ruleset ruleset() const { return ruleset_; }
  // The overlay packs layered on the vanilla pack, by the names the load was
  // given, in load order; empty for the vanilla pack alone.
  const std::vector<std::string>& mod_packs() const { return mod_packs_; }
  PackSet pack_set() const { return {ruleset_, mod_packs_}; }

  // What a higher area derives from the pack alone (the DefOf handles it
  // resolves by name, tables over the defs), made by T(const DataPack&) the
  // first time it is asked for and kept for the pack's life. The defs never
  // change after the pack loads, so a derived value cannot go stale. A T may
  // ask for another derived value while it is made; worlds on several threads
  // may share the pack (the first value stored for a T is the one every
  // caller gets). A value already made is found without a lock, so hot paths
  // may ask for it.
  template <class T>
  const T& derived() const {
    if (const T* found = find_derived<T>()) return *found;
    auto made = std::make_shared<const T>(*this);
    const std::lock_guard<std::mutex> lock(derived_mutex_);
    if (const T* found = find_derived<T>()) return *found;
    derived_.push_back(
        std::make_unique<const Derived>(Derived{&kDerivedKey<T>, made, derived_head_.load(std::memory_order_relaxed)}));
    derived_head_.store(derived_.back().get(), std::memory_order_release);
    return *made;
  }

 private:
  struct Registries;
  // One derived value, in a list published newest first: an entry never
  // changes once its address is stored in derived_head_.
  struct Derived {
    const void* key;
    std::shared_ptr<const void> value;
    const Derived* next;
  };
  // Its address names a derived type.
  template <class T>
  static constexpr char kDerivedKey = 0;

  DataPack();

  template <class T>
  const T* find_derived() const {
    for (const Derived* entry = derived_head_.load(std::memory_order_acquire); entry != nullptr; entry = entry->next) {
      if (entry->key == &kDerivedKey<T>) return static_cast<const T*>(entry->value.get());
    }
    return nullptr;
  }

  std::unique_ptr<Registries> registries_;
  std::string game_version_;
  std::string assembly_version_;
  std::string source_hash_;
  std::vector<std::string> mods_;
  Ruleset ruleset_ = Ruleset::Vanilla;
  std::vector<std::string> mod_packs_;
  // Inserts take the mutex; derived_ owns the entries derived_head_ links.
  mutable std::mutex derived_mutex_;
  mutable std::vector<std::unique_ptr<const Derived>> derived_;
  mutable std::atomic<const Derived*> derived_head_{nullptr};
};

// The registries live in data_pack.cpp; a consumer links against one
// specialization per registered type.
#define RWSIM_DECLARE_DEFS(T) \
  template <>                 \
  const Registry<T>& DataPack::defs<T>() const;
RWSIM_PACK_DEF_TYPES(RWSIM_DECLARE_DEFS)
#undef RWSIM_DECLARE_DEFS

}  // namespace rwsim
