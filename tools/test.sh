#!/usr/bin/env bash
# The headless tests on Linux, the counterpart of tools/test.ps1. It never opens a window, plays a sound or starts the game, and it
# builds only test targets (CMake preset linux-clang-tests, build/cmake/linux-tests). Every group reads synthetic data made by the
# tests themselves: no original game file, installer, save or personal folder is needed or looked for. The one exception is a
# focus that names real-data groups (ally-health, save-crash, persistence, german-text, french, npc-animation, journal): they read the original game of game/prepared (read only, never started; save_load_flow also copies the saves of user/saves), run
# only when that focus or the group is asked for, and are never part of the default focus or --full, except the French release
# groups, which those also run when the release is available (SKIPPED otherwise). A real-data group whose files
# or Python packages are missing is BLOCKED, never a pass, and the run ends INCOMPLETE (exit code 2). The groups are in
# tools/test_groups.json, the same list tools/test.ps1 runs on Windows.
#
#   bash tools/test.sh                      the current focus (the importer and its test infrastructure) and the quick shared checks
#   bash tools/test.sh --full               every self-contained group, the lanes side by side
#   bash tools/test.sh --full-sequential    the same groups one after another, for diagnosing a failure
#   bash tools/test.sh --list               the groups of the selection, without building or running anything
#   bash tools/test.sh --focus NAME         importer, navigation, inventory, localization, bug-report, save-editor, noclip, updater, platform,
#                                           renderer, music, test-infra,
#                                           journal (the journal of SK-22U4S5 and the DOS file seeks; real data, read only),
#                                           ally-health (Infinite Ally Health against the original executable; real data, read only),
#                                           save-crash (saving and loading: the crash of issue 4, whole saves, whole save and load cycles, failed writes; real data, read only),
#                                           persistence (settings and saves kept between sessions, whole save and load cycles, failed writes, the Bug Report storage lines; real data, read only),
#                                           edition-diagnostics (the diagnostics of an unknown edition; synthetic media only),
#                                           npc-animation (which way creatures look while they walk, issue 5; real data, read only),
#                                           german-text (the German text of issue 1; STONEKEEP_EDITIONS names the folder that holds
#                                           the original German release; real data, read only),
#                                           french (the French edition, imported from its CD and played headless; STONEKEEP_EDITIONS
#                                           names the CD or a folder with the French release; real data, read only)
#   bash tools/test.sh --releases DIR       the folder of an original release (sets STONEKEEP_EDITIONS), with any selection
#   bash tools/test.sh --groups a,b         exactly these groups
#   bash tools/test.sh --platform | --localization | --navigation | --bug-report | --save-editor | --noclip | --updater
#                                           the focus of that name (the earlier spelling of --focus)
#   bash tools/test.sh --updater-ui         OPENS the launcher on a throwaway copy of the release AppImage with a fictitious update
#                                           served on 127.0.0.1 (manual; --scenario NAME, --appimage FILE; see updater-ui-linux.sh)
#   bash tools/test.sh --scene-parity       the graphics tests, keeping their pixels to compare with those of
#                                           tools/test.ps1 -SceneParity (build/logs/test/scene)
#   bash tools/test.sh --editions DIR       real-media validation, only when asked: imports every installation found under DIR
#                                           (read only) into a temporary folder, validates and hashes it, and runs the real-data
#                                           checks on each import (tools/edition_matrix.py)
#   bash tools/test.sh --editions DIR --editions-only TEXT
#                                           only the sources whose id holds TEXT; repeatable
#   bash tools/test.sh --research-game DIR  real-data checks, only when asked, once on this prepared edition folder; with
#                                           --scene-captures DIR and --audio-blocks FILE when given
#   bash tools/test.sh --jobs N             parallel compile jobs (default: at most 4; STONEKEEP_JOBS sets the default)
#   bash tools/test.sh --verbose            every build and test line in the terminal; without it the terminal shows one progress
#                                           area and a report, and the complete output is under build/logs/validation
#                                           (latest/summary.txt, latest/validation.log)
#
# With packaging/linux/test-deps.sh run once, its Lavapipe, Node.js and Python are used and the graphics tests fail instead of
# running compile-only.
set -euo pipefail
[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project stonekeep --config test -- bash "$0" "$@"
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
original_args=("$@")
verbose=0
mode=focus
focus=
groups_arg=
editions_root=
releases=
research_game=
scene_captures=
audio_blocks=
scenario=success
appimage=
editions_only=()
list_only=0
jobs=${STONEKEEP_JOBS:-}
while (($#)); do
    case $1 in
        --full) mode=full ;;
        --full-sequential) mode=full-sequential ;;
        --list) list_only=1 ;;
        --focus) focus=${2:?--focus needs a name}; shift ;;
        --groups) mode=groups; groups_arg=${2:?--groups needs a comma-separated list}; shift ;;
        --platform) focus=platform ;;
        --localization) focus=localization ;;
        --navigation) focus=navigation ;;
        --bug-report) focus=bug-report ;;
        --save-editor) focus=save-editor ;;
        --noclip) focus=noclip ;;
        --updater) focus=updater ;;
        --updater-ui) mode=updater_ui ;;
        --scenario) scenario=${2:?--scenario needs a name}; shift ;;
        --appimage) appimage=${2:?--appimage needs a file}; shift ;;
        --scene-parity) mode=scene_parity ;;
        --releases) releases=${2:?--releases needs the folder of an original release}; shift ;;
        --editions) mode=research; editions_root=${2:?--editions needs the folder with the installations}; shift ;;
        --editions-only) editions_only+=(--only "${2:?--editions-only needs a text}"); shift ;;
        --research-game) mode=research; research_game=${2:?--research-game needs a prepared edition folder}; shift ;;
        --scene-captures) scene_captures=${2:?--scene-captures needs a folder}; shift ;;
        --audio-blocks) audio_blocks=${2:?--audio-blocks needs a file}; shift ;;
        --jobs) jobs=${2:?--jobs needs a number}; shift ;;
        --verbose) verbose=1 ;;
        -h|--help) sed -n '2,45p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
