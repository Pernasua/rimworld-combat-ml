"""The def changes Combat Extended's C# makes when the game starts (docs/data-pack.md,
"Combat Extended's startup changes").

Once the game has loaded, resolved and generated its defs,
StaticConstructorOnStartupUtility.CallAll runs the static constructor of every
[StaticConstructorOnStartup] class. The ones in CombatExtended.dll that change a
def a fight reads are ported here, and run on the full pipeline's defs before
the overlay is taken from them:

- CombatExtended.Bipod_Injector: Add_and_change_all gives the guns a bipod
  category selects a CompProperties_BipodComp and a BipodStats stat, keeping
  only their first CE shooting verb, and AddJobModExts marks the wait jobs with
  a JobDefBipodCancelExtension;
- CombatExtended.BurnCompAdder: every race gets a Comp_BurnDamageCalc;
- CombatExtended.MeleeTargettingAdd: every humanlike race gets a
  CompMeleeTargettingGizmo;
- CombatExtended.Compatibility.WeaponToughnessAutoPatcher: a weapon without a
  toughness stat gets StuffEffectMultiplierToughness or ToughnessRating;
- CombatExtended.Compatibility.PawnKindPatcher: a pawn kind without a
  LoadoutPropertiesExtension gets one with two to five primary magazines.

Then the long events CombatExtended.Controller queued when the mod was made run,
after the static constructors (LongEventHandler runs a finished event's
ExecuteWhenFinished actions, CallAll among them, before the next queued event).
The two that change defs a fight reads are ported, in their queue order:

- CombatExtended.AmmoInjector.Inject: the ammo every weapon's ammo set names
  is shown and kept when dropped (menuHidden and destroyOnDrop off, with the
  ammo system on); its trade and recipe changes are outside a fight;
- CombatExtended.DefUtility.Initialize's ProcessWeapons: a CE shooting
  weapon's statBases gain TicksBetweenBurstShots, BurstShotCount and Recoil, and
  with an ammo user ReloadTime and AmmoGenPerMagOverride, which the CE verb and
  the reload job read through useEquipmentStatValues.

GenTypes.AllTypesWithAttribute gathers the classes with an unordered PLINQ
query, so the game fixes no order among them. The port takes their order in
CombatExtended.dll, where a namespace's own types come before its child
namespaces' (CombatExtended's before CombatExtended.Compatibility's). Only the
order of two stats on one gun's statBases and of the two comps BurnCompAdder and
MeleeTargettingAdd append to a humanlike race depends on it, and no stat or comp
lookup does.

Not ported: CombatExtended.OneHandedAutopatcher adds OneHandedness to the
one-handed weapons' statBases, which only the stat's display reads
(StatWorker_OneHandedness takes the value from weaponTags), and
CombatExtended.Compatibility.RaceAutoPatcher, which changes nothing with these
mods: the port checks that it selects no animal.
"""

import math
import re
import struct
from pathlib import Path

from tools.defs import deftypes
from tools.defs.build_pack import JsonObject
from tools.defs.xmldoc import BuildError

_FIELD = re.compile(r"(?:(?:public|private|protected|internal|static|readonly)\s+)*([\w.<>,\[\]? ]+?)\s+(\w+)"
                    r"(?:\s*=\s*(.*))?")
_INT = re.compile(r"-?\d+")
_FLOAT = re.compile(r"(-?\d+(?:\.\d+)?)[fF]?")
# CompProperties_BipodComp's fields in Add_and_change_all's object initializer, with
# the BipodCategoryDef field each copies.
_BIPOD_COMP_FIELDS = (("swayMult", "swayMult"), ("swayPenalty", "swayPenalty"), ("additionalrange", "ad_Range"),
                      ("recoilMulton", "recoil_mult_setup"), ("recoilMultoff", "recoil_mult_NOT_setup"),
                      ("ticksToSetUp", "setuptime"), ("warmupMult", "warmup_mult_setup"),
                      ("warmupPenalty", "warmup_mult_NOT_setup"))
_TOUGHNESS_STATS = ("StuffEffectMultiplierToughness", "ToughnessRating")
# WeaponToughnessAutoPatcher's switch on ThingDef.techLevel.
_TECH_LEVEL_FACTORS = {"Spacer": 2.0, "Ultra": 4.0, "Archotech": 8.0}
# RimWorld.Intelligence in enum order.
_INTELLIGENCE = ("Animal", "ToolUser", "Humanlike")
# The FleshTypeDefOf fields RaceProperties.IsAnomalyEntity compares with.
_ANOMALY_FLESH_TYPES = ("EntityMechanical", "EntityFlesh", "Fleshbeast")
ANOMALY_PACKAGE_ID = "ludeon.rimworld.anomaly"


