"""Tests for tools/defs/ce_startup.py: Combat Extended's startup changes on small def sets
over synthetic C# declarations, rule by rule (docs/data-pack.md, "Combat Extended's startup
changes"). tools/defs/test_ce_pack.py checks them on the real pack."""

import tempfile
import unittest
from pathlib import Path

from tools.defs import ce_startup, deftypes
from tools.defs.build_pack import BuildError, EmittedDef
from tools.defs.test_build_pack import convert, plain

SOURCES = {
    "Verse/Def.cs": "namespace Verse;\n\npublic class Def\n{\n    public string defName;\n}\n",
    "Verse/Types.cs": ("namespace Verse;\n\npublic abstract class Verb { }\npublic class Verb_Shoot : Verb { }\n"
                       "public class Tool { }\npublic class CompProperties { }\npublic class ThingComp { }\n"
                       "public class CompEquippable : ThingComp { }\n"
                       "public class DefModExtension { }\n"),
    "RimWorld/Types.cs": ("using Verse;\nnamespace RimWorld;\n\npublic abstract class Verb_MeleeAttack : Verb { }\n"
                          "public class Verb_MeleeAttackDamage : Verb_MeleeAttack { }\n"
                          "public abstract class StatPart { }\npublic class StatPart_Stuff : StatPart { }\n"),
    "CombatExtended/Verbs.cs": ("using Verse;\nnamespace CombatExtended;\n\n"
                                "public class Verb_LaunchProjectileCE : Verb { }\n"
                                "public class Verb_ShootCE : Verb_LaunchProjectileCE { }\n"
                                "public class Verb_ShootCEOneUse : Verb_ShootCE { }\n"),
    # Defaults unlike CE's, so a test sees which ones the port read.
    "CombatExtended/Defs/BipodCategoryDef.cs": (
        "using Verse;\nnamespace CombatExtended;\n\npublic class BipodCategoryDef : Def\n{\n"
        "    public string bipod_id = \"Bipod_Undefined\";\n    public int ad_Range = 0;\n"
        "    public int setuptime = 240;\n    public float recoil_mult_setup = 1f;\n"
        "    public float recoil_mult_NOT_setup = 1.5f;\n    public float warmup_mult_setup = 1f;\n"
        "    public float warmup_mult_NOT_setup = 1f;\n    public float swayMult = 1f;\n"
        "    public float swayPenalty = 1.25f;\n    public Color logColor = Color.blue;\n}\n"),
    "CombatExtended/Defs/Types.cs": (
        "using Verse;\nnamespace CombatExtended;\n\npublic class CompProperties_BipodComp : CompProperties { }\n"
        "public class Comp_BurnDamageCalc : ThingComp { }\npublic class CompProperties_Inventory : CompProperties { }\n"
        "public class JobDefBipodCancelExtension : DefModExtension { }\n"
        "public class LoadoutPropertiesExtension : DefModExtension { }\n"
        "public class SquadLoadoutExtension : LoadoutPropertiesExtension { }\n"
        "public class ToolCE : Tool { }\n"),
    "CombatExtended/Defs/StuffToughnessMultiplierExtensionCE.cs": (
        "using Verse;\nnamespace CombatExtended;\n\nclass StuffToughnessMultiplierExtensionCE : DefModExtension\n{\n"
        "    public float toughnessMultiplier = 1f; // Value to multiply the original toughness value\n}\n"),
    # Defaults unlike the game's and CE's, so the tests see which ones the port read.
    "Verse/VerbProperties.cs": ("namespace Verse;\n\npublic class VerbProperties\n{\n"
                                "    public int burstShotCount = 2;\n    public int ticksBetweenBurstShots = 12;\n}\n"),
    "RimWorld/Comps.cs": ("using Verse;\nnamespace RimWorld;\n\npublic class CompUniqueWeapon : ThingComp { }\n"
                          "public class CompProperties_UniqueWeapon : CompProperties\n{\n"
                          "    public CompProperties_UniqueWeapon()\n    {\n        compClass = typeof(CompUniqueWeapon);\n"
                          "    }\n}\n"),
    "CombatExtended/Ammo.cs": (
        "using Verse;\nnamespace CombatExtended;\n\npublic class VerbPropertiesCE : VerbProperties\n{\n"
        "    public float recoilAmount = 0.25f;\n}\n"
        "public class CompAmmoUser : ThingComp { }\npublic class CompMeleeTargettingGizmo : ThingComp { }\n"
        "public class CompProperties_AmmoUser : CompProperties\n{\n    public int AmmoGenPerMagOverride = 3;\n"
        "    public float reloadTime = 2.5f;\n    public CompProperties_AmmoUser()\n    {\n"
        "        compClass = typeof(CompAmmoUser); // the constructor's\n    }\n}\n"
        "public class CompProperties_UnderBarrel : CompProperties\n{\n"
        "    public CompProperties_AmmoUser propsUnderBarrel;\n}\n"),
}
SETTINGS = {"enableWeaponToughnessAutopatcher": True, "enablePawnKindAutopatcher": True, "enableRaceAutopatcher": True,
            "enableAmmoSystem": True}