if [[ -z $jobs ]]; then
    jobs=$(nproc)
    ((jobs > 4)) && jobs=4
fi
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo "--jobs needs a positive number" >&2; exit 2; }

cd "$root"
if [[ -n $releases ]]; then
    [[ -d $releases ]] || { echo "--releases is not a folder: $releases" >&2; exit 2; }
    export STONEKEEP_EDITIONS=$releases
fi
. "$root/tools/_linux_env.sh"
python=$sk_python
groups_py=("$python" -I "$root/tools/test_groups.py")
if ((list_only)); then
    selection=(--platform linux)
    if [[ $mode == groups ]]; then selection+=(--names "$groups_arg")
    elif [[ $mode == focus ]]; then
        : "${focus:=$("${groups_py[@]}" default-focus)}"
        selection+=(--focus "$focus")
    fi
    printf 'Mode: %s\n' "${focus:-$mode}"
    "${groups_py[@]}" groups "${selection[@]}" | while IFS='|' read -r name kind lane _ _ _ _ _ _ _ _ _ _ _ title; do
        printf '%-28s %-8s lane %-4s %s\n' "$name" "$kind" "$lane" "$title"
    done
    exit 0
fi

# Each source of a full matrix rereads gigabytes of originals; from a Windows drive through WSL that takes hours.
editions_limit=18000 step_limit=3600
[[ -z $editions_root ]] || step_limit=$((editions_limit + 1800))

# Run by hand, the script runs itself as one captured step and shows progress and a report; --verbose, CI and a run started by
# another validation keep the plain output. The updater page is the one mode that is meant to be looked at.
if [[ -z ${STONEKEEP_VALIDATION_CHILD:-} && -z ${CI:-} && $mode != updater_ui ]]; then
    # shellcheck source=_validation.sh
    . "$root/tools/_validation.sh"
    validation_verbose=$verbose
    child_args=()
    for argument in ${original_args[@]+"${original_args[@]}"}; do
        [[ $argument == --verbose ]] || child_args+=("$argument")
    done
    trap validation_abort EXIT
    trap 'exit 130' INT TERM HUP
    validation_start 'Tests' "test.sh${original_args[*]:+ ${original_args[*]}}" 1
    validation_step LINUX 'Tests' "$step_limit" tests.log bash "$root/tools/test.sh" ${child_args[@]+"${child_args[@]}"}
    code=0
    validation_finish || code=$?
    exit "$code"
fi

log_dir=$root/build/logs/test
mkdir -p "$log_dir"
index=$(date +%Y%m%d_%H%M%S)

