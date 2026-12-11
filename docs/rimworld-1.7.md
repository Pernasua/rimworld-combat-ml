# RimWorld 1.7 reference audit

The simulator uses Steam public build 27117547, game 1.7.5028 rev893 and
Assembly-CSharp 1.7.9833.26819. See the [build guide](setup.md) for the local reference layout.

## Combat data

Compared with 1.6.4871 rev590, all 51 registered Def types have identical
names and load order. The only changed fields in the 6,436 registered
defs are `ThingDef.graphicData` on `BiomutationWarmup`, `MetalHellFog`,
`MetalHellFogHigh`, `Mote_BeamRepeaterLaser`, `Mote_GraserBeamBase` and
`VoidNodeDistortion`. Stats, weapon and armor rules, abilities, and all
13 simulated combat mechanoid kinds retain their data. The 81 added
MaterialDefs and 194 added ShaderDefs are outside the headless simulation.

The Combat Extended overlay still uses CE 1.6.7.4.0, commit `979aed6f`,
over the new base pack. It contains 4,869 layered changes and 22 removals.
The merged pack has 10,142 defs. The observation schemas and the C ABI
stay at their existing versions.

## Waylith arithmetic

`UnityStubs.Mathf` uses single-precision `MathF` for most transcendentals.
`Asin` still widens through `Math.Asin`. The port also follows the
signed zero and NaN behavior of `Min` and `Max`, the out-of-range
sentinel for rounded integers, the inclusive `Approximately` check and
the unclamped `Repeat` result.

`UnityStubs.Vector3.Angle` uses float dot products and a double denominator
and arc cosine. Equality compares component values through `Single.Equals`.
`Verse.Projectile.CheckForFreeInterceptBetween` uses that equality for its
early return. The regression suite pins the resulting state and observation
bytes for the four schemas. Existing replay files retain their own version
in their metadata.