PACKAGES = ("ludeon.rimworld", "ludeon.rimworld.anomaly", "ceteam.combatextended")
# The defs every run reads: ArmorRating_Sharp's StatPart_Stuff, the flesh types, the
# maneuvers and their damage.
BASE = {
    "StatDef": ['<StatDef><defName>ArmorRating_Sharp</defName><parts><li Class="StatPart_Stuff">'
                '<stuffPowerStat>StuffPower_Armor_Sharp</stuffPowerStat></li></parts></StatDef>'],
    "FleshTypeDef": ["<FleshTypeDef><defName>Normal</defName></FleshTypeDef>",
                     "<FleshTypeDef><defName>Mechanoid</defName><isOrganic>false</isOrganic></FleshTypeDef>",
                     "<FleshTypeDef><defName>EntityFlesh</defName></FleshTypeDef>"],
    "DamageDef": ["<DamageDef><defName>Cut</defName><armorCategory>Sharp</armorCategory></DamageDef>",
                  "<DamageDef><defName>Blunt</defName><armorCategory>Blunt</armorCategory></DamageDef>"],
    "ManeuverDef": ["<ManeuverDef><defName>Smash</defName><requiredCapacity>Blunt</requiredCapacity>"
                    "<verb><verbClass>Verb_MeleeAttackDamage</verbClass><meleeDamageDef>Blunt</meleeDamageDef></verb>"
                    "</ManeuverDef>",
                    "<ManeuverDef><defName>Slash</defName><requiredCapacity>Cut</requiredCapacity>"
                    "<verb><verbClass>Verb_MeleeAttackDamage</verbClass><meleeDamageDef>Cut</meleeDamageDef></verb>"
                    "</ManeuverDef>"],
}


def weapon(name, bulk=None, *more, tech="Industrial"):
    stats = f"<statBases><Mass>1</Mass>{'' if bulk is None else f'<Bulk>{bulk}</Bulk>'}</statBases>"
    return (f"<ThingDef><defName>{name}</defName><category>Item</category><techLevel>{tech}</techLevel>"
            f"{stats}{''.join(more)}</ThingDef>")


SHOOT = "<verbs><li><verbClass>CombatExtended.Verb_ShootCE</verbClass></li></verbs>"
SHARP = "<tools><li><capacities><li>Cut</li></capacities></li></tools>"
BLUNT = "<tools><li><capacities><li>Blunt</li></capacities></li></tools>"
STUFF = "<stuffCategories><li>Metallic</li></stuffCategories>"


class StartupCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.root = Path(cls.folder.name)
        decls = []
        for relative, text in SOURCES.items():
            path = cls.root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
            decls.extend(deftypes.scan_source(text, relative))
        cls.table = deftypes.TypeTable(decls)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def run_startup(self, defs, settings=SETTINGS, packages=PACKAGES):
        """Runs the changes on BASE plus the given {type: [xml]}; returns ({type: {name:
        plain def}}, logged errors)."""
        lists = {}
        for def_type, xmls in [*BASE.items(), *defs.items()]:
            for xml in xmls:
                json = convert(xml)
                lists.setdefault(def_type, []).append(EmittedDef(def_type, None, json.get("defName"), json, "test"))
        logged = ce_startup.apply(lists, self.table, settings, self.root, self.root, packages)
        return {t: {d.def_name: plain(d.json) for d in entries} for t, entries in lists.items()}, logged


