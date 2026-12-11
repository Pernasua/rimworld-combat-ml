#include "rwsim/data/ce_defs.hpp"

#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/data/bind.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/stat_defs.hpp"

namespace rwsim {

// CombatExtended.ApparelPartialStat.LoadDataFromXmlCustom: the element's
// children in order, a leading <useStatic> read first; the next one names the
// stat and holds its value, and the last one's children name the parts.
ApparelPartialStat ApparelPartialStat::load_custom(BindContext& ctx, const Json& value) {
  if (!value.is_object()) ctx.fail("expected the stat and its parts as child elements");
  std::vector<const JsonMember*> elements;
  for (const JsonMember& member : value.as_object()) {
    if (!member.key.starts_with("@")) elements.push_back(&member);
  }
  ApparelPartialStat result;
  std::size_t index = 0;
  if (!elements.empty() && elements[0]->key == "useStatic") {
    BindContext::Scope scope(ctx, ".useStatic");
    read_text(ctx, bind_detail::scalar_text(ctx, elements[0]->value), result.is_stat_value_static);
    index = 1;
  }
  if (index >= elements.size()) ctx.fail("no element names the stat");
  {
    const JsonMember& stat = *elements[index];
    BindContext::Scope scope(ctx, "." + stat.key);
    result.stat = bind_detail::read_def_ref<StatDef>(ctx, Json(stat.key));
    read_text(ctx, bind_detail::scalar_text(ctx, stat.value), result.stat_value);
  }
  const JsonMember& last = *elements.back();
  BindContext::Scope scope(ctx, "." + last.key + "[]");
  const auto add_part = [&](const Json& name) {
    if (const BodyPartDef* part = bind_detail::read_def_ref<BodyPartDef>(ctx, name)) result.parts.push_back(part);
  };
  if (last.value.is_array()) {
    for (const Json& item : last.value.as_array()) add_part(item);
  } else if (last.value.is_object()) {
    for (const JsonMember& member : last.value.as_object()) {
      if (!member.key.starts_with("@")) add_part(member.value);
    }
  } else {
    add_part(last.value);
  }
  return result;
}

}  // namespace rwsim