build_dir=$root/build/cmake/linux-tests
history=$root/build/test-history/timings.json
icd=$sk_deps/mesa/share/vulkan/icd.d/lvp_icd.x86_64.json
if [[ -f $icd ]]; then
    # llvmpipe's float sampling path; the 8-bit one rounds differently from any hardware.
    export VK_ICD_FILENAMES=$icd STONEKEEP_REQUIRE_GPU=1 GALLIVM_PERF=no_aos_sampling,nobrilinear,no_rho_approx
fi
step() { printf '\n==> %s\n' "$*"; }
die() { echo "ERROR: $*" >&2; exit 1; }
fmt_time() { # seconds
    local s=$1
    if ((s >= 3600)); then printf '%dh %02dm %02ds' $((s / 3600)) $((s % 3600 / 60)) $((s % 60))
    elif ((s >= 60)); then printf '%dm %02ds' $((s / 60)) $((s % 60))
    else printf '%ds' "$s"; fi
}

configure() {
    if [[ -f $build_dir/build.ninja ]] && grep -qs 'STONEKEEP_BUILD_TESTS:BOOL=ON' "$build_dir/CMakeCache.txt"; then
        echo 'CMake configuration reused'
    else
        cmake --preset linux-clang-tests
    fi
}
build() { # targets...
    configure
    if (($#)); then
        cmake --build "$build_dir" --parallel "$jobs" --target "$@"
    else
        cmake --build --preset linux-clang-tests --parallel "$jobs"
    fi
}
finish() {
    printf '\n%s passed.\n' "$1"
}

# The Python of the checks needs the packages tools/requirements.txt names.
require_python_packages() {
    "$python" -I -c 'import capstone, pefile' 2>/dev/null ||
        die "$python lacks capstone or pefile. Install the development dependencies once: python3 -m pip install -r tools/requirements.txt (UbuntuBuild gets them from its provisioning, ubuntu-build provision-focal.sh --test-deps stonekeep; another Ubuntu 20.04 machine: packaging/linux/test-deps.sh)"
}

research_python=${STONEKEEP_RESEARCH_PYTHON:-}
if [[ -z $research_python && -x $root/build/research-venv/bin/python ]]; then research_python=$root/build/research-venv/bin/python; fi

case $mode in
    updater_ui)
        step 'Updater UI (manual)'
        : "${appimage:=$root/dist/Stonekeep-Recompiled-v$(tr -d '[:space:]' < "$root/VERSION")-x86_64.AppImage}"
        [[ -f $appimage ]] || die "No AppImage at $appimage: package one first or pass --appimage"
        build stonekeep_updater_ui
        bash "$root/tools/updater-ui-linux.sh" "$build_dir/stonekeep_updater_ui" "$appimage" "$scenario"
        exit 0 ;;
    scene_parity)
        step 'Renderer pixels'
        build stonekeep_gfx_tests stonekeep_video_pass_tests
        mkdir -p "$log_dir/scene/linux"
        STONEKEEP_SCENE_DUMP=$log_dir/scene/linux ctest --test-dir "$build_dir" --output-on-failure --no-tests=error --parallel 1 --timeout 120 -R '^(gfx_scene|video_pass)$'
        if [[ -f $log_dir/scene/windows/scene.list ]]; then
            timeout 600 "$python" -B "$root/tools/scene_parity.py" "$log_dir/scene/windows" "$log_dir/scene/linux" \
                --out "$log_dir/scene_parity.json"
        else
            echo 'No Windows pixels to compare: run tools/test.ps1 -SceneParity first'
        fi
        finish 'Renderer pixel tests'
        exit 0 ;;
    research)
        step 'Real-data validation (only because it was asked for)'
        mapfile -t research_targets < <("$python" -I - "$root/tools/test_groups.json" <<'PY'
import json, sys
research = json.load(open(sys.argv[1], encoding="utf-8"))["research"]
seen = ["stonekeep_validate"]
for check in research["checks"] + research["capture_checks"]:
    for target in check.get("targets", ()):
        if target not in seen:
            seen.append(target)
print("\n".join(seen))
PY
)
        build "${research_targets[@]}"
        args=(--validate "$build_dir/stonekeep_validate" --checks-from "$root/tools/test_groups.json" --build-dir "$build_dir"
              --python "$python" --platform linux)
        [[ -z $research_python ]] || args+=(--research-python "$research_python")
        [[ -z $scene_captures ]] || args+=(--scene-captures "$scene_captures")
        [[ -z $audio_blocks ]] || args+=(--audio-blocks "$audio_blocks")
        args+=(--jobs "$jobs")
        if [[ -n $editions_root ]]; then
            [[ -d $editions_root ]] || die "--editions is not a folder: $editions_root"
            work=$(mktemp -d "${TMPDIR:-/tmp}/stonekeep-editions.XXXXXX")
            name=editions_linux
            ((!${#editions_only[@]})) || { args+=("${editions_only[@]}"); name=editions_linux_partial; }
            args+=(--editions-root "$editions_root" --work "$work" --out "$log_dir/${name}_$index.json")
        else
            [[ -d $research_game ]] || die "--research-game is not a folder: $research_game"
            args+=(--game "$research_game" --out "$log_dir/research_linux_$index.json")
        fi
        rc=0
        timeout "$editions_limit" "$python" -B "$root/tools/edition_matrix.py" "${args[@]}" || rc=$?
        ((rc != 124)) || echo "The real-data validation did not end within $editions_limit s" >&2
        [[ -z ${work:-} ]] || rmdir "$work" 2>/dev/null || true
        ((rc == 0)) || die 'Real-data validation failed'
        finish 'Real-data validation'
        exit 0 ;;
esac

# ---- the self-contained groups

if [[ $mode == focus && -z $focus ]]; then
    focus=$("$python" -I -c 'import json,sys;print(json.load(open(sys.argv[1],encoding="utf-8"))["default_focus"])' "$root/tools/test_groups.json")
fi
selection=(--platform linux)
case $mode in
    groups) selection+=(--names "$groups_arg"); mode_name=groups ;;
    focus) selection+=(--focus "$focus"); mode_name=$focus ;;
    *) mode_name=$mode ;;