class BipodInjectorTest(StartupCase):
    CATEGORY = ("<BipodCategoryDef><defName>bipodTest</defName><bipod_id>Bipod_Test</bipod_id><ad_Range>7</ad_Range>"
                "<recoil_mult_setup>0.9</recoil_mult_setup><swayMult>0.5</swayMult></BipodCategoryDef>")

    def test_a_tagged_gun_keeps_its_first_ce_verb_and_gets_the_category_numbers(self):
        gun = ("<ThingDef><defName>Gun</defName><weaponTags><li>Rifle</li><li>Bipod_Test</li></weaponTags><verbs>"
               "<li><verbClass>Verb_Shoot</verbClass><range>9</range></li>"
               "<li><verbClass>CombatExtended.Verb_ShootCEOneUse</verbClass><range>30</range></li>"
               "<li><verbClass>CombatExtended.Verb_ShootCE</verbClass><range>50</range></li></verbs>"
               "<comps><li><compClass>CompEquippable</compClass></li></comps>"
               "<statBases><Mass>5</Mass></statBases></ThingDef>")
        defs, logged = self.run_startup({"BipodCategoryDef": [self.CATEGORY], "ThingDef": [gun]})
        result = defs["ThingDef"]["Gun"]
        # The first verb that is a Verb_ShootCE or a subclass, alone.
        self.assertEqual(result["verbs"], [{"verbClass": "CombatExtended.Verb_ShootCEOneUse", "range": "30"}])
        # The object initializer's fields: the category's values, else BipodCategoryDef's
        # C# defaults (recoil_mult_NOT_setup 1.5f, swayPenalty 1.25f in this source).
        self.assertEqual(result["comps"][1], {
            "@Class": "CombatExtended.CompProperties_BipodComp", "catDef": "bipodTest", "swayMult": "0.5",
            "swayPenalty": "1.25", "additionalrange": "7", "recoilMulton": "0.9", "recoilMultoff": "1.5",
            "ticksToSetUp": "240", "warmupMult": "1", "warmupPenalty": "1"})
        # BipodStats, then DefUtility.ProcessWeapons' stats of the kept verb (no
        # VerbPropertiesCE, so no recoil; the source's verb defaults 12 and 2).
        self.assertEqual(result["statBases"], {"Mass": "5", "BipodStats": "0", "TicksBetweenBurstShots": "12",
                                               "BurstShotCount": "2", "Recoil": "0"})
        self.assertEqual(logged, [])

    def test_guns_without_the_tag_or_a_ce_verb_are_left(self):
        launcher = ("<ThingDef><defName>Launcher</defName><weaponTags><li>Bipod_Test</li></weaponTags>"
                    "<verbs><li><verbClass>Verb_Shoot</verbClass></li></verbs><comps /><statBases /></ThingDef>")
        other = ("<ThingDef><defName>Other</defName><weaponTags><li>Bipod_Other</li></weaponTags>"
                 f"{SHOOT}<comps /><statBases /></ThingDef>")
        defs, _ = self.run_startup({"BipodCategoryDef": [self.CATEGORY], "ThingDef": [launcher, other]})
        self.assertEqual(defs["ThingDef"]["Launcher"]["verbs"], [{"verbClass": "Verb_Shoot"}])
        self.assertEqual(defs["ThingDef"]["Other"]["comps"], "")
        self.assertNotIn("BipodStats", defs["ThingDef"]["Other"]["statBases"])

    def test_a_gun_without_comps_fails_as_the_game_does(self):
        gun = f"<ThingDef><defName>Gun</defName><weaponTags><li>Bipod_Test</li></weaponTags>{SHOOT}</ThingDef>"
        with self.assertRaisesRegex(BuildError, "Gun has no comps"):
            self.run_startup({"BipodCategoryDef": [self.CATEGORY], "ThingDef": [gun]})

    def test_wait_jobs_get_the_cancel_extension(self):
        jobs = ["<JobDef><defName>Wait_Combat</defName><modExtensions><li Class=\"Other\" /></modExtensions></JobDef>",
                "<JobDef><defName>Await</defName></JobDef>", "<JobDef><defName>WAIT_Long</defName></JobDef>",
                "<JobDef><defName>Goto</defName></JobDef>"]
        defs, _ = self.run_startup({"JobDef": jobs})
        cancel = {"@Class": "CombatExtended.JobDefBipodCancelExtension"}
        self.assertEqual(defs["JobDef"]["Wait_Combat"]["modExtensions"], [{"@Class": "Other"}, cancel])
        self.assertEqual(defs["JobDef"]["Await"]["modExtensions"], [cancel])  # "wait", ordinal
        self.assertNotIn("modExtensions", defs["JobDef"]["WAIT_Long"])
        self.assertNotIn("modExtensions", defs["JobDef"]["Goto"])


