#!/usr/bin/env bash
# Builds Stonekeep Recompiled on Linux x86_64 incrementally (clang, CMake + Ninja): the Linux counterpart of tools/build.ps1.
# The recompiled C (src/recomp/gen) comes from the user's own SK.EXE; no game data is ever copied into the build.
#
#   tools/build.sh                      build build/cmake/linux/stonekeep (RelWithDebInfo)
#   tools/build.sh --release            build build/cmake/linux-release/stonekeep (what the AppImage ships)
#   tools/build.sh --game DIR           folder holding SK.EXE (default: $STONEKEEP_GAME) when the C must be generated
#   tools/build.sh --skip-lift          reuse src/recomp/gen as it is (SK.EXE is not needed)
#   tools/build.sh --force-lift         generate src/recomp/gen again even when it exists
#   tools/build.sh --clean              delete only this configuration's CMake folder first
#   tools/build.sh --jobs N             parallel compile jobs (default: at most 4)
#   tools/build.sh --run [args...]      start the program after building (manual use only)
#
# The program runs from its build folder: soundfonts/ and licenses/ are put beside it, and the game, user and logs
# folders stay at the repository root (src/core/paths.cpp). Missing tools are listed; packaging/linux/ci-deps.sh
# prepares a separate Ubuntu 20.04 machine; UbuntuBuild is provisioned once for all projects (docs/LINUX.md).
set -euo pipefail
[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project stonekeep --config dev -- bash "$0" "$@"
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
config=RelWithDebInfo
clean=0 skip_lift=0 force_lift=0 run=0
jobs=${STONEKEEP_JOBS:-}
game=${STONEKEEP_GAME:-}
run_args=()
while (($#)); do
    case $1 in
        --release) config=Release ;;
        --game) game=${2:?--game needs a folder}; shift ;;
        --skip-lift) skip_lift=1 ;;
        --force-lift) force_lift=1 ;;
        --clean) clean=1 ;;
        --jobs) jobs=${2:?--jobs needs a number}; shift ;;
        --run) run=1; shift; run_args=("$@"); break ;;
        -h|--help) sed -n '2,17p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

step() { printf '\n==> %s\n' "$*"; }
die() { echo "ERROR: $*" >&2; exit 1; }
. "$root/tools/_linux_env.sh"

[[ $(uname -s) == Linux && $(uname -m) == x86_64 ]] || die 'tools/build.sh builds on Linux x86_64 (Windows: tools\build.ps1).'
if [[ -z $jobs ]]; then
    jobs=$(nproc)
    ((jobs > 4)) && jobs=4
fi
[[ $jobs =~ ^[1-9][0-9]*$ ]] || die "--jobs needs a positive number, not '$jobs'"
build_dir=$root/build/cmake/linux
[[ $config == Release ]] && build_dir=$root/build/cmake/linux-release
gen_dir=$root/src/recomp/gen

cc=${CC:-clang} cxx=${CXX:-clang++}
missing=()
for tool in "$cc" "$cxx" cmake ninja pkg-config glslangValidator sha256sum; do
    command -v "$tool" >/dev/null || missing+=("$tool")
done
if command -v pkg-config >/dev/null; then
    for module in sdl3 openssl vulkan; do
        pkg-config --exists "$module" || missing+=("pkg-config:$module")
    done
