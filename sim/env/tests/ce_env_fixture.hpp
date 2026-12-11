#pragma once

// Combat Extended fights through the Env (schema v3_ce): the Combat Extended
// pack set (data/packs/vanilla.json with mods/combat_extended.json, which
// scripts/check.sh builds), scenarios on it and configs naming it.

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../../world/tests/ce_pack_fixture.hpp"
#include "env_run_fixture.hpp"
#include "rwsim/core/io.hpp"

namespace rwsim::env_test {

inline std::shared_ptr<const DataPack> ce_pack() { return world_test::combat_extended_pack(); }

// An rwsim-scenario-1 document on the Combat Extended pack set (it names the
// ruleset and the overlay).
inline scenario::ScenarioSpec ce_spec_from(std::string_view json) {
  return scenario::ScenarioSpec::from_json(Json::parse(json), *ce_pack());
}

// A library scenario of data/scenarios moved onto the Combat Extended pack
// set.
inline scenario::ScenarioSpec ce_library_spec(std::string_view name) {
  Json json = Json::parse(io::read_file(test::source_path("data/scenarios/" + std::string(name) + ".json")));
  json.set("ruleset", "combat_extended");
  json.set("mod_packs", Json::parse(R"(["mods/combat_extended.json"])"));
  return scenario::ScenarioSpec::from_json(json, *ce_pack());
}

// config_for on the scenario's pack set.
inline env::EnvConfig ce_config_for(const scenario::ScenarioSpec& spec, const std::vector<std::string>& team_control,
                                    const env::TierSettings& tier = env::TierSettings::unshackled()) {
  env::EnvConfig config = config_for(spec, team_control, tier);
  config.pack_set = spec.pack_set;
  return config;
}

// Two drafted colonists with assault rifles loaded with ball rounds (FMJ),
// each carrying 60 ball and 30 armor-piercing rounds, on the west of an open
// 40 x 40 arena, against a mercenary gunner with an assault rifle and one
// with a pump shotgun, carrying their own rounds, from the east. The
// colonists can reload and switch to the armor-piercing rounds.
inline scenario::ScenarioSpec ce_rifles() {
  return ce_spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "ce_rifles",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [
          {"kind": "Colonist", "weapon": "Gun_AssaultRifle", "loaded_ammo": "Ammo_556x45mmNATO_FMJ",
           "ammo": [{"def": "Ammo_556x45mmNATO_FMJ", "count": 60}, {"def": "Ammo_556x45mmNATO_AP", "count": 30}]},
          {"kind": "Colonist", "weapon": "Gun_AssaultRifle", "loaded_ammo": "Ammo_556x45mmNATO_FMJ",
           "ammo": [{"def": "Ammo_556x45mmNATO_FMJ", "count": 60}, {"def": "Ammo_556x45mmNATO_AP", "count": 30}]}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [
          {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle", "loaded_ammo": "Ammo_556x45mmNATO_FMJ",
           "ammo": [{"def": "Ammo_556x45mmNATO_FMJ", "count": 90}]},
          {"kind": "Mercenary_Gunner", "weapon": "Gun_PumpShotgun", "loaded_ammo": "Ammo_12Gauge_Buck",
           "ammo": [{"def": "Ammo_12Gauge_Buck", "count": 40}]}],
         "lord": "assault_colony"}]}
    ],
    "ruleset": "combat_extended",
    "mod_packs": ["mods/combat_extended.json"]
  })");
}

// A drafted colonist wearing the turret pack and one wearing the marine
// grenadier armor, with assault rifles, on the west of an open 40 x 40 arena
// against two mercenary gunners from the east.
inline scenario::ScenarioSpec ce_packs() {
  return ce_spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "ce_packs",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [
          {"kind": "Colonist", "weapon": "Gun_AssaultRifle", "apparel": ["Apparel_PackTurret"]},
          {"kind": "Colonist", "weapon": "Gun_AssaultRifle", "apparel": ["Apparel_ArmorMarineGrenadier"]}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"},
                   {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"}],
         "lord": "assault_colony"}]}
    ],
    "ruleset": "combat_extended",
    "mod_packs": ["mods/combat_extended.json"]
  })");
}

// A drafted colonist with frag grenades (a Combat Extended one-use weapon
// without CompFireModes, which throws snapshots only) and one with a 40x46mm
// grenade launcher loaded with high-explosive rounds, carrying six more (its
// verb takes cell targets), on the west of an open 40 x 40 arena against two
// mercenary slashers with steel knives charging from the east.
inline scenario::ScenarioSpec ce_grenadiers() {
  return ce_spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "ce_grenadiers",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [
          {"kind": "Colonist", "weapon": "Weapon_GrenadeFrag"},
          {"kind": "Colonist", "weapon": "CE_GrenadeLauncher", "loaded_ammo": "Ammo_40x46mmGrenade_HE",
           "ammo": [{"def": "Ammo_40x46mmGrenade_HE", "count": 6}]}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Slasher", "weapon": "MeleeWeapon_Knife", "weapon_stuff": "Steel"},
                   {"kind": "Mercenary_Slasher", "weapon": "MeleeWeapon_Knife", "weapon_stuff": "Steel"}],
         "lord": "assault_colony"}]}
    ],
    "ruleset": "combat_extended",
    "mod_packs": ["mods/combat_extended.json"]
  })");
}

// Two drafted colonists with assault rifles on the west of an open 40 x 40
// arena against a mercenary gunner with a 40x46mm grenade launcher loaded
// with high-explosive rounds, carrying six more (an area weapon, for which
// CE's fire selection always picks snapshots), and one with an assault rifle
// from the east.
inline scenario::ScenarioSpec ce_launcher_raid() {
  return ce_spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "ce_launcher_raid",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_AssaultRifle"},
                   {"kind": "Colonist", "weapon": "Gun_AssaultRifle"}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [
          {"kind": "Mercenary_Gunner", "weapon": "CE_GrenadeLauncher", "loaded_ammo": "Ammo_40x46mmGrenade_HE",
           "ammo": [{"def": "Ammo_40x46mmGrenade_HE", "count": 6}]},
          {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"}],
         "lord": "assault_colony"}]}
    ],
    "ruleset": "combat_extended",
    "mod_packs": ["mods/combat_extended.json"]
  })");
}

}  // namespace rwsim::env_test