class BurnCompAdderTest(StartupCase):
    def test_every_race_gets_the_burn_comp(self):
        human = ("<ThingDef><defName>Human</defName><race><intelligence>Humanlike</intelligence></race>"
                 "<comps><li><compClass>CompA</compClass></li></comps></ThingDef>")
        bare = "<ThingDef><defName>Drone</defName><race><intelligence>ToolUser</intelligence></race></ThingDef>"
        rock = "<ThingDef><defName>Rock</defName></ThingDef>"
        defs, _ = self.run_startup({"ThingDef": [human, bare, rock]})
        burn = {"compClass": "CombatExtended.Comp_BurnDamageCalc"}
        # MeleeTargettingAdd's comp follows on the humanlike race.
        self.assertEqual(defs["ThingDef"]["Human"]["comps"][:2], [{"compClass": "CompA"}, burn])
        self.assertEqual(defs["ThingDef"]["Drone"]["comps"], [burn])
        self.assertNotIn("comps", defs["ThingDef"]["Rock"])


class MeleeTargettingAddTest(StartupCase):
    def test_every_humanlike_race_gets_the_targetting_comp_after_its_others(self):
        human = ("<ThingDef><defName>Human</defName><race><intelligence>Humanlike</intelligence></race>"
                 "<comps><li><compClass>CompA</compClass></li></comps></ThingDef>")
        drone = "<ThingDef><defName>Drone</defName><race><intelligence>ToolUser</intelligence></race></ThingDef>"
        boar = "<ThingDef><defName>Boar</defName><race /></ThingDef>"  # intelligence Animal by default
        defs, _ = self.run_startup({"ThingDef": [human, drone, boar]})
        burn = {"compClass": "CombatExtended.Comp_BurnDamageCalc"}
        gizmo = {"compClass": "CombatExtended.CompMeleeTargettingGizmo"}
        self.assertEqual(defs["ThingDef"]["Human"]["comps"], [{"compClass": "CompA"}, burn, gizmo])
        self.assertEqual(defs["ThingDef"]["Drone"]["comps"], [burn])
        self.assertEqual(defs["ThingDef"]["Boar"]["comps"], [burn])


def gun(name, ammo_set, *more):
    return (f"<ThingDef><defName>{name}</defName><category>Item</category>{SHOOT}<statBases><Mass>3</Mass>"
            f"</statBases><comps><li Class=\"CombatExtended.CompProperties_AmmoUser\"><ammoSet>{ammo_set}</ammoSet>"
            f"</li></comps>{''.join(more)}</ThingDef>")


def ammo(name, *more, tagged=True):
    tags = "<tradeTags><li>CE_AmmoInjector</li></tradeTags>" if tagged else "<tradeTags><li>CE_Ammo</li></tradeTags>"
    return (f"<ThingDef Class=\"CombatExtended.AmmoDef\"><defName>{name}</defName><menuHidden>True</menuHidden>"
            f"<destroyOnDrop>True</destroyOnDrop>{tags}{''.join(more)}</ThingDef>")