def read_fields(path, class_name):
    """The fields a C# class declares, as {name: (type, initializer text or None)}.
    Methods, properties and nested types are passed over; a string literal comes back
    blank (deftypes.code_only)."""
    code = deftypes.code_only(Path(path).read_text(encoding="utf-8-sig"), path)
    match = re.search(rf"\bclass\s+{re.escape(class_name)}\b[^{{]*\{{", code)
    if match is None:
        raise BuildError(f"{path}: no class {class_name}")
    fields = {}
    depth = 0
    start = match.end()
    for i in range(match.end(), len(code)):
        c = code[i]
        if c not in "{};":
            continue
        head = " ".join(code[start:i].split())
        start = i + 1
        if c == "{":
            depth += 1
        elif c == "}":
            if depth == 0:
                return fields
            depth -= 1
        elif depth == 0 and "(" not in head and "=>" not in head:
            field = _FIELD.fullmatch(deftypes.strip_attributes(head))
            if field is not None:
                kind, name, initial = field.groups()
                fields[name] = (kind, initial)
    raise BuildError(f"{path}: unbalanced braces in class {class_name}")


def default_text(fields, name, where):
    """The XML text of a numeric field's C# default: its initializer, or zero without one."""
    if name not in fields:
        raise BuildError(f"{where}: no field {name}")
    kind, initial = fields[name]
    if kind == "int" and (initial is None or _INT.fullmatch(initial)):
        return initial or "0"
    if kind == "float" and initial is None:
        return "0"
    if kind == "float" and _FLOAT.fullmatch(initial):
        return _FLOAT.fullmatch(initial).group(1)
    raise BuildError(f"{where}: the default of {kind} {name} ({initial!r}) is not a numeric literal")


def f32(value):
    """The value as a C# float (IEEE single precision, rounded to nearest)."""
    return struct.unpack("<f", struct.pack("<f", value))[0]


def float_text(value):
    """The shortest decimal text that reads back as the same float, an integral value
    written as an integer (10, not 1e+01)."""
    if value == int(value) and abs(value) < 1e9:
        return str(int(value))
    for digits in range(1, 10):
        text = f"{value:.{digits}g}"
        if f32(float(text)) == value:
            return text
    raise BuildError(f"no float text for {value!r}")


class _Fault(Exception):
    """An exception the C# would throw inside a patcher's own try block."""


class _Types:
    """Type tests over the scanned declarations, as C#'s typeof, is and IsSubclassOf."""

    def __init__(self, table):
        self.table = table

    def named(self, name):
        decl = self.table.lookup(name)
        if decl is None:
            raise BuildError(f"no type {name} is declared")
        return decl

    def is_a(self, decl, ancestor):
        """ancestor.IsAssignableFrom(decl) for classes."""
        while decl is not None:
            if decl is ancestor:
                return True
            decl = self.table._resolve_base(decl)  # The C# base type lookup the def types use.
        return False

    def instance_of(self, value, declared, ancestor):
        """value is ancestor, for an object of the declared type that a Class attribute
        may name a subclass of."""
        class_name = value.get("@Class") if isinstance(value, JsonObject) else None
        return self.is_a(self.named(class_name) if class_name else declared, ancestor)

    def xml_name(self, decl):
        return self.table.xml_name(decl)


class _Database:
    """The pipeline's defs by type, in DefDatabase order, and by name."""

    def __init__(self, defs):
        self.defs = defs
        self._by_name = {}

    def all(self, def_type):
        return [(d.def_name, d.json) for d in self.defs.get(def_type, [])]

    def get(self, def_type, name):
        if def_type not in self._by_name:
            self._by_name[def_type] = {d.def_name: d.json for d in self.defs.get(def_type, [])}
        return self._by_name[def_type].get(name)

    def named(self, def_type, name):
        found = self.get(def_type, name)
        if found is None:
            raise BuildError(f"no {def_type} named {name}")
        return found


def _null(value):
    """The member is the C# null: absent, or IsNull="True" (compared ignoring case)."""
    if value is None:
        return True
    flag = value.get("@IsNull") if isinstance(value, JsonObject) else None
    return flag is not None and flag.lower() == "true"


def _get(obj, name):
    """A member's value, None when it is null."""
    value = obj.get(name)
    return None if _null(value) else value


def _items(value):
    """A list member's items, as ListFromXml reads them: a null member or an empty
    element holds none, and an element with attributes holds its <li> children."""
    if _null(value) or value == "":
        return []
    if isinstance(value, list):
        return value
    if isinstance(value, JsonObject) and all(key == "li" or key.startswith("@") for key, _ in value.members):
        return [item for key, item in value.members if key == "li"]
    raise BuildError(f"expected a list, found {value!r}")


