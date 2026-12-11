#pragma once

// Binds pack JSON (docs/data-pack.md) to def structs with the rules of
// Verse.DirectXmlToObject: ObjectFromXml for single values, ListFromXml and
// DictionaryFromXml for collections, the LoadDataFromXmlCustom loaders for
// elements named after a def, and DirectXmlCrossRefLoader for def references.
// Only the pack loader and its tests include this header; def structs only name
// the binder through their bind(B&) templates.

#include <concepts>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "rwsim/core/color.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/enum_util.hpp"

namespace rwsim {

// A pack the binder cannot load. The message names the def and the field path.
class BindError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// What loading left out or could not resolve. Keys are field paths such as
// "ThingDef.verbs[].burstShotCount"; values count occurrences.
struct BindReport {
  // Members present in the pack that no bind() reads.
  std::map<std::string, int> unbound_members;
  // References to defs that do not exist: "ThingDef:Foo at HediffDef.spawnThingOnRemoved".
  std::map<std::string, int> missing_refs;
  // Class attributes naming a class the simulator does not model; the object was
  // bound as its base class. "ThingDef.comps[](CompProperties_Glower)".
  std::map<std::string, int> unknown_classes;
  // Conditions the game logs as errors and then skips, skipped here the same way.
  std::vector<std::string> load_errors;
  // Def types in the pack that no registry takes.
  std::vector<std::string> skipped_def_types;

  std::string summary() const;
};

// Where the binder is: the pack for def lookups, the report, and the path to the
// value being read.
class BindContext {
 public:
  BindContext(const DataPack& pack, BindReport* report, std::string_view def_type, std::string_view def_name);

  const DataPack& pack() const { return pack_; }

  // A path segment (".field", "[]" or "(Class)") for the life of the scope.
  class Scope {
   public:
    Scope(BindContext& ctx, std::string segment) : ctx_(ctx) { ctx_.segments_.push_back(std::move(segment)); }
    ~Scope() { ctx_.segments_.pop_back(); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

   private:
    BindContext& ctx_;
  };

  // The def type followed by the segments: "ThingDef.verbs[].range".
  std::string path() const;
  [[noreturn]] void fail(std::string_view message) const;

  void note_unbound(std::string_view member);
  void note_missing_ref(std::string_view def_type, std::string_view name);
  void note_unknown_class(std::string_view class_name);
  void note_load_error(std::string_view message);

 private:
  const DataPack& pack_;
  BindReport* report_;
  std::string def_type_;
  std::string def_name_;
  std::vector<std::string> segments_;
};

template <class T>
void read_value(BindContext& ctx, const Json& value, T& out);

// Binds the members of one JSON object to fields. Each field() call reads every
// member with that name in order, so a repeated field ends with the last value,
// as ObjectFromXml does after logging the repeat.
class FieldBinder {
 public:
  FieldBinder(BindContext& ctx, const JsonObject& object);
  FieldBinder(const FieldBinder&) = delete;
  FieldBinder& operator=(const FieldBinder&) = delete;

  template <class T>
  void field(std::string_view name, T& out) {
    field(name, {}, out);
  }

  // A field with a [LoadAlias]: members named alias also match, ignoring case.
  template <class T>
  void field(std::string_view name, std::string_view alias, T& out) {
    for (std::size_t i = 0; i < object_.size(); ++i) {
      if (!matches(object_[i].key, name, alias)) continue;
      used_[i] = true;
      BindContext::Scope scope(ctx_, "." + std::string(name));
      read_value(ctx_, object_[i].value, out);
    }
  }

  // A System.Type field, stored as the class name without its namespace
  // (ParseHelper.ParseType accepts both forms).
  void type_name(std::string_view name, std::string& out);

  // Members that are deliberately not modelled (labels, graphics, sounds, UI).
  void ignore(std::initializer_list<std::string_view> names);

  // The members nothing has read yet, as one object, for structures kept
  // verbatim for a later area to interpret (think node parameters). Attributes
  // ("@...") stay out of it. Call it after the named fields.
  void remaining(Json& out);