class AmmoInjectorTest(StartupCase):
    SETS = ["<AmmoSetDef><defName>Set_Rifle</defName><ammoTypes><Ammo_FMJ>Bullet_FMJ</Ammo_FMJ>"
            "<Ammo_Untagged>Bullet_U</Ammo_Untagged></ammoTypes></AmmoSetDef>",
            "<AmmoSetDef><defName>Set_Rare</defName><ammoTypes><Ammo_Rare>Bullet_R</Ammo_Rare></ammoTypes></AmmoSetDef>",
            "<AmmoSetDef><defName>Set_Shell</defName><ammoTypes><Ammo_Shell>Bullet_S</Ammo_Shell></ammoTypes>"
            "</AmmoSetDef>",
            "<AmmoSetDef><defName>Set_Grenade</defName><ammoTypes><Ammo_Grenade>Bullet_G</Ammo_Grenade></ammoTypes>"
            "</AmmoSetDef>"]
    AMMO = [ammo("Ammo_FMJ"), ammo("Ammo_Untagged", tagged=False), ammo("Ammo_Rare"), ammo("Ammo_Unused"),
            ammo("Ammo_Shell", "<isMortarAmmo>true</isMortarAmmo>"), ammo("Ammo_Grenade")]

    def flags(self, guns, settings=SETTINGS):
        defs, _ = self.run_startup({"AmmoSetDef": self.SETS, "ThingDef": [*self.AMMO, *guns]}, settings)
        return {name: (thing["menuHidden"], thing["destroyOnDrop"]) for name, thing in defs["ThingDef"].items()
                if name.startswith("Ammo_")}

    def test_the_ammo_of_every_generated_weapon_is_shown_and_kept(self):
        rare = gun("Gun_Rare", "Set_Rare", "<generateAllowChance>0</generateAllowChance>",
                   "<tradeability>Sellable</tradeability>")
        launcher = ("<ThingDef><defName>Gun_Launcher</defName><category>Item</category>"
                    f"{SHOOT}<statBases><Mass>3</Mass></statBases><comps>"
                    "<li Class=\"CombatExtended.CompProperties_UnderBarrel\"><propsUnderBarrel>"
                    "<ammoSet>Set_Grenade</ammoSet></propsUnderBarrel></li></comps></ThingDef>")
        flags = self.flags([gun("Gun_Rifle", "Set_Rifle"), rare, launcher])
        shown, hidden = ("false", "false"), ("True", "True")
        self.assertEqual(flags["Ammo_FMJ"], shown)
        self.assertEqual(flags["Ammo_Grenade"], shown)  # an under-barrel launcher's set
        self.assertEqual(flags["Ammo_Untagged"], hidden)  # no CE_AmmoInjector trade tag
        self.assertEqual(flags["Ammo_Rare"], hidden)  # never generated, and traders only buy it
        self.assertEqual(flags["Ammo_Unused"], hidden)
        self.assertEqual(flags["Ammo_Shell"], hidden)  # no weapon uses the set
        # A turret gun or a unique weapon counts whatever its generation and trade.
        turret = rare.replace("<comps>", "<weaponTags><li>TurretGun</li></weaponTags><comps>")
        self.assertEqual(self.flags([turret])["Ammo_Rare"], shown)
        unique = rare.replace("<comps>", "<comps><li Class=\"CompProperties_UniqueWeapon\" />")
        self.assertEqual(self.flags([unique])["Ammo_Rare"], shown)

    def test_with_the_ammo_system_off_only_mortar_rounds_are_shown(self):
        flags = self.flags([gun("Gun_Rifle", "Set_Rifle"), gun("Gun_Mortar", "Set_Shell")],
                           settings={**SETTINGS, "enableAmmoSystem": False})
        self.assertEqual(flags["Ammo_FMJ"], ("true", "true"))
        self.assertEqual(flags["Ammo_Shell"], ("false", "false"))


class ProcessWeaponsTest(StartupCase):
    def stats(self, things):
        defs, _ = self.run_startup({"AmmoSetDef": AmmoInjectorTest.SETS,
                                    "ThingDef": [*AmmoInjectorTest.AMMO, *things]})
        return {name: thing.get("statBases") for name, thing in defs["ThingDef"].items()}

    def test_a_ce_weapon_gets_its_verbs_burst_and_recoil_and_its_ammo_user_reload(self):
        verbs = ("<verbs><li Class=\"CombatExtended.VerbPropertiesCE\"><verbClass>CombatExtended.Verb_ShootCE"
                 "</verbClass><burstShotCount>6</burstShotCount><ticksBetweenBurstShots>4</ticksBetweenBurstShots>"
                 "<recoilAmount>1.5</recoilAmount></li><li><verbClass>Verb_Shoot</verbClass>"
                 "<ticksBetweenBurstShots>9</ticksBetweenBurstShots></li></verbs>")
        rifle = (f"<ThingDef><defName>Rifle</defName><category>Item</category>{verbs}"
                 "<statBases><Mass>3</Mass><Recoil>2</Recoil></statBases><comps>"
                 "<li Class=\"CombatExtended.CompProperties_AmmoUser\"><reloadTime>4</reloadTime></li></comps>"
                 "</ThingDef>")
        stats = self.stats([rifle, gun("Pistol", "Set_Rifle"), weapon("Club", "2", BLUNT)])
        # The largest burst (6, the other verb's default 2) and ticks (9 over 4); the
        # Recoil already set stays; the ammo user's reloadTime and the source's
        # AmmoGenPerMagOverride default 3.
        self.assertEqual(stats["Rifle"], {"Mass": "3", "Recoil": "2", "TicksBetweenBurstShots": "9",
                                          "BurstShotCount": "6", "ReloadTime": "4", "AmmoGenPerMagOverride": "3"})
        # The source's defaults: VerbProperties 12 and 2, no VerbPropertiesCE recoil,
        # CompProperties_AmmoUser.reloadTime 2.5.
        self.assertEqual(stats["Pistol"], {"Mass": "3", "TicksBetweenBurstShots": "12", "BurstShotCount": "2",
                                           "Recoil": "0", "ReloadTime": "2.5", "AmmoGenPerMagOverride": "3"})
        # No CE shooting verb (the toughness patcher's stat aside).
        self.assertFalse({"TicksBetweenBurstShots", "BurstShotCount", "Recoil", "ReloadTime"} & set(stats["Club"]))

    def test_only_a_comp_of_class_comp_ammo_user_reloads(self):
        other = gun("Gun_Other", "Set_Rifle").replace("<ammoSet>", "<compClass>CompEquippable</compClass><ammoSet>")
        stats = self.stats([other])
        self.assertEqual(stats["Gun_Other"], {"Mass": "3", "TicksBetweenBurstShots": "12", "BurstShotCount": "2",
                                              "Recoil": "0"})

    def test_a_weapon_without_stat_bases_fails_as_the_game_does(self):
        bare = f"<ThingDef><defName>Bare</defName><category>Item</category>{SHOOT}</ThingDef>"
        with self.assertRaisesRegex(BuildError, "Bare has no statBases"):
            self.stats([bare])