def _entries(value):
    """A keyed member's (name, value) pairs: <statBases><Mass>1</Mass></statBases>."""
    if _null(value) or value == "":
        return []
    if not isinstance(value, JsonObject):
        raise BuildError(f"expected keyed elements, found {value!r}")
    return [(key, item) for key, item in value.members if not key.startswith("@")]


def _text(value):
    """A keyed element's text: StatModifier.LoadDataFromXmlCustom reads the first child."""
    if isinstance(value, str):
        return value
    text = value.get("#text") if isinstance(value, JsonObject) else None
    if text is None:
        raise BuildError(f"expected text, found {value!r}")
    return text


def _list_member(obj, name):
    """The list a member holds, made when the member is null or an empty element
    (if (list == null) list = new List<T>(); before Add)."""
    for i, (key, value) in enumerate(obj.members):
        if key != name:
            continue
        if isinstance(value, list):
            return value
        if value == "" or _null(value):
            obj.members[i] = (key, [])
            return obj.members[i][1]
        raise BuildError(f"{name} is not a list the generator can add to: {value!r}")
    items = []
    obj.members.append((name, items))
    return items


def _add_stat(thing, name, stat, text):
    """statBases.Add(new StatModifier { stat, value }), on a list the def must have."""
    for i, (key, value) in enumerate(thing.members):
        if key != "statBases" or _null(value):
            continue
        if isinstance(value, JsonObject):
            value.members.append((stat, text))
            return
        if value == "":
            thing.members[i] = (key, JsonObject([(stat, text)]))
            return
        raise BuildError(f"{name}: statBases is not keyed elements: {value!r}")
    raise BuildError(f"{name} has no statBases, where the game's code throws")


def apply(defs, table, settings, project_folder, decompile_folder, package_ids):
    """Runs CE's startup changes on the pipeline's defs ({type: [EmittedDef]}), in place.

    `table` is the deftypes.TypeTable of the game's and CE's assemblies, `settings`
    CombatExtended.Settings' defaults (ce_pack.read_settings), `project_folder` the
    folder of CE's project and `decompile_folder` the game's decompile, whose sources
    give the C# field and constructor defaults the changes copy, and `package_ids` the
    active mods. Returns the errors the game logs, as (def name, message).
    """
    db = _Database(defs)
    types = _Types(table)
    anomaly = ANOMALY_PACKAGE_ID in package_ids

    def source_path(decl):
        # CE's types live in its project; every other declaration is the game's.
        root = project_folder if decl.namespace and decl.namespace.startswith("CombatExtended") else decompile_folder
        return Path(root) / decl.path

    def class_fields(name):
        decl = types.named(name)
        return read_fields(source_path(decl), decl.name), decl.path

    def field_default(class_name, field):
        fields, where = class_fields(class_name)
        return default_text(fields, field, where)

    def comp_class(comp):
        """CompProperties.compClass of a comps entry: the member the XML gives, else the
        one the properties class's constructor (or a base's) sets, typeof(ThingComp)
        for Verse.CompProperties itself."""
        named = _get(comp, "compClass")
        if named is not None:
            return types.named(_text(named))
        decl = types.named(comp.get("@Class") or "Verse.CompProperties")
        while decl is not None:
            assigned = _constructor_comp_class(source_path(decl), decl.name)
            if assigned is not None:
                # typeof resolves in the declaring class's namespace first.
                qualified = f"{decl.namespace}.{assigned}" if decl.namespace else assigned
                return types.named(qualified) if types.table.lookup(qualified) is not None else types.named(assigned)
            decl = types.table._resolve_base(decl)
        return types.named("Verse.ThingComp")

    def setting(name):
        if settings.get(name) is None:
            raise BuildError(f"CombatExtended.Settings has no bool field {name}")
        return settings[name]

    logged = []
    # Namespace CombatExtended.
    add_and_change_all(db, types, *class_fields("CombatExtended.BipodCategoryDef"))
    add_job_mod_exts(db, types)
    burn_comp_adder(db, types)
    melee_targetting_add(db, types)
    # Namespace CombatExtended.Compatibility.
    if setting("enableWeaponToughnessAutopatcher"):
        fields, where = class_fields("CombatExtended.StuffToughnessMultiplierExtensionCE")
        logged.extend(weapon_toughness_auto_patcher(db, types, default_text(fields, "toughnessMultiplier", where)))
    if setting("enablePawnKindAutopatcher"):
        pawn_kind_patcher(db, types, anomaly)
    if setting("enableRaceAutopatcher"):
        check_race_auto_patcher(db, types, anomaly)
    # CombatExtended.Controller's long events, in their queue order.
    ammo_injector(db, types, comp_class, setting("enableAmmoSystem"))
    process_weapons(db, types, comp_class, field_default)
    return logged