  // The own fields of a C# subclass of the class being bound by value
  // (VerbPropertiesCE beyond VerbProperties, AmmoDef beyond ThingDef): when the
  // object's Class attribute names a class of PolyClasses<Sub>, that class's
  // bind() reads its fields from the same members into out. No Class, or one
  // naming base_class itself, leaves out null; any other class is counted as
  // unknown and, as for an unknown polymorphic class, the members nothing
  // reads are not reported.
  template <class Sub>
  void subclass(std::string_view base_class, Poly<Sub>& out);

  // Reports the members nothing read, unless the object belongs to a class the
  // simulator does not model. Attributes other than Class are not members: the
  // game's loader passes over them.
  void finish(bool report_unused = true);

  BindContext& context() { return ctx_; }

 private:
  static bool matches(std::string_view key, std::string_view name, std::string_view alias);

  BindContext& ctx_;
  const JsonObject& object_;
  std::vector<bool> used_;
  // Set by subclass() for a Class it does not model.
  bool unknown_class_ = false;
};

namespace bind_detail {

template <class T>
struct IsOptional : std::false_type {};
template <class T>
struct IsOptional<std::optional<T>> : std::true_type {};

template <class T>
struct IsVector : std::false_type {};
template <class T, class A>
struct IsVector<std::vector<T, A>> : std::true_type {};

template <class T>
struct IsPair : std::false_type {};
template <class K, class V>
struct IsPair<std::pair<K, V>> : std::true_type {};

template <class T>
struct IsPoly : std::false_type {};
template <class T>
struct IsPoly<std::shared_ptr<const T>> : std::bool_constant<std::is_base_of_v<PolyBase, T>> {};

template <class T>
struct IsDefRef : std::false_type {};
template <class T>
struct IsDefRef<const T*> : std::bool_constant<std::is_base_of_v<Def, T>> {};

// A <key>/<value> pair whose key is a def reference (DictionaryFromXml).
template <class T>
struct IsDefKeyedPair : std::false_type {};
template <class K, class V>
struct IsDefKeyedPair<std::pair<K, V>> : IsDefRef<K> {};

template <class T>
concept Bindable = std::is_class_v<T> && requires(T& t, FieldBinder& b) { t.bind(b); };

template <class T>
concept Keyed = requires {
  { T::kKeyed } -> std::convertible_to<KeyedElement>;
};

// A class with its own XML loader (LoadDataFromXmlCustom) that is not a keyed
// element: T::load_custom reads the whole element.
template <class T>
concept CustomLoaded = requires(BindContext& ctx, const Json& value) {
  { T::load_custom(ctx, value) } -> std::same_as<T>;
};

}  // namespace bind_detail

// Scalar text parsing with ParseHelper's rules. Empty text never reaches these:
// ObjectFromXml gives a new instance (zero) for an empty element.
void read_text(BindContext& ctx, std::string_view text, bool& out);
// ParseHelper.ParseIntPermissive: an integer, else a float truncated toward zero.
void read_text(BindContext& ctx, std::string_view text, int& out);
void read_text(BindContext& ctx, std::string_view text, std::int64_t& out);
void read_text(BindContext& ctx, std::string_view text, float& out);
void read_text(BindContext& ctx, std::string_view text, double& out);
// ParseHelper.ParseString turns the two characters \n into a newline.
void read_text(BindContext& ctx, std::string_view text, std::string& out);
void read_text(BindContext& ctx, std::string_view text, FloatRange& out);
void read_text(BindContext& ctx, std::string_view text, IntRange& out);
void read_text(BindContext& ctx, std::string_view text, IntVec2& out);
// ParseHelper.ParseColorInt: "(r,g,b)" or "RGBA(r,g,b,a)" with each part read
// as ParseIntPermissive does; alpha is 255 unless there are exactly four parts.
void read_text(BindContext& ctx, std::string_view text, ColorInt& out);
// IntVec3.FromString "(x,y,z)" read as a cell: defs only write flat offsets, so y
// is dropped.
void read_text(BindContext& ctx, std::string_view text, Cell& out);
void read_text(BindContext& ctx, std::string_view text, Vector3& out);
void read_text(BindContext& ctx, std::string_view text, Rot4& out);
void read_text(BindContext& ctx, std::string_view text, CurvePoint& out);

template <NamedEnum E>
void read_text(BindContext& ctx, std::string_view text, E& out) {
  if (!parse_enum(text, out)) ctx.fail("not a value of the enum: '" + std::string(text) + "'");
}

namespace bind_detail {

template <class T>
concept TextScalar = requires(BindContext& ctx, std::string_view text, T& out) { read_text(ctx, text, out); };

// An element with IsNull="true" (the attribute value is compared ignoring case).
bool is_null(const Json& value);
// The text of a scalar element: a string, or "#text" of an element that also has
// attributes (an element with only attributes has empty text). Fails otherwise.
const std::string& scalar_text(BindContext& ctx, const Json& value);
// "RimWorld.CompExplosive" -> "CompExplosive".
std::string_view strip_namespace(std::string_view type_name);

template <class D>
const D* read_def_ref(BindContext& ctx, const Json& value) {
  if (is_null(value)) return nullptr;
  const std::string& name = scalar_text(ctx, value);
  // An empty def field stays null (ObjectFromXml); names match exactly
  // (DefDatabase<T>.GetNamed without back-compatibility renames).
  if (name.empty()) return nullptr;
  const D* def = ctx.pack().template find<D>(name);
  if (def == nullptr) ctx.note_missing_ref(D::kTypeName, name);
  return def;
}

template <class T>
T bind_object(BindContext& ctx, const JsonObject& object, bool report_unused = true) {
  T result{};
  FieldBinder binder(ctx, object);
  result.bind(binder);
  binder.finish(report_unused);
  return result;
}

// An object chosen by its Class attribute: read_poly consumed "@Class".
template <class T>
T bind_poly_object(BindContext& ctx, const JsonObject& object, bool report_unused = true) {
  T result{};
  FieldBinder binder(ctx, object);
  binder.ignore({"@Class"});
  result.bind(binder);
  binder.finish(report_unused);
  return result;
}

// The derived fields a polymorphic class resolves once it is bound and named
// (post_load), for the classes that have them.
template <class T>
void post_load_poly(T& object) {
  if constexpr (requires { object.post_load(); }) object.post_load();
}

template <class Base, class T, class... Rest>
bool bind_poly_class(BindContext& ctx, std::string_view class_name, const JsonObject& object, Poly<Base>& out) {
  if (T::kClassName == class_name) {
    BindContext::Scope scope(ctx, "(" + std::string(class_name) + ")");
    auto result = std::make_shared<T>(bind_poly_object<T>(ctx, object));
    result->class_name = std::string(class_name);
    mark_poly_class<Base>(*result);
    post_load_poly(*result);
    out = std::move(result);
    return true;
  }
  if constexpr (sizeof...(Rest) > 0) {
    return bind_poly_class<Base, Rest...>(ctx, class_name, object, out);
  } else {
    return false;
  }
}

template <class Base, class... Ts>
bool bind_poly_any(TypeList<Ts...>, BindContext& ctx, std::string_view class_name, const JsonObject& object,
                   Poly<Base>& out) {
  return bind_poly_class<Base, Ts...>(ctx, class_name, object, out);
}

// ObjectFromXml with a Class attribute (ClassTypeOf): the named class, or the
// declared base class when there is none. An unknown class is reported and bound
// as the base, keeping its name.
template <class Base>
Poly<Base> read_poly(BindContext& ctx, const Json& value) {
  if (is_null(value)) return nullptr;
  if (!value.is_object()) {
    if (!scalar_text(ctx, value).empty()) ctx.fail("expected an object");
    auto result = std::make_shared<Base>();
    result->class_name = std::string(Base::kClassName);
    mark_poly_class<Base>(*result);
    post_load_poly(*result);
    return result;
  }
  std::string class_name(Base::kClassName);
  if (const Json* attribute = value.find("@Class")) {
    class_name = std::string(strip_namespace(scalar_text(ctx, *attribute)));
  }
  Poly<Base> out;
  if (bind_poly_any<Base>(typename PolyClasses<Base>::type{}, ctx, class_name, value.as_object(), out)) return out;
  ctx.note_unknown_class(class_name);
  BindContext::Scope scope(ctx, "(" + class_name + ")");
  auto result = std::make_shared<Base>(bind_poly_object<Base>(ctx, value.as_object(), false));
  result->class_name = class_name;
  mark_poly_class<Base>(*result);
  post_load_poly(*result);
  return result;
}

template <class Root, class T, class... Rest>
bool bind_subclass_class(FieldBinder& binder, std::string_view class_name, Poly<Root>& out) {
  if (T::kClassName == class_name) {
    auto result = std::make_shared<T>();
    result->bind(binder);
    result->class_name = std::string(class_name);
    mark_poly_class<Root>(*result);
    post_load_poly(*result);
    out = std::move(result);
    return true;
  }
  if constexpr (sizeof...(Rest) > 0) {
    return bind_subclass_class<Root, Rest...>(binder, class_name, out);
  } else {
    return false;
  }
}

template <class Root, class... Ts>
bool bind_subclass_any(TypeList<Ts...>, FieldBinder& binder, std::string_view class_name, Poly<Root>& out) {
  return bind_subclass_class<Root, Ts...>(binder, class_name, out);
}

// One element of a keyed list (<Steel>5</Steel>): the element name goes to
// key_field, the text to text_field, and child elements to the fields they
// name (XmlHelper.ParseElements). Empty text leaves text_field at its default,
// as the loaders that check HasChildNodes do.
template <class U>
U read_keyed(BindContext& ctx, std::string_view key, const Json& value) {
  JsonObject object;
  object.push_back({std::string(U::kKeyed.key_field), Json(key)});
  const Json* own_text = value.is_object() ? value.find("#text") : nullptr;
  if (value.is_object() && own_text == nullptr) {
    for (const JsonMember& member : value.as_object()) object.push_back(member);
  } else {
    // The element's own text is the value. A patch can leave a child element
    // beside it, which the loaders reading the first child's text pass over
    // (StatModifier.LoadDataFromXmlCustom).
    const std::string& text = scalar_text(ctx, own_text != nullptr ? *own_text : value);
    if (!text.empty()) object.push_back({std::string(U::kKeyed.text_field), Json(text)});
  }
  return bind_object<U>(ctx, object);
}

template <class U>
void read_list_element(BindContext& ctx, const Json& value, std::vector<U>& out) {
  BindContext::Scope scope(ctx, "[]");
  if constexpr (Keyed<U>) {
    // <li> names the def only for ParseElements loaders; the others would look up
    // a def called "li".
    if (!U::kKeyed.li_text_is_key || value.is_object()) ctx.fail("a keyed element cannot be written as <li>");
    out.push_back(read_keyed<U>(ctx, scalar_text(ctx, value), Json("")));
  } else if constexpr (IsDefRef<U>::value) {
    // ListFromXml drops references that do not resolve.
    U def = read_def_ref<std::remove_cvref_t<std::remove_pointer_t<U>>>(ctx, value);
    if (def != nullptr) out.push_back(def);
  } else if constexpr (IsDefKeyedPair<U>::value) {
    // DictionaryFromXml drops entries whose def key does not resolve.
    U entry{};
    read_value(ctx, value, entry);
    if (entry.first != nullptr) out.push_back(std::move(entry));
  } else {
    U element{};
    read_value(ctx, value, element);
    out.push_back(std::move(element));
  }
}

// ListFromXml (and DictionaryFromXml, whose entries are <li><key/><value/></li>).
template <class U>
void read_vector(BindContext& ctx, const Json& value, std::vector<U>& out) {
  std::vector<U> result;
  if (is_null(value)) {
    out = std::move(result);
    return;
  }
  if (value.is_array()) {
    for (const Json& element : value.as_array()) read_list_element(ctx, element, result);
  } else if (value.is_object()) {
    for (const JsonMember& member : value.as_object()) {
      if (member.key == "li") {
        read_list_element(ctx, member.value, result);
      } else if (member.key.starts_with("@")) {
        continue;
      } else if constexpr (Keyed<U>) {
        BindContext::Scope scope(ctx, "[]");
        result.push_back(read_keyed<U>(ctx, member.key, member.value));
      } else {
        // ValidateListNode: only classes with a custom loader take non-li elements.
        ctx.note_load_error("list element <" + member.key + "> is not <li>; skipped");
      }
    }
  } else if (!scalar_text(ctx, value).empty()) {
    ctx.fail("expected a list");
  }
  out = std::move(result);
}

}  // namespace bind_detail

template <class Sub>
void FieldBinder::subclass(std::string_view base_class, Poly<Sub>& out) {
  out = nullptr;
  std::string class_name;
  type_name("@Class", class_name);
  if (class_name.empty() || class_name == base_class) return;
  if (bind_detail::bind_subclass_any<Sub>(typename PolyClasses<Sub>::type{}, *this, class_name, out)) return;
  ctx_.note_unknown_class(class_name);
  unknown_class_ = true;
}

// Reads one value into out with the rule for its C++ type.
template <class T>
void read_value(BindContext& ctx, const Json& value, T& out) {
  using namespace bind_detail;
  if constexpr (std::is_same_v<T, Json>) {
    out = value;
  } else if constexpr (IsOptional<T>::value) {
    if (is_null(value)) {
      out.reset();
    } else {
      typename T::value_type inner{};
      read_value(ctx, value, inner);
      out = std::move(inner);
    }
  } else if constexpr (IsDefRef<T>::value) {
    out = read_def_ref<std::remove_cvref_t<std::remove_pointer_t<T>>>(ctx, value);
  } else if constexpr (IsPoly<T>::value) {
    out = read_poly<std::remove_const_t<typename T::element_type>>(ctx, value);
  } else if constexpr (IsVector<T>::value) {
    read_vector(ctx, value, out);
  } else if constexpr (std::is_same_v<T, SimpleCurve>) {
    if (is_null(value) || !value.is_object()) {
      if (!is_null(value) && !scalar_text(ctx, value).empty()) ctx.fail("expected a curve");
      out = SimpleCurve();
      return;
    }
    std::vector<CurvePoint> points;
    FieldBinder binder(ctx, value.as_object());
    binder.field("points", points);
    binder.finish();
    out = SimpleCurve(std::move(points));
  } else if constexpr (IsPair<T>::value) {
    if (!value.is_object()) ctx.fail("expected a <key>/<value> pair");
    T entry{};
    FieldBinder binder(ctx, value.as_object());
    binder.field("key", entry.first);
    binder.field("value", entry.second);
    binder.finish();
    out = std::move(entry);
  } else if constexpr (Keyed<T>) {
    ctx.fail("a keyed element can only be read inside a list");
  } else if constexpr (CustomLoaded<T>) {
    out = T::load_custom(ctx, value);
  } else if constexpr (TextScalar<T>) {
    if (is_null(value)) {
      out = T{};
      return;
    }
    if constexpr (FlagsEnum<T>) {
      // A flags enum may list its names as <li> elements, which are ORed.
      if (value.is_array()) {
        using U = std::underlying_type_t<T>;
        U combined = 0;
        for (const Json& element : value.as_array()) {
          BindContext::Scope scope(ctx, "[]");
          T flag{};
          read_value(ctx, element, flag);
          combined = static_cast<U>(combined | static_cast<U>(flag));
        }
        out = static_cast<T>(combined);
        return;
      }
    }
    if constexpr (std::is_same_v<T, FloatRange> || std::is_same_v<T, IntRange>) {
      // <min> and <max> child elements instead of "min~max" text: the
      // reflective path of DirectXmlToObject.ObjectFromXml.
      if (value.is_object()) {
        T range{};
        FieldBinder binder(ctx, value.as_object());
        binder.field("min", range.min);
        binder.field("max", range.max);
        binder.finish();
        out = range;
        return;
      }
    }
    const std::string& text = scalar_text(ctx, value);
    if (text.empty()) {
      out = T{};
      return;
    }
    read_text(ctx, text, out);
  } else if constexpr (Bindable<T>) {
    if (is_null(value) || !value.is_object()) {
      if (!is_null(value) && !scalar_text(ctx, value).empty()) ctx.fail("expected an object");
      out = T{};
      return;
    }
    out = bind_object<T>(ctx, value.as_object());
  } else {
    static_assert(sizeof(T) == 0, "no binding rule for this type");
  }
}

}  // namespace rwsim