class WeaponToughnessTest(StartupCase):
    RAW = ('<ThingCategoryDef><defName>Raw</defName></ThingCategoryDef>',
           '<ThingCategoryDef><defName>RawMeat</defName><parent>Raw</parent></ThingCategoryDef>')

    def toughness(self, things, recipes=(), categories=(), settings=SETTINGS):
        steel = ("<ThingDef><defName>Steel</defName><statBases><StuffPower_Armor_Sharp>0.5</StuffPower_Armor_Sharp>"
                 "</statBases></ThingDef>")
        plasteel = ("<ThingDef><defName>Plasteel</defName><statBases><StuffPower_Armor_Sharp>4"
                    "</StuffPower_Armor_Sharp></statBases><modExtensions><li Class=\"CombatExtended."
                    "StuffToughnessMultiplierExtensionCE\"><toughnessMultiplier>0.5</toughnessMultiplier></li>"
                    "</modExtensions></ThingDef>")
        meats = ["<ThingDef><defName>Meat_A</defName><thingCategories><li>RawMeat</li></thingCategories></ThingDef>",
                 "<ThingDef><defName>Meat_B</defName><thingCategories><li>RawMeat</li></thingCategories></ThingDef>"]
        defs, logged = self.run_startup({"ThingDef": [steel, plasteel, *meats, *things], "RecipeDef": list(recipes),
                                         "ThingCategoryDef": list(categories)}, settings)
        stats = {}
        for name, thing in defs["ThingDef"].items():
            bases = thing.get("statBases")
            found = {k: v for k, v in bases.items() if k in ("ToughnessRating", "StuffEffectMultiplierToughness")} \
                if isinstance(bases, dict) else {}
            if found:
                stats[name] = found
        return stats, logged

    def test_the_thickness_rules(self):
        stats, logged = self.toughness([
            weapon("Sword", "4", SHARP, STUFF), weapon("Hammer", "4", BLUNT, STUFF),
            weapon("Monoblade", "4", SHARP, tech="Ultra"), weapon("Lance", "9", SHOOT, BLUNT, tech="Spacer"),
            weapon("Toughened", "4", SHARP).replace("<Mass>1</Mass>", "<ToughnessRating>3</ToughnessRating>"),
            weapon("Feather", None, SHARP), weapon("Pebble", "0", BLUNT)])
        self.assertEqual(stats, {
            "Sword": {"StuffEffectMultiplierToughness": "2"},  # sqrt(4)
            "Hammer": {"StuffEffectMultiplierToughness": "4"},  # times 2: melee with no sharp maneuver
            "Monoblade": {"ToughnessRating": "8"},  # times 4 for Ultra, no recipe: times 1
            "Lance": {"ToughnessRating": "6"},  # times 2 for Spacer; ranged, so no blunt factor
            "Toughened": {"ToughnessRating": "3"}})  # already rated; no Bulk or Bulk 0 is skipped
        self.assertEqual(logged, [])

    def test_the_recipe_rules(self):
        make = "<recipeMaker><workAmount>1</workAmount></recipeMaker>"
        recipes = [
            # Biggest ingredient a category: not fixed, no thingDefs, so one.
            "<RecipeDef><defName>MakeGrenade</defName><products><Grenade>5</Grenade></products><ingredients>"
            "<li><filter><thingDefs><li>Steel</li></thingDefs></filter><count>4</count></li>"
            "<li><filter><categories><li>Raw</li></categories></filter><count>9</count></li></ingredients></RecipeDef>",
            # Biggest ingredient two defs: the strongest, Plasteel's 4 times its 0.5.
            "<RecipeDef><defName>MakeJavelin</defName><products><Javelin>1</Javelin></products><ingredients>"
            "<li><filter><thingDefs><li>Steel</li><li>Plasteel</li></thingDefs></filter><count>3</count></li>"
            "</ingredients></RecipeDef>",
            # An XML recipe comes before the Make_ recipe.
            "<RecipeDef><defName>MakeCarbine</defName><products><Carbine>1</Carbine></products><ingredients>"
            "<li><filter><thingDefs><li>Plasteel</li></thingDefs></filter></li></ingredients></RecipeDef>"]
        stats, logged = self.toughness([
            # Make_ recipe from costList: Steel and Plasteel tie at 10, MaxBy keeps Steel.
            weapon("Rifle", "9", SHOOT, make, "<costList><Steel>10</Steel><Plasteel>10</Plasteel></costList>"),
            weapon("Grenade", "1", SHOOT), weapon("Javelin", "4", SHOOT),
            weapon("Carbine", "4", SHOOT, make, "<costList><Steel>10</Steel></costList>"),
            weapon("Unique", "4", SHOOT, '<recipeMaker IsNull="True" />', "<costList><Steel>10</Steel></costList>")],
            recipes, self.RAW)
        self.assertEqual(stats, {
            "Rifle": {"ToughnessRating": "1.5"},  # 3 times Steel's 0.5
            "Grenade": {"ToughnessRating": "1"},
            "Javelin": {"ToughnessRating": "4"},  # 2 times 2
            "Carbine": {"ToughnessRating": "4"},  # 2 times Plasteel's 4 times 0.5
            "Unique": {"ToughnessRating": "2"}})  # recipeMaker null: no recipe
        self.assertEqual(logged, [])

    def test_what_the_patcher_catches_is_logged_and_the_weapon_left(self):
        recipes = ["<RecipeDef><defName>MakeBrick</defName><products><Brick>1</Brick></products><ingredients>"
                   "<li><filter><thingDefs><li>Clay</li></thingDefs></filter></li></ingredients></RecipeDef>",
                   "<RecipeDef><defName>MakeDart</defName><products><Dart>1</Dart></products><ingredients>"
                   "<li><filter><thingDefs><li>Missing</li></thingDefs><categories><li>Raw</li></categories>"
                   "</filter></li></ingredients></RecipeDef>"]
        stats, logged = self.toughness([
            "<ThingDef><defName>Clay</defName></ThingDef>",  # no statBases: the fixed ingredient read throws
            weapon("Brick", "4", SHOOT), weapon("Dart", "4", SHOOT)], recipes, self.RAW)
        self.assertEqual(stats, {})
        self.assertEqual([where for where, _ in logged], ["Brick", "Dart"])
        self.assertIn("NullReferenceException", logged[0][1])
        self.assertIn("Sequence contains no elements", logged[1][1])  # thingDefs lists only a missing def

    def test_off_in_the_settings(self):
        stats, _ = self.toughness([weapon("Sword", "4", SHARP, STUFF)],
                                  settings={**SETTINGS, "enableWeaponToughnessAutopatcher": False})
        self.assertEqual(stats, {})


