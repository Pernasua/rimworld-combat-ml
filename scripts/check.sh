#!/usr/bin/env bash
# The repository gate: configure, build, run every C++ test area, the Python
# tool tests and the Python package's tests. Usage: scripts/check.sh [ctest -R regex]
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
build="${RWSIM_BUILD_DIR:-$root/build}"
jobs="${RWSIM_JOBS:-3}"
reference="${RWSIM_REFERENCE:-$HOME/rimworld-reference/1.7.9833}"
ce_reference="${RWSIM_CE_REFERENCE:-$HOME/rimworld-reference/combat-extended-1.6}"

# The C++ tests load data/packs/vanilla.json, so the pack is generated (or
# confirmed fresh) first; the generator fails when data/manifest.json disagrees
# with the result (docs/data-pack.md). The Combat Extended overlay is made from
# the vanilla pack the same way and compared with its own manifest.
(cd "$root" && python3 -m tools.defs.build_pack --reference "$reference")
(cd "$root" && python3 -m tools.defs.ce_pack --reference "$reference" --ce-reference "$ce_reference")

cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE="${RWSIM_BUILD_TYPE:-RelWithDebInfo}" >/dev/null
cmake --build "$build" -j "$jobs"
if [ $# -gt 0 ]; then
  ctest --test-dir "$build" --output-on-failure -j "$jobs" -R "$1"
else
  ctest --test-dir "$build" --output-on-failure -j "$jobs"
fi

if find "$root/tools" -name 'test_*.py' -print -quit 2>/dev/null | grep -q .; then
  (cd "$root" && python3 -m unittest discover -s tools -t . -p 'test_*.py' -q)
fi
# The Python package over librwsim_c, which the build above made.
(cd "$root" && RWSIM_BUILD_DIR="$build" python3 -m unittest discover -s python -t python -p 'test_*.py' -q)
echo "check.sh: all checks passed"
