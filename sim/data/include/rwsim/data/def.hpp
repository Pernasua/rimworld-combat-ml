#pragma once

// The base of every def struct and the shapes the binder recognizes.
//
// A def struct or sub-object declares its XML fields in bind(), in C# declaration
// order, with the C# defaults as member initializers:
//
//   template <class B>
//   void bind(B& b) {
//     b.field("hitPoints", hit_points);
//     b.field("tags", tags);
//   }
//
// Fields the simulator does not model are left out; the load report lists the
// ones that appear in the pack (BindReport::unbound_members). Fields known to be
// irrelevant (labels, graphics, sounds, UI) go in b.ignore({...}) so the report
// only shows what might matter.
//
// Nullable members follow the C# field: a nullable value type (float?) and a
// class that the XML can leave null (RaceProperties race) are std::optional; a
// polymorphic class (CompProperties and the other types chosen by a Class
// attribute) is a Poly; a def reference is a const pointer that may be null.

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <vector>

#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

// An object whose class the XML picks with a Class attribute. class_name is the
// chosen C# class without its namespace, so an object of a class the simulator
// does not model still says what it was. Each family's base declares
// `using PolyRoot = Base;`, and PolyClasses<Base> lists the family.
struct PolyBase {
  std::string class_name;
  // The class the binder made the object as (bind.hpp, mark_poly_class): its
  // type_info, the type_info of its family's base and its place in
  // PolyClasses<Base>. An object made any other way leaves them null, and a
  // copy sliced to a base keeps a poly_type that is not its own; as() then
  // asks dynamic_cast.
  const std::type_info* poly_type = nullptr;
  const std::type_info* poly_root = nullptr;
  std::uint16_t poly_index = 0;

  virtual ~PolyBase() = default;

  // dynamic_cast to the class. An object the binder made answers from a
  // table of its family's classes, comparing no type_info by name (where RTTI
  // is not unique, as on arm64 macOS, two type_infos that differ compare
  // their mangled names).
  template <class T>
  const T* as() const;
};

// Polymorphic members are shared and immutable once loaded, which keeps def
// structs copyable.
template <class T>
using Poly = std::shared_ptr<const T>;

template <class... Ts>
struct TypeList {};

// PolyClasses<Base>::type is the TypeList of Base and the subclasses the
// simulator models, specialized next to each polymorphic base. Every class in it
// has `static constexpr std::string_view kClassName`.
template <class Base>
struct PolyClasses;

namespace poly_detail {

template <class T, class... Cs>
constexpr std::array<bool, sizeof...(Cs)> derives(TypeList<Cs...>) {
  return {std::is_base_of_v<T, Cs>...};
}

template <class T, class... Cs>
constexpr std::size_t index_of(TypeList<Cs...>) {
  constexpr std::array<bool, sizeof...(Cs)> same{std::is_same_v<T, Cs>...};
  for (std::size_t i = 0; i < same.size(); ++i) {
    if (same[i]) return i;
  }
  return same.size();
}

// For each class of T's family, whether it is T or derives from it.
template <class T>
inline constexpr auto kDerives = derives<T>(typename PolyClasses<typename T::PolyRoot>::type{});

}  // namespace poly_detail

template <class T>
const T* PolyBase::as() const {
  using Root = typename T::PolyRoot;
  if (poly_type == &typeid(*this) && poly_root == &typeid(Root)) {
    return poly_detail::kDerives<T>[poly_index] ? static_cast<const T*>(this) : nullptr;
  }
  return dynamic_cast<const T*>(this);
}

// The binder's record of the class it made an object as (PolyBase::as).
template <class Base, class T>
void mark_poly_class(T& object) {
  static_assert(std::is_same_v<typename T::PolyRoot, Base>, "the class belongs to the family of Base");
  constexpr std::size_t index = poly_detail::index_of<T>(typename PolyClasses<Base>::type{});
  static_assert(index < poly_detail::kDerives<Base>.size(), "PolyClasses<Base> lists the class");
  object.poly_type = &typeid(T);
  object.poly_root = &typeid(Base);
  object.poly_index = static_cast<std::uint16_t>(index);
}

// Verse.DefModExtension: data a mod attaches to a def (Def.modExtensions). The
// classes the simulator models are Combat Extended's; PolyClasses<DefModExtension>
// is in data/ce_defs.hpp. Any other class binds as this base and is counted in
// BindReport::unknown_classes.
struct DefModExtension : PolyBase {
  static constexpr std::string_view kClassName = "DefModExtension";
  using PolyRoot = DefModExtension;

  template <class B>
  void bind(B&) {}
};

struct Def {
  std::string def_name = "UnnamedDef";
  std::string label;
  // Position in the def's registry, as Verse.Def.index.
  std::uint16_t index = 0xFFFF;
  // ShortHashGiver.GiveShortHash, assigned after every def has resolved.
  std::uint16_t short_hash = 0;
  // The mod and file the def came from, for messages.
  std::string source;
  // The concrete C# class when the pack names one ("@Class": a subclass of the
  // registered def type, such as CreepJoinerFormKindDef under PawnKindDef), else
  // empty.
  std::string class_name;
  std::vector<Poly<DefModExtension>> mod_extensions;

  // Def.GetModExtension<T>: the first extension that is a T, else null.
  template <class T>
  const T* mod_extension() const {
    for (const Poly<DefModExtension>& extension : mod_extensions) {
      if (const T* found = extension->as<T>()) return found;
    }
    return nullptr;
  }

  template <class B>
  void bind(B& b) {
    b.field("defName", def_name);
    b.field("label", label);
    b.field("@source", source);
    b.type_name("@Class", class_name);
    b.field("modExtensions", mod_extensions);
    b.ignore({"description", "descriptionHyperlinks", "ignoreConfigErrors", "ignoreIllegalLabelCharacterConfigError"});
  }
};

// A class the game loads with LoadDataFromXmlCustom from an element named after
// a def: <Steel>5</Steel> sets key_field to the def Steel and text_field to 5.
// li_text_is_key marks the classes loaded through XmlHelper.ParseElements, where
// <li>Steel</li> names the def and leaves the other fields at their defaults.
struct KeyedElement {
  std::string_view key_field;
  std::string_view text_field;
  bool li_text_is_key = false;
};

}  // namespace rwsim
