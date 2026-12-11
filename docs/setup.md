# Build and test

[Simulator](../README.md) · [Reference version](rimworld-1.7.md) · [Data pack reference](data-pack.md) · [Python policy](policy.md)

The simulator runs without a game process. It builds its data packs locally from the game files and type declarations. The public repository includes the expected hashes and counts.

## 1. Prepare the inputs

Use a C++20 compiler, CMake 3.25 or later, Ninja, Bash, Git and Python with NumPy. The tested environment uses Apple Clang and Python 3.12. Install Node.js to include the replay player checks.

| Input | Version used by the tests |
| --- | --- |
| RimWorld | 1.7.5028 rev893, Steam build 27117547 |
| Game assembly | Assembly-CSharp 1.7.9833.26819 |
| Expansions | Royalty, Ideology, Biotech, Anomaly and Odyssey |
| Combat Extended | [v1.6.7.4.0](https://github.com/CombatExtended-Continued/CombatExtended/tree/979aed6f0dfe8d73775f0ef687445c6350bb120b) for the simulator overlay |

Create a reference directory outside this checkout. Copy the installation's `Data` directory and save its `Version.txt` as `GameVersion.txt`. Use ILSpy's project export for your copy of `Assembly-CSharp.dll`. The generator reads the C# type declarations and assembly metadata. The directory should look like this.

```text
1.7.9833/
  GameVersion.txt
  Data/
    Core/  Royalty/  Ideology/  Biotech/  Anomaly/  Odyssey/
  Assembly-CSharp/
    Properties/AssemblyInfo.cs
    Verse/
    RimWorld/
```

Keep the original file contents and line endings. Set these paths if you chose different locations.

```sh
export RWSIM_REFERENCE="$HOME/rimworld-reference/1.7.9833"
export RWSIM_CE_REFERENCE="$HOME/rimworld-reference/combat-extended-1.6"
```

The full suite tests both rulesets. For the CE overlay, use a Git checkout with the release tag intact. The simulator reads CE as source data. This does not establish in-game compatibility with RimWorld 1.7.

```sh
git clone --branch v1.6.7.4.0 --single-branch \
  https://github.com/CombatExtended-Continued/CombatExtended.git "$RWSIM_CE_REFERENCE"
```

## 2. Choose a build

**For a vanilla replay**, generate just the base pack and build the fight runner.

```sh
python3 -m tools.defs.build_pack
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --target rwsim_fight -j 3
```

**For development**, run the complete check. It generates both packs, builds the library and tools, then runs CTest and both Python suites.

```sh
scripts/check.sh
```

The [first replay](../README.md#replay-a-fight) works with either build. The [Python example](policy.md) uses the shared library from the full build.

## If a manifest differs

Compare the version, DLC list, exported C# files and CE tag against the table above. The pack hash covers raw input bytes and the generator source. A different ILSpy export can change the hash even if the counts match. Review differences before recording any new baseline. [How the generator checks a manifest](data-pack.md#manifest)