fi
if ((${#missing[@]})); then
    echo "Missing: ${missing[*]}" >&2
    echo 'UbuntuBuild is provisioned once for all projects (ub-doctor checks it); packaging/linux/ci-deps.sh prepares a separate Ubuntu 20.04 machine (docs/LINUX.md).' >&2
    exit 1
fi
step "Toolchain: $($cc --version | head -1), $config, $jobs job(s)"

lift_hashes() { # code_sha256 of each supported release, or its exe_sha256 when it plays its own executable
    awk -F' *= *' 'function out() { if (exe != "" && sup != "0") print tolower(code != "" ? code : exe); exe = code = sup = "" }
                   /^\[/ { out(); next } $1 == "exe_sha256" { exe = $2 } $1 == "code_sha256" { code = $2 } $1 == "supported" { sup = $2 }
                   END { out() }' "$root/config/game_versions.ini" | tr -d '\r' | sort -u
}

find_sk_exe() { # folder: the shallowest SK.EXE or PATCH/SK_V12.EXE the lift accepts, else the first one found
    local file first= known
    known=$(lift_hashes)
    while IFS= read -r file; do
        : "${first:=$file}"
        if grep -qx "$(sha256sum -- "$file" | cut -d' ' -f1)" <<<"$known"; then
            printf '%s\n' "$file"
            return
        fi
    done < <(find "$1" -maxdepth 6 -type f \( -iname 'sk.exe' -o -ipath '*/patch/sk_v12.exe' \) -printf '%d\t%p\n' 2>/dev/null |
             sort -n | cut -f2-)
    printf '%s\n' "$first"
}

if ((skip_lift)); then
    [[ -f $gen_dir/recomp_dispatch.c ]] || die "--skip-lift needs an existing $gen_dir (run once with --game)"
    step 'Generated recompilation: reused (--skip-lift)'
elif ((force_lift)) || [[ ! -f $gen_dir/recomp_dispatch.c ]]; then
    [[ -n $game ]] || die 'The recompilation must be generated: pass --game <folder with SK.EXE> or set STONEKEEP_GAME.'
    exe=$(find_sk_exe "$game")
    [[ -n $exe ]] || die "No SK.EXE or PATCH/SK_V12.EXE under $game"
    sha=$(sha256sum -- "$exe" | cut -d' ' -f1)
    lift_hashes | grep -qx "$sha" ||
        die "$exe ($sha) is not the official 1.2 executable the recompilation is lifted from (SK.EXE of GOG.com English, or PATCH/SK_V12.EXE; config/game_versions.ini code_sha256)"
    command -v "$sk_python" >/dev/null || die "Missing $sk_python"
    "$sk_python" -c 'import capstone, pefile' 2>/dev/null ||
        die "$sk_python lacks capstone or pefile (UbuntuBuild has them from its provisioning; another machine: packaging/linux/test-deps.sh; tools/requirements.txt)"
    step "Generating the recompilation from $exe"
    PYTHONUNBUFFERED=1 PYTHONIOENCODING=utf-8 "$sk_python" "$root/tools/run_lift.py" --exe "$exe"
    [[ -f $gen_dir/recomp_dispatch.c ]] || die 'run_lift.py did not produce recomp_dispatch.c'
else
    step 'Generated recompilation: present (--force-lift generates it again)'
fi

if ((clean)); then
    step "Cleaning $build_dir"
    [[ $build_dir == "$root"/build/cmake/linux* ]] || die "refusing to remove $build_dir"
    rm -rf -- "$build_dir"
fi
if ! grep -qs "CMAKE_BUILD_TYPE:STRING=$config" "$build_dir/CMakeCache.txt" ||
   ! grep -qs 'STONEKEEP_BUILD_GAME:BOOL=ON' "$build_dir/CMakeCache.txt" || [[ ! -f $build_dir/build.ninja ]]; then
    step 'Configuring'
    cmake -S "$root" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=$config -DCMAKE_C_COMPILER="$cc" \
          -DCMAKE_CXX_COMPILER="$cxx" -DSTONEKEEP_BUILD_GAME=ON -DSTONEKEEP_BUILD_TESTS=OFF
fi

step 'Building stonekeep'
cmake --build "$build_dir" --target stonekeep --parallel "$jobs"
program=$build_dir/stonekeep
[[ -x $program ]] || die "Missing $program"

step 'Placing the SoundFont and the licences beside it'
"$root/tools/fetch-soundfont.sh"
install -d "$build_dir/soundfonts" "$build_dir/licenses"
install -m644 "$root/third_party/soundfont/GeneralUser-GS.sf2" "$build_dir/soundfonts/GeneralUser-GS.sf2"
install -m644 "$root/third_party/soundfont/LICENSE-GeneralUser-GS.txt" "$build_dir/licenses/GeneralUser-GS-License.txt"
install -m644 "$root"/packaging/licenses/*.txt "$build_dir/licenses/"

printf '\nBuilt %s\n' "$program"
((run)) || exit 0
exec "$program" "${run_args[@]}"