class PawnKindPatcherTest(StartupCase):
    INVENTORY = "<comps><li Class=\"CombatExtended.CompProperties_Inventory\" /></comps>"

    def race(self, name, intelligence, flesh, inventory=True):
        return (f"<ThingDef><defName>{name}</defName><race><intelligence>{intelligence}</intelligence>"
                f"<fleshType>{flesh}</fleshType></race>{self.INVENTORY if inventory else ''}</ThingDef>")

    def kinds(self, packages=PACKAGES, settings=SETTINGS):
        races = [self.race("Human", "Humanlike", "Normal"), self.race("Wolf", "Animal", "Normal"),
                 self.race("Mech", "ToolUser", "Mechanoid"), self.race("Horror", "Animal", "EntityFlesh"),
                 self.race("Villager", "Humanlike", "Normal", inventory=False)]
        kinds = ["<PawnKindDef><defName>Colonist</defName><race>Human</race></PawnKindDef>",
                 "<PawnKindDef><defName>Gunner</defName><race>Human</race><modExtensions>"
                 "<li Class=\"CombatExtended.SquadLoadoutExtension\" /></modExtensions></PawnKindDef>",
                 "<PawnKindDef><defName>Pup</defName><race>Wolf</race></PawnKindDef>",
                 "<PawnKindDef><defName>Scyther</defName><race>Mech</race></PawnKindDef>",
                 "<PawnKindDef><defName>Lurker</defName><race>Horror</race></PawnKindDef>",
                 "<PawnKindDef><defName>Peasant</defName><race>Villager</race></PawnKindDef>"]
        defs, _ = self.run_startup({"ThingDef": races, "PawnKindDef": kinds}, settings, packages)
        loadout = {"@Class": "CombatExtended.LoadoutPropertiesExtension", "primaryMagazineCount": "2~5"}
        return sorted(name for name, kind in defs["PawnKindDef"].items()
                      if loadout in (kind.get("modExtensions") or []))

    def test_kinds_of_non_animal_races_with_an_inventory_get_a_loadout(self):
        # Gunner has a LoadoutPropertiesExtension subclass; Pup's race is an animal;
        # Peasant's race has no inventory.
        self.assertEqual(self.kinds(), ["Colonist", "Lurker", "Scyther"])
        # Without Anomaly an EntityFlesh race is an animal.
        self.assertEqual(self.kinds(packages=("ludeon.rimworld", "ceteam.combatextended")), ["Colonist", "Scyther"])
        self.assertEqual(self.kinds(settings={**SETTINGS, "enablePawnKindAutopatcher": False}), [])