_CONSTRUCTOR_COMP_CLASS = re.compile(r"\bcompClass\s*=\s*typeof\s*\(\s*([\w.]+)\s*\)\s*;")


def _constructor_comp_class(path, class_name):
    """The type a class's parameterless constructor assigns to compClass, or None
    when it declares no such constructor or assignment."""
    code = deftypes.code_only(Path(path).read_text(encoding="utf-8-sig"), path)
    match = re.search(rf"\b{re.escape(class_name)}\s*\(\s*\)\s*(?::\s*base\s*\(\s*\))?\s*\{{", code)
    if match is None:
        return None
    depth = 1
    for i in range(match.end(), len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                assigned = _CONSTRUCTOR_COMP_CLASS.search(code, match.end(), i)
                return assigned.group(1) if assigned else None
    raise BuildError(f"{path}: unbalanced braces in the constructor of {class_name}")


def _verb_class(types, verb):
    """VerbProperties.verbClass: the type the XML names, typeof(Verb) without one."""
    name = _get(verb, "verbClass")
    return types.named(name if name else "Verse.Verb")


def add_and_change_all(db, types, category_fields, where):
    """Bipod_Injector.Add_and_change_all: for each BipodCategoryDef, every ThingDef
    whose weaponTags hold its bipod_id (the second condition, no verb whose class is
    CompProperties_BipodComp, always holds) and that has a Verb_ShootCE verb keeps a
    copy of its first one as its only verb, and gets the category's numbers in a
    CompProperties_BipodComp and a BipodStats of 0. A tagged gun without such a verb
    is left (the C# logs a message)."""
    shoot = types.named("CombatExtended.Verb_ShootCE")
    comp_class = types.xml_name(types.named("CombatExtended.CompProperties_BipodComp"))
    for category_name, category in db.all("BipodCategoryDef"):
        bipod_id = _get(category, "bipod_id")
        if bipod_id is None:
            raise BuildError(f"BipodCategoryDef {category_name}: the default bipod_id is not modelled")

        def copied(source):
            value = _get(category, source)
            return default_text(category_fields, source, where) if value is None else _text(value)

        values = [(name, copied(source)) for name, source in _BIPOD_COMP_FIELDS]
        for name, thing in db.all("ThingDef"):
            if _text(bipod_id) not in [_text(tag) for tag in _items(_get(thing, "weaponTags"))]:
                continue
            first = next((v for v in _items(_get(thing, "verbs")) if types.is_a(_verb_class(types, v), shoot)), None)
            if first is None:
                continue
            if _get(thing, "comps") is None:
                raise BuildError(f"{name} has no comps, where the game's code throws")
            verbs = _list_member(thing, "verbs")
            verbs.clear()
            _list_member(thing, "comps").append(JsonObject([("@Class", comp_class), ("catDef", category_name),
                                                             *values]))
            verbs.append(JsonObject(list(first.members)))  # tempVP.MemberwiseClone()
            _add_stat(thing, name, "BipodStats", "0")


def add_job_mod_exts(db, types):
    """Bipod_Injector.AddJobModExts: every JobDef whose defName contains "Wait" or
    "wait" (ordinal) gets a JobDefBipodCancelExtension."""
    extension = types.xml_name(types.named("CombatExtended.JobDefBipodCancelExtension"))
    for name, job in db.all("JobDef"):
        if "Wait" in name or "wait" in name:
            _list_member(job, "modExtensions").append(JsonObject([("@Class", extension)]))


def burn_comp_adder(db, types):
    """BurnCompAdder: every ThingDef with a race gets a CompProperties whose compClass
    is Comp_BurnDamageCalc."""
    comp_class = types.xml_name(types.named("CombatExtended.Comp_BurnDamageCalc"))
    for _, thing in db.all("ThingDef"):
        if _get(thing, "race") is not None:
            _list_member(thing, "comps").append(JsonObject([("compClass", comp_class)]))


def _race_member(race, name):
    """A RaceProperties member, None for an element without children (<race />)."""
    return _get(race, name) if isinstance(race, JsonObject) else None


def _intelligence(race):
    """RaceProperties.intelligence, Animal by default."""
    intelligence = _race_member(race, "intelligence") or "Animal"
    if intelligence not in _INTELLIGENCE:
        raise BuildError(f"unknown intelligence {intelligence}")
    return intelligence


def melee_targetting_add(db, types):
    """MeleeTargettingAdd: every ThingDef whose race is humanlike (RaceProperties.Humanlike:
    intelligence Humanlike) gets a CompProperties whose compClass is
    CompMeleeTargettingGizmo, after its other comps."""
    comp_class = types.xml_name(types.named("CombatExtended.CompMeleeTargettingGizmo"))
    for _, thing in db.all("ThingDef"):
        race = _get(thing, "race")
        if race is not None and _intelligence(race) == "Humanlike":
            _list_member(thing, "comps").append(JsonObject([("compClass", comp_class)]))


def _has_comp(types, comp_class, thing, wanted):
    """ThingDef.HasComp(Type): a comp whose compClass is the type or a subclass."""
    return any(types.is_a(comp_class(c), wanted) for c in _items(_get(thing, "comps")))


def _comp_properties(types, thing, wanted):
    """ThingDef.GetCompProperties<T>(): the first comps entry that is a T."""
    base = types.named("Verse.CompProperties")
    return next((c for c in _items(_get(thing, "comps")) if types.instance_of(c, base, wanted)), None)


def _ammo_set_ammo(db, props):
    """The AmmoDef names a CompProperties_AmmoUser's ammoSet links (ammoTypes in order),
    none without a set or links."""
    set_name = _get(props, "ammoSet") if props is not None else None
    if set_name is None:
        return []
    return [ammo for ammo, _ in _entries(_get(db.named("AmmoSetDef", _text(set_name)), "ammoTypes"))]


def ammo_injector(db, types, comp_class, enabled):
    """AmmoInjector.InjectAmmos, the parts a fight reads: over CE_Utility.allWeaponDefs
    (every weapon with generateAllowChance above 0, a tradeability traders sell, the
    TurretGun weapon tag or a CompUniqueWeapon), the ammo their CompProperties_AmmoUser
    and CompProperties_UnderBarrel ammo sets name whose tradeTags hold CE_AmmoInjector
    get menuHidden and destroyOnDrop off while the ammo system is on (a mortar round's
    stay off either way). No compatibility patch registers used ammo with these mods
    (Compatibility.Patches.UsedAmmoCallbacks is empty). The descriptions, trade and
    recipe changes are outside a fight."""
    ammo_user = types.named("CombatExtended.CompProperties_AmmoUser")
    under_barrel = types.named("CombatExtended.CompProperties_UnderBarrel")
    unique = types.named("RimWorld.CompUniqueWeapon")
    used = set()
    for _, thing in db.all("ThingDef"):
        if not _is_weapon(thing):
            continue
        allow = f32(float(_text(_get(thing, "generateAllowChance") or "1")))
        tradeability = _get(thing, "tradeability") or "All"
        tags = [_text(t) for t in _items(_get(thing, "weaponTags"))]
        if not (allow > 0 or tradeability in ("All", "Buyable") or "TurretGun" in tags
                or _has_comp(types, comp_class, thing, unique)):
            continue
        used.update(_ammo_set_ammo(db, _comp_properties(types, thing, ammo_user)))
        launcher = _comp_properties(types, thing, under_barrel)
        if launcher is not None:
            used.update(_ammo_set_ammo(db, _get(launcher, "propsUnderBarrel")))
    for name in sorted(used):
        ammo = db.named("ThingDef", name)
        tags = _get(ammo, "tradeTags")
        if tags is None or "CE_AmmoInjector" not in [_text(t) for t in _items(tags)]:
            continue
        mortar = (_get(ammo, "isMortarAmmo") or "false").lower() == "true"
        hidden = "false" if enabled or mortar else "true"
        _set_member(ammo, "menuHidden", hidden)
        _set_member(ammo, "destroyOnDrop", hidden)


def _set_member(obj, name, text):
    """obj.name = text: the member replaced in place, or added at the end."""
    for i, (key, _) in enumerate(obj.members):
        if key == name:
            obj.members[i] = (key, text)
            return
    obj.members.append((name, text))


def process_weapons(db, types, comp_class, field_default):
    """DefUtility.Initialize's ProcessWeapons over every ThingDef with a verb whose class
    is a Verb_LaunchProjectileCE: each of TicksBetweenBurstShots, BurstShotCount and
    Recoil its statBases lack is added as the largest ticksBetweenBurstShots,
    burstShotCount and VerbPropertiesCE recoilAmount (0 for another verb) over its
    verbs; with a comp whose compClass is CompAmmoUser, ReloadTime and
    AmmoGenPerMagOverride from its first CompProperties_AmmoUser likewise. The AOE
    flags it also sets are caches the CE rules compute where they read them."""
    launch = types.named("CombatExtended.Verb_LaunchProjectileCE")
    verb_ce = types.named("CombatExtended.VerbPropertiesCE")
    verb_base = types.named("Verse.VerbProperties")
    ammo_user_comp = types.named("CombatExtended.CompAmmoUser")
    ammo_user = types.named("CombatExtended.CompProperties_AmmoUser")
    ticks_default = field_default("Verse.VerbProperties", "ticksBetweenBurstShots")
    burst_default = field_default("Verse.VerbProperties", "burstShotCount")
    recoil_default = field_default("CombatExtended.VerbPropertiesCE", "recoilAmount")
    reload_default = field_default("CombatExtended.CompProperties_AmmoUser", "reloadTime")
    override_default = field_default("CombatExtended.CompProperties_AmmoUser", "AmmoGenPerMagOverride")

    def member(obj, name, default):
        value = _get(obj, name)
        if value == "":
            # An empty element (Gun_FlakTurret's <burstShotCount />): DirectXmlToObject
            # makes a new value of the type, 0.
            return 0.0
        return f32(float(_text(value) if value is not None else default))

    for name, thing in db.all("ThingDef"):
        verbs = _items(_get(thing, "verbs"))
        if not any(types.is_a(_verb_class(types, v), launch) for v in verbs):
            continue
        stats = _get(thing, "statBases")
        if stats is None:
            raise BuildError(f"{name} has no statBases, where the game's code throws")
        present = {key for key, _ in _entries(stats)}

        def add(stat, value):
            if stat not in present:
                _add_stat(thing, name, stat, float_text(f32(value)))

        add("TicksBetweenBurstShots", max(member(v, "ticksBetweenBurstShots", ticks_default) for v in verbs))
        add("BurstShotCount", max(member(v, "burstShotCount", burst_default) for v in verbs))
        add("Recoil", max(member(v, "recoilAmount", recoil_default) if types.instance_of(v, verb_base, verb_ce)
                          else 0.0 for v in verbs))
        if any(comp_class(c) is ammo_user_comp for c in _items(_get(thing, "comps"))):
            props = _comp_properties(types, thing, ammo_user)
            add("ReloadTime", member(props, "reloadTime", reload_default))
            add("AmmoGenPerMagOverride", member(props, "AmmoGenPerMagOverride", override_default))


def _is_weapon(thing):
    """ThingDef.IsWeapon."""
    return _get(thing, "category") == "Item" and bool(_items(_get(thing, "verbs")) or _items(_get(thing, "tools"))) \
        and _get(thing, "apparel") is None


def _stat_value(stats, stat):
    """statBases.Find(x => x.stat == stat)?.value: the first entry's value, or None."""
    for key, value in _entries(stats):
        if key == stat:
            return f32(float(_text(value)))
    return None


def _extension(types, thing, ancestor):
    """Def.GetModExtension<T>(): the first extension that is a T."""
    base = types.named("Verse.DefModExtension")
    for extension in _items(_get(thing, "modExtensions")):
        if types.instance_of(extension, base, ancestor):
            return extension
    return None


class _Ingredient:
    """An IngredientCount: its count, the ThingDef names its filter allows, and the ones
    the filter's thingDefs list (None when the filter has no thingDefs)."""

    def __init__(self, count, allowed, listed):
        self.count = count
        self.allowed = allowed
        self.listed = listed


def _allowed(db, thing_filter, where):
    """ThingFilter.AllowedThingDefs after ResolveReferences, for filters of thingDefs and
    categories. A category's defs are counted among the pipeline's ThingDefs; the game
    adds the ones it generates (meat, corpses), so a count below two is not known and
    raises."""
    names = {key for key, _ in _entries(thing_filter)}
    if names - {"thingDefs", "categories"}:
        raise BuildError(f"{where}: an ingredient filter with {sorted(names)} is not modelled")
    allowed = {name for name in (_text(t) for t in _items(_get(thing_filter, "thingDefs")))
               if db.get("ThingDef", name) is not None}
    categories = [_text(c) for c in _items(_get(thing_filter, "categories"))]
    if categories:
        parents = {name: _get(category, "parent") for name, category in db.all("ThingCategoryDef")}
        within = set()
        for name in parents:
            current = name
            while current is not None and current not in categories:
                current = parents.get(current)
            if current is not None:
                within.add(name)
        allowed |= {name for name, thing in db.all("ThingDef")
                    if any(_text(c) in within for c in _items(_get(thing, "thingCategories")))}
        if len(allowed) < 2:
            raise BuildError(f"{where}: whether the filter of categories {categories} allows one def depends on "
                             "the defs the game generates")
    return allowed


def _first_recipe_ingredients(db, name, thing):
    """The ingredients of DefDatabase<RecipeDef>.AllDefs' first recipe with the def among
    its products: an XML recipe, else RecipeDefGenerator's Make_ recipe for a def with
    a recipeMaker (made after every XML def). None when no recipe makes it."""
    for recipe_name, recipe in db.all("RecipeDef"):
        if any(key == name for key, _ in _entries(_get(recipe, "products"))):
            ingredients = []
            for ingredient in _items(_get(recipe, "ingredients")):
                thing_filter = _get(ingredient, "filter") or JsonObject()
                count = _get(ingredient, "count")
                listed = _get(thing_filter, "thingDefs")
                ingredients.append(_Ingredient(
                    f32(float(_text(count))) if count is not None else 1.0,
                    _allowed(db, thing_filter, f"RecipeDef {recipe_name}"),
                    # The cross-reference loader leaves a def it cannot find out of the list.
                    None if listed is None else [n for n in (_text(t) for t in _items(listed))
                                                 if db.get("ThingDef", n) is not None]))
            return ingredients
    if _get(thing, "recipeMaker") is None:
        return None
    if _get(thing, "costListForDifficulty") is not None:
        raise BuildError(f"{name}: the Make_ recipe of a def with costListForDifficulty is not modelled")
    # RecipeDefGenerator.SetIngredients for a def not made from stuff: one ingredient per
    # CostList entry, its filter allowing that def alone.
    return [_Ingredient(float(int(_text(count))), {cost}, None) for cost, count in _entries(_get(thing, "costList"))]


def _stuff_armor(types, thing, stuff_power, default_multiplier):
    """(statBases.Find(stuffPowerStat)?.value ?? 0) times
    (GetModExtension<StuffToughnessMultiplierExtensionCE>()?.toughnessMultiplier ?? 1)."""
    value = _stat_value(_get(thing, "statBases"), stuff_power) if stuff_power is not None else None
    extension = _extension(types, thing, types.named("CombatExtended.StuffToughnessMultiplierExtensionCE"))
    multiplier = 1.0
    if extension is not None:
        text = _get(extension, "toughnessMultiplier")
        multiplier = f32(float(_text(text) if text is not None else default_multiplier))
    return f32((value if value is not None else 0.0) * multiplier)


def _has_sharp_tool(db, tools):
    """def.tools.Any(tool => tool.VerbsProperties.Any(p => p.meleeDamageDef.armorCategory
    == Sharp)): a tool's maneuvers are the ManeuverDefs, in database order, whose
    requiredCapacity it has."""
    maneuvers = db.all("ManeuverDef")
    for tool in tools:
        capacities = [_text(c) for c in _items(_get(tool, "capacities"))]
        for _, maneuver in maneuvers:
            if _get(maneuver, "requiredCapacity") not in capacities:
                continue
            verb = _get(maneuver, "verb")
            damage = _get(verb, "meleeDamageDef") if isinstance(verb, JsonObject) else None
            if damage is None:
                raise _Fault("NullReferenceException (a maneuver's verb has no meleeDamageDef)")
            if _get(db.named("DamageDef", damage), "armorCategory") == "Sharp":
                return True
    return False


def weapon_toughness_auto_patcher(db, types, default_multiplier):
    """WeaponToughnessAutoPatcher: every weapon (IsWeapon, not apparel) without a
    toughness stat but with Bulk gets a thickness, the square root of its Bulk, times
    2, 4 or 8 for Spacer, Ultra and Archotech, times 2 for a melee weapon with no
    sharp tool. A stuffable weapon takes it as StuffEffectMultiplierToughness; any
    other as ToughnessRating, times the StuffPower_Armor_Sharp (and toughness
    multiplier) of the biggest ingredient of the first recipe that makes it: its
    fixed ingredient, else the strongest of the ingredient filter's thingDefs, else
    one. Returns the errors the C# catches and logs."""
    sharp_stuff = None
    sharp = db.named("StatDef", "ArmorRating_Sharp")
    stuff_part = types.named("RimWorld.StatPart_Stuff")
    for part in _items(_get(sharp, "parts")):
        if types.instance_of(part, types.named("RimWorld.StatPart"), stuff_part):
            sharp_stuff = part
            break
    if sharp_stuff is None:
        raise BuildError("ArmorRating_Sharp has no StatPart_Stuff, where the game's code throws")
    stuff_power = _get(sharp_stuff, "stuffPowerStat")
    melee = types.named("RimWorld.Verb_MeleeAttack")
    logged = []
    for name, thing in db.all("ThingDef"):
        if not _is_weapon(thing):
            continue
        try:
            stats = _get(thing, "statBases")
            if stats is None or any(key in _TOUGHNESS_STATS for key, _ in _entries(stats)):
                continue
            thickness = _stat_value(stats, "Bulk") or 0.0
            if thickness == 0.0:
                continue
            thickness = f32(math.sqrt(thickness))  # Mathf.Sqrt
            thickness = f32(thickness * _TECH_LEVEL_FACTORS.get(_get(thing, "techLevel"), 1.0))
            ranged = any(not types.is_a(_verb_class(types, v), melee) for v in _items(_get(thing, "verbs")))
            tools = _get(thing, "tools")
            if not ranged and tools is not None and not _has_sharp_tool(db, _items(tools)):
                thickness = f32(thickness * 2.0)
            if _items(_get(thing, "stuffCategories")):
                _add_stat(thing, name, "StuffEffectMultiplierToughness", float_text(thickness))
                continue
            ingredients = _first_recipe_ingredients(db, name, thing)
            biggest = None
            for ingredient in ingredients or []:
                if biggest is None or ingredient.count > biggest.count:  # GenCollection.MaxBy keeps the first
                    biggest = ingredient
            if biggest is not None and len(biggest.allowed) == 1:
                # The fixed ingredient, whose statBases the C# reads without a null check.
                fixed = db.named("ThingDef", next(iter(biggest.allowed)))
                if _get(fixed, "statBases") is None:
                    raise _Fault("NullReferenceException (the fixed ingredient has no statBases)")
                strongest = _stuff_armor(types, fixed, stuff_power, default_multiplier)
            elif biggest is not None and biggest.listed is not None:
                # filter.thingDefs.Max(...), which throws on an empty list.
                if not biggest.listed:
                    raise _Fault("InvalidOperationException: Sequence contains no elements")
                strongest = max(_stuff_armor(types, db.named("ThingDef", n), stuff_power, default_multiplier)
                                for n in biggest.listed)
            else:
                strongest = 1.0
            _add_stat(thing, name, "ToughnessRating", float_text(f32(thickness * strongest)))
        except _Fault as error:
            logged.append((name, f"[CE] Failed to autopatch toughness for {name} with error {error}"))
    return logged


def _is_animal(db, race, anomaly):
    """RaceProperties.Animal: not a tool user, organic flesh and no Anomaly entity."""
    intelligence = _intelligence(race)
    flesh = _race_member(race, "fleshType") or "Normal"  # RaceProperties.FleshType
    organic = (_get(db.named("FleshTypeDef", flesh), "isOrganic") or "true").lower() == "true"
    entity = anomaly and flesh in _ANOMALY_FLESH_TYPES
    tool_user = _INTELLIGENCE.index(intelligence) >= _INTELLIGENCE.index("ToolUser")
    return not tool_user and organic and not entity


def pawn_kind_patcher(db, types, anomaly):
    """PawnKindPatcher: every PawnKindDef without a LoadoutPropertiesExtension whose race
    is not an animal and has a CompProperties_Inventory gets a LoadoutPropertiesExtension
    with primaryMagazineCount 2~5."""
    loadout = types.named("CombatExtended.LoadoutPropertiesExtension")
    inventory = types.named("CombatExtended.CompProperties_Inventory")
    extension_base = types.named("Verse.DefModExtension")
    comp_base = types.named("Verse.CompProperties")
    selected = []
    for name, kind in db.all("PawnKindDef"):
        race = db.named("ThingDef", _get(kind, "race"))
        if _get(race, "race") is None:
            raise BuildError(f"PawnKindDef {name}: its race has no RaceProperties, where the game's code throws")
        has_loadout = any(types.instance_of(e, extension_base, loadout) for e in _items(_get(kind, "modExtensions")))
        has_inventory = any(types.instance_of(c, comp_base, inventory) for c in _items(_get(race, "comps")))
        if not has_loadout and not _is_animal(db, _get(race, "race"), anomaly) and has_inventory:
            selected.append(kind)
    extension = types.xml_name(loadout)
    for kind in selected:
        _list_member(kind, "modExtensions").append(
            JsonObject([("@Class", extension), ("primaryMagazineCount", "2~5")]))


def check_race_auto_patcher(db, types, anomaly):
    """RaceAutoPatcher is not ported: it converts animals whose tools are not ToolCE, and
    with these mods there is none. Raises if one appears."""
    tool_ce = types.named("CombatExtended.ToolCE")
    tool = types.named("Verse.Tool")
    for name, thing in db.all("ThingDef"):
        race = _get(thing, "race")
        if race is None or not _is_animal(db, race, anomaly) or _get(thing, "tools") is None:
            continue
        if any(not types.instance_of(t, tool, tool_ce) for t in _items(_get(thing, "tools"))):
            raise BuildError(f"{name}: CombatExtended.Compatibility.RaceAutoPatcher would patch this animal, and "
                             "the generator does not port it")