esac
parallel=0
[[ $mode == full ]] && parallel=1

g_name=() g_kind=() g_lane=() g_timing=() g_nominal=() g_tests=() g_targets=() g_modules=() g_dir=() g_command=() g_title=()
g_real=() g_essential=() g_interp=() g_optional=()
while IFS='|' read -r name kind lane timing nominal tests targets modules dir command real essential interp optional title; do
    g_name+=("$name") g_kind+=("$kind") g_lane+=("$lane") g_timing+=("$timing") g_nominal+=("$nominal") g_tests+=("$tests")
    g_targets+=("$targets") g_modules+=("$modules") g_dir+=("$dir") g_command+=("$command") g_title+=("$title")
    g_real+=("$real") g_essential+=("$essential") g_interp+=("$interp") g_optional+=("$optional")
done < <("${groups_py[@]}" groups "${selection[@]}")
total=${#g_name[@]}
((total > 0)) || die 'no group selected'

needs_python=0
for ((i = 0; i < total; i++)); do
    [[ ${g_real[i]} == 1 ]] && continue
    [[ ${g_kind[i]} == python || ${g_kind[i]} == command ]] && needs_python=1
done
((needs_python)) && require_python_packages

mapfile -t scrub_names < <("${groups_py[@]}" data-environment)
scrub=(env)
scrub_real=(env)
present=()
for name in "${scrub_names[@]}"; do
    scrub+=(-u "$name")
    [[ $name == STONEKEEP_CODE_EXE || $name == STONEKEEP_EDITIONS ]] || scrub_real+=(-u "$name")
    [[ -z ${!name:-} ]] || present+=("$name")
done
((${#present[@]} == 0)) || printf 'Ignored by the self-contained groups: %s\n' "${present[*]}"

# The real-data groups: why each cannot run here is decided before the build, so a missing generated recompilation or Python
# package blocks the group instead of breaking the build of the others.
unicorn_python=
for candidate in "$research_python" "$python"; do
    [[ -n $candidate && -x $candidate ]] || continue
    if "$candidate" -I -c 'import unicorn, capstone' 2>/dev/null; then unicorn_python=$candidate; break; fi
done
real_names=
for ((i = 0; i < total; i++)); do [[ ${g_real[i]} == 1 ]] && real_names+=${real_names:+,}${g_name[i]}; done
[[ -z $real_names ]] || "$python" -B "$root/tools/test_groups.py" lift --names "$real_names"
declare -A unmet=()
unmet_names=
for ((i = 0; i < total; i++)); do
    [[ ${g_real[i]} == 1 ]] || continue
    interpreter=$python
    [[ ${g_interp[i]} == unicorn ]] && interpreter=$unicorn_python
    if [[ -z $interpreter ]]; then
        unmet[${g_name[i]}]='no Python with unicorn and capstone was found (packaging/linux/test-deps.sh installs them)'
    else
        while IFS='|' read -r need_name need_reason; do
            [[ -z $need_name ]] || unmet[$need_name]=$need_reason
        done < <("$interpreter" -I "$root/tools/test_groups.py" needs --names "${g_name[i]}")
    fi
    [[ -z ${unmet[${g_name[i]}]:-} ]] || unmet_names+=${unmet_names:+,}${g_name[i]}
done

if [[ $mode == full || $mode == full-sequential ]]; then
    step "Building all test targets, $jobs jobs"
    build
    # The preset leaves out what only real-data groups need.
    runnable=
    for ((i = 0; i < total; i++)); do
        [[ ${g_real[i]} == 1 && -z ${unmet[${g_name[i]}]:-} ]] && runnable+=${runnable:+,}${g_name[i]}
    done
    mapfile -t targets < <([[ -z $runnable ]] || "${groups_py[@]}" targets --platform linux --names "$runnable")
    ((${#targets[@]} == 0)) || build "${targets[@]}"
else
    mapfile -t targets < <("${groups_py[@]}" targets "${selection[@]}" --exclude "$unmet_names")
    if ((${#targets[@]})); then
        step "Building ${#targets[@]} test targets, $jobs jobs"
        build "${targets[@]}"
    fi
fi
build_seconds=$SECONDS

work=$(mktemp -d "${TMPDIR:-/tmp}/stonekeep-test.XXXXXX")
trap 'cleanup_work' EXIT
cleanup_work() {
    case $work in
        "${TMPDIR:-/tmp}"/stonekeep-test.??????) [[ -d $work && -f $work/.stonekeep-test ]] && rm -rf -- "$work" ;;
    esac
}
: > "$work/.stonekeep-test"

names_csv=$(IFS=,; echo "${g_name[*]}")
declare -A est
while IFS='|' read -r name seconds known previous; do est[$name]=${seconds%.*}; done \
    < <("${groups_py[@]}" estimates --history "$history" --platform linux --mode "$mode_name" --names "$names_csv")

run_group() { # index: runs one group, leaving its log and name.res in $work
    local i=$1 name=${g_name[$1]} kind=${g_kind[$1]} limit rc=0 begin=$SECONDS dir=$root checks skip=
    local -a cmd=() words=()
    limit=$((g_nominal[i] * 6))
    ((limit >= 300)) || limit=300
    if [[ -n ${unmet[$name]:-} ]]; then
        if [[ ${g_optional[i]} == 1 ]]; then
            printf 'SKIPPED|0||not available here: %s\n' "${unmet[$name]}" > "$work/$name.res"
        else
            printf 'BLOCKED|0||essential group did not run: %s\n' "${unmet[$name]}" > "$work/$name.res"
        fi
        return
    fi
    case $kind in
        ctest) cmd=(ctest --test-dir "$build_dir" --output-on-failure --no-tests=error --timeout 120 --parallel 1 -R "^(${g_tests[i]//,/|})\$") ;;
        python)
            IFS=, read -ra words <<<"${g_modules[i]}"
            interpreter=$python
            [[ ${g_interp[i]} == unicorn ]] && interpreter=$unicorn_python
            cmd=("$interpreter" -B "$root/tools/test_groups.py" run-python)
            [[ ${g_essential[i]} == 1 ]] && cmd+=(--require-all)
            cmd+=("${words[@]}") ;;
        command)
            read -ra words <<<"${g_command[i]}"
            for word in "${words[@]}"; do [[ $word == '{python}' ]] && cmd+=("$python") || cmd+=("$word"); done ;;
        script) cmd=(bash "$root/${g_command[i]}") ;;
        node)
            if command -v node >/dev/null; then cmd=(node --test 'test/*.test.js'); dir=$root/${g_dir[i]}
            else skip='Node.js is not installed (a documented development dependency)'; fi ;;
        git) cmd=(git -C "$root" -c core.autocrlf=input diff --check) ;;
    esac
    if [[ -n $skip ]]; then
        printf 'SKIPPED|0||%s\n' "$skip" > "$work/$name.res"
        return
    fi
    local -a scrubbing=("${scrub[@]}")
    [[ ${g_real[i]} == 1 ]] && scrubbing=("${scrub_real[@]}")
    (cd "$dir" && exec timeout -k 10 "$limit" "${scrubbing[@]}" "${cmd[@]}") > "$work/$name.log" 2>&1 || rc=$?
    ((rc != 124)) || printf 'TIMEOUT: %s gave no result within %d s (last line: %s); the process was stopped\n' \
        "$name" "$limit" "$(tail -n 1 "$work/$name.log")" >> "$work/$name.log"
    checks=$(grep -aoE 'out of [0-9]+|^Ran [0-9]+ test|[0-9]+ checks' "$work/$name.log" | tail -n 1 | grep -oE '[0-9]+' || true)
    printf '%s|%d|%s|\n' "$([[ $rc == 0 ]] && echo PASS || echo FAIL)" $((SECONDS - begin)) "$checks" > "$work/$name.res"
    echo "$rc" > "$work/$name.rc"
}

reported=() done_count=0 failed=() skipped=() blocked=()
# A finished group, the way tools/test.ps1 prints it, then the LINUX-STEP line that a validation run or the Windows runner reads.
report_new() {
    local i name status secs checks reason now eta lane line pct finish_at ms
    for ((i = 0; i < total; i++)); do
        name=${g_name[i]}
        [[ -z ${reported[i]:-} && -f $work/$name.res ]] || continue
        reported[i]=1
        done_count=$((done_count + 1))
        IFS='|' read -r status secs checks reason < "$work/$name.res"
        local -A lane_left=()
        for ((j = 0; j < total; j++)); do
            [[ -z ${reported[j]:-} ]] || continue
            lane=${g_lane[j]}
            ((parallel)) || lane=main
            ((parallel && g_timing[j] == 1)) && lane=timing
            lane_left[$lane]=$(( ${lane_left[$lane]:-0} + ${est[${g_name[j]}]:-${g_nominal[j]}} ))
        done
        eta=0
        for lane in "${!lane_left[@]}"; do
            [[ $lane == timing ]] && continue
            if ((lane_left[$lane] > eta)); then eta=${lane_left[$lane]}; fi
        done
        eta=$((eta + ${lane_left[timing]:-0}))
        now=$((SECONDS - build_seconds))
        pct=$((done_count * 100 / total))
        finish_at=$(date -d "+$eta seconds" +%H:%M 2>/dev/null || true)
        line=$(printf '[%d/%d] %d%% | %s | Group %s | Total %s | ETA %s%s' "$done_count" "$total" "$pct" "$name" "$(fmt_time "${secs:-0}")" \
            "$(fmt_time "$now")" "$(fmt_time "$eta")" "${finish_at:+ | Finish $finish_at}")
        ms=$(( ${secs:-0} * 1000 ))
        printf '%s\n==> Running the %s\n' "$line" "${g_title[i]}"
        case $status in
            PASS)
                printf '    PASS%s\n' "${checks:+  ($checks tests)}"
                printf 'LINUX-STEP|%s|ms=%s\n' "$name" "$ms" ;;
            SKIPPED)
                skipped+=("$name ($reason)")
                printf '%s: SKIPPED (%s)\n' "$name" "$reason" ;;
            BLOCKED)
                blocked+=("$name ($reason)")
                printf '    BLOCKED: %s\n' "$reason" ;;
            *)
                failed+=("$name")
                cat "$work/$name.log"
                printf '    FAIL: %s (exit code %s)\n' "$name" "$(cat "$work/$name.rc")"
                printf 'LINUX-STEP|%s|FAIL|exit=%s|ms=%s\n' "$name" "$(cat "$work/$name.rc")" "$ms" ;;
        esac
    done
}