class RaceAutoPatcherTest(StartupCase):
    def test_an_animal_the_race_patcher_would_convert_fails(self):
        wolf = ("<ThingDef><defName>Wolf</defName><race><intelligence>Animal</intelligence></race>"
                "<tools><li Class=\"CombatExtended.ToolCE\" /><li /></tools></ThingDef>")
        with self.assertRaisesRegex(BuildError, "Wolf: CombatExtended.Compatibility.RaceAutoPatcher"):
            self.run_startup({"ThingDef": [wolf]})
        self.run_startup({"ThingDef": [wolf.replace("<li />", "")]})
        self.run_startup({"ThingDef": [wolf]}, settings={**SETTINGS, "enableRaceAutopatcher": False})


class SettingsTest(StartupCase):
    def test_a_setting_the_settings_class_lacks_fails(self):
        with self.assertRaisesRegex(BuildError, "no bool field enablePawnKindAutopatcher"):
            self.run_startup({}, settings={"enableWeaponToughnessAutopatcher": False, "enableRaceAutopatcher": False})


class ReaderTest(unittest.TestCase):
    def test_fields_and_their_defaults(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "A.cs"
            path.write_text("namespace N;\npublic class A\n{\n    [Unsaved] public int a = 3;\n"
                            "    public float b = 0.5f;\n    public float c;\n    private string d = \"x;y\";\n"
                            "    public int E => a;\n"
                            "    public void F() { int g = 1; }\n    public Color h = Color.blue;\n}\n",
                            encoding="utf-8")
            fields = ce_startup.read_fields(path, "A")
            self.assertEqual(sorted(fields), ["a", "b", "c", "d", "h"])
            self.assertEqual([ce_startup.default_text(fields, n, "A.cs") for n in "abc"], ["3", "0.5", "0"])
            with self.assertRaisesRegex(BuildError, "not a numeric literal"):
                ce_startup.default_text(fields, "h", "A.cs")

    def test_float_text_is_the_shortest_that_reads_back(self):
        self.assertEqual(ce_startup.float_text(ce_startup.f32(2.0 ** 0.5)), "1.4142135")
        self.assertEqual(ce_startup.float_text(ce_startup.f32(8 ** 0.5)), "2.828427")
        self.assertEqual(ce_startup.float_text(ce_startup.f32(ce_startup.f32(0.1) * 5)), "0.5")
        self.assertEqual(ce_startup.float_text(0.0), "0")
        self.assertEqual(ce_startup.float_text(10.0), "10")  # not 1e+01
        self.assertEqual(ce_startup.float_text(150.0), "150")


if __name__ == "__main__":
    unittest.main()