step "Running $total groups: $mode_name$( ((parallel)) && echo ' (lanes side by side)' || { [[ $mode == full-sequential ]] && echo ' (one after another)'; } )"
lane_pids=()
if ((parallel)); then
    lanes=()
    for ((i = 0; i < total; i++)); do
        [[ ${g_lane[i]} != main && ${g_timing[i]} == 0 ]] && [[ " ${lanes[*]} " != *" ${g_lane[i]} "* ]] && lanes+=("${g_lane[i]}")
    done
    for lane in "${lanes[@]}"; do
        ( for ((i = 0; i < total; i++)); do
              [[ ${g_lane[i]} == "$lane" && ${g_timing[i]} == 0 ]] && run_group "$i"
          done ) &
        lane_pids+=($!)
    done
    ((${#lanes[@]})) && echo "In the background, ${#lanes[@]} lanes: ${lanes[*]}"
    for ((i = 0; i < total; i++)); do
        [[ ${g_lane[i]} == main && ${g_timing[i]} == 0 ]] || continue
        run_group "$i"; report_new
    done
    for pid in "${lane_pids[@]}"; do
        while kill -0 "$pid" 2>/dev/null; do sleep 0.5; report_new; done
        wait "$pid" || true
    done
    report_new
    for ((i = 0; i < total; i++)); do
        [[ ${g_timing[i]} == 1 ]] || continue
        run_group "$i"; report_new
    done
else
    for ((i = 0; i < total; i++)); do run_group "$i"; report_new; done
fi
report_new

# ---- the report

elapsed=$((SECONDS - build_seconds))
printf '\nTest timing\n'
: > "$work/results.tsv"
for ((i = 0; i < total; i++)); do
    name=${g_name[i]}
    IFS='|' read -r status secs checks _ < "$work/$name.res" || status=INCOMPLETE
    printf '%-28s %-8s %8s%s\n' "$name" "$status" "$(fmt_time "${secs:-0}")" "${checks:+  $checks tests}"
    printf '%s|%s|%s|%s\n' "$name" "$status" "${secs:-}" "${checks:-}" >> "$work/results.tsv"
done
printf '\nTotal execution time: %s (before the first group: configure and incremental build %s)\n' "$(fmt_time "$elapsed")" "$(fmt_time "$build_seconds")"
printf 'Groups: %d PASS, %d FAIL, %d SKIPPED, %d BLOCKED\n' $((total - ${#failed[@]} - ${#skipped[@]} - ${#blocked[@]})) "${#failed[@]}" "${#skipped[@]}" "${#blocked[@]}"
printf '\nSlowest groups\n'
sort -t'|' -k3,3nr "$work/results.tsv" | head -n 10 | while IFS='|' read -r name status secs _; do
    if [[ $status == PASS ]]; then printf '  %-28s %8s\n' "$name" "$(fmt_time "${secs:-0}")"; fi
done
complete=0
((${#failed[@]} == 0)) && complete=1
"${groups_py[@]}" record-run --history "$history" --platform linux --mode "$mode_name" --results "$work/results.tsv" \
    --total "$elapsed" --complete "$complete" || echo 'Timing history: not saved'
if ((${#failed[@]})); then
    mkdir -p "$root/build/test-history/failures"
    for name in "${failed[@]}"; do cp -f -- "$work/$name.log" "$root/build/test-history/failures/$name.log"; done
fi
for entry in "${skipped[@]}"; do
    printf 'SKIPPED: %s; a skipped group did not run and is not counted as PASS\n' "$entry"
done
for entry in "${blocked[@]}"; do
    printf 'BLOCKED: %s; the group did not run and is not counted as PASS\n' "$entry"
done
if ((${#failed[@]})); then
    printf '\nLINUX-GATE|FAIL|%d test group(s) failed; the others ran to their end:\n' "${#failed[@]}" >&2
    printf '  %s\n' "${failed[@]}" >&2
    die "FAILED: ${failed[*]}"
fi
if ((${#blocked[@]})); then
    printf '\nINCOMPLETE: essential checks did not run (%s); every group that ran passed, but the feature is NOT validated.\n' "${blocked[*]}" >&2
    exit 2
fi
real_ran=()
for ((i = 0; i < total; i++)); do [[ ${g_real[i]} == 1 ]] && real_ran+=("${g_name[i]}"); done
if ((${#real_ran[@]})); then
    finish "Tests ($mode_name; the real-data groups ${real_ran[*]} read the original executable, read only; the others read only synthetic data)"
    exit 0
fi
finish "Self-contained tests ($mode_name; only synthetic data was read; real-data checks: bash tools/test.sh --editions DIR or --research-game DIR)"
