#!/usr/bin/env bash
# Runs the headless checks on Linux: the counterpart of tools/test.ps1. It never opens a window, plays audio or builds
# the game; the test targets are built in build/cmake/linux-tests (CMake preset linux-clang-tests).
#
#   tools/test.sh                  Python checks, every CTest test of the preset, Worker tests (with node), git diff --check
#   tools/test.sh --platform       the Linux port's own checks (SDL keys, pad chord, session lock, folder picker, paths)
#   tools/test.sh --localization   localization checks
#   tools/test.sh --navigation     campaign GPS checks
#   tools/test.sh --bug-report     Bug Report checks and the Worker tests
#   tools/test.sh --save-editor    Save Editor checks
#   tools/test.sh --noclip         No Clip checks
#   tools/test.sh --updater        automatic updater checks (no network beyond loopback), launcher and text checks
#   tools/test.sh --updater-ui     OPENS the launcher on a throwaway copy of the release AppImage with a fictitious update
#                                  served on 127.0.0.1 (manual; --scenario NAME, --appimage FILE; see updater-ui-linux.sh)
#   tools/test.sh --scene-parity   the graphics tests, keeping their pixels and comparing them with those of
#                                  tools/test.ps1 -SceneParity (build/logs/test/scene)
#   tools/test.sh --editions DIR   imports every installation found under DIR (read only) into a temporary folder, validates
#                                  and hashes it, and runs the real-VOICES and objective checks on each (tools/edition_matrix.py)
#   tools/test.sh --jobs N         parallel compile jobs (default: at most 4)
#
# With packaging/linux/test-deps.sh run once, its Lavapipe, Node.js and research Python are used and the graphics
# tests fail instead of running compile-only.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
mode=all
editions_root=
scenario=success
appimage=
jobs=${STONEKEEP_JOBS:-}
while (($#)); do
    case $1 in
        --platform) mode=platform ;;
        --localization) mode=localization ;;
        --navigation) mode=navigation ;;
        --bug-report) mode=bug_report ;;
        --save-editor) mode=save_editor ;;
        --noclip) mode=noclip ;;
        --updater) mode=updater ;;
        --updater-ui) mode=updater_ui ;;
        --scenario) scenario=${2:?--scenario needs a name}; shift ;;
        --appimage) appimage=${2:?--appimage needs a file}; shift ;;
        --scene-parity) mode=scene_parity ;;
        --editions) mode=editions; editions_root=${2:?--editions needs the folder with the installations}; shift ;;
        --jobs) jobs=${2:?--jobs needs a number}; shift ;;
        -h|--help) sed -n '2,23p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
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
log_dir=$root/build/logs/test
mkdir -p "$log_dir"
index=1
while [[ -e $log_dir/$(printf 'test_linux_%03d.log' "$index") ]]; do index=$((index + 1)); done
log=$log_dir/$(printf 'test_linux_%03d.log' "$index")
exec > >(tee -a "$log") 2>&1

build_dir=$root/build/cmake/linux-tests

deps=${STONEKEEP_TEST_DEPS:-/opt/stonekeep-test}
if [[ -x $deps/node/bin/node ]]; then export PATH=$deps/node/bin:$PATH; fi
if [[ -z ${STONEKEEP_RESEARCH_PYTHON:-} && -x $deps/venv/bin/python ]]; then
    export STONEKEEP_RESEARCH_PYTHON=$deps/venv/bin/python
fi
python=${STONEKEEP_RESEARCH_PYTHON:-python3}
icd=$deps/mesa/share/vulkan/icd.d/lvp_icd.x86_64.json
if [[ -f $icd ]]; then
    # llvmpipe's float sampling path; the 8-bit one rounds differently from any hardware.
    export VK_ICD_FILENAMES=$icd STONEKEEP_REQUIRE_GPU=1 GALLIVM_PERF=no_aos_sampling,nobrilinear,no_rho_approx
fi
step() { printf '\n== %s ==\n' "$*"; }
die() { echo "ERROR: $*" >&2; exit 1; }

configure() {
    local research=()
    if [[ -n ${STONEKEEP_RESEARCH_PYTHON:-} ]]; then research=("-DSTONEKEEP_RESEARCH_PYTHON=$STONEKEEP_RESEARCH_PYTHON"); fi
    if [[ -f $build_dir/build.ninja ]] && grep -qs 'STONEKEEP_BUILD_TESTS:BOOL=ON' "$build_dir/CMakeCache.txt" &&
        { ((${#research[@]} == 0)) || grep -qsF "=$STONEKEEP_RESEARCH_PYTHON" "$build_dir/CMakeCache.txt"; }; then
        echo 'CMake configuration reused'
    else
        cmake --preset linux-clang-tests "${research[@]}"
    fi
}
build() { # targets...
    if (($#)); then
        cmake --build "$build_dir" --parallel "$jobs" --target "$@"
    else
        cmake --build --preset linux-clang-tests --parallel "$jobs"
    fi
}
ctest_run() { # regex
    ctest --test-dir "$build_dir" --output-on-failure --parallel 1 --timeout 120 -R "$1"
}
python_tests() { # pattern
    timeout 300 "$python" -B -m unittest discover -s "$root/tests" -p "$1" -v
}
worker_tests() {
    (cd "$root/server/stonekeep-bug-reports" && timeout 120 node --test 'test/*.test.js')
}
finish() {
    step 'git diff --check'
    git -C "$root" -c core.autocrlf=input diff --check
    printf '\n%s passed. Log: %s\n' "$1" "$log"
}

case $mode in
    platform)
        step 'Linux port'
        configure
        build stonekeep_platform_tests stonekeep_storage_tests stonekeep_launcher_tests stonekeep_gfx_tests \
              stonekeep_video_pass_tests stonekeep_crash_guard_tests stonekeep_codegen_tests
        ctest_run '^(platform|storage|launcher|gfx_scene|video_pass|crash_guard|codegen)$'
        python_tests 'test_linux_port.py'
        python_tests 'test_edition_matrix.py'
        finish 'Linux port tests' ;;
    editions)
        step 'Editions'
        configure
        shared='infinite_health|damage_multiplier|melee_flow|door_unlock|noclip|save_editor|launcher|bug_report|present|platform|navigation|navigation_overlay|waypoints'
        build stonekeep_validate stonekeep_speech_tests stonekeep_sos_tests stonekeep_l10n_tests \
              stonekeep_objective_tests stonekeep_nav_evidence stonekeep_infinite_health_tests \
              stonekeep_damage_multiplier_tests stonekeep_melee_flow_tests stonekeep_door_unlock_tests stonekeep_noclip_tests \
              stonekeep_save_editor_tests stonekeep_launcher_tests stonekeep_bug_report_tests stonekeep_present_tests \
              stonekeep_platform_tests stonekeep_navigation_tests stonekeep_waypoint_tests stonekeep_update_tests \
              stonekeep_core_tests stonekeep_discovery_tests stonekeep_retail_tests
        ctest_run '^(core|discovery|retail)$'
        work=$(mktemp -d "${TMPDIR:-/tmp}/stonekeep-editions.XXXXXX")
        research=()
        if [[ -n ${STONEKEEP_RESEARCH_PYTHON:-} ]]; then
            for suite in noclip:test_noclip localization:test_localization campaign:test_gates movies:test_movie_decoders \
                         cheats:test_unicorn; do
                research+=(--check "${suite%%:*}=$STONEKEEP_RESEARCH_PYTHON -B -m unittest tests.${suite#*:}")
            done
            research+=(--check "gps_party=$STONEKEEP_RESEARCH_PYTHON -B $root/tests/party_has_retail.py $build_dir/stonekeep_objective_tests")
        fi
        timeout 3600 python3 -B "$root/tools/edition_matrix.py" --validate "$build_dir/stonekeep_validate" \
            --editions-root "$editions_root" --work "$work" --out "$log_dir/editions_linux_$index.json" --platform linux \
            --check "speech=$build_dir/stonekeep_speech_tests" --check "sos_host=$build_dir/stonekeep_sos_tests" \
            --check "l10n=$build_dir/stonekeep_l10n_tests" \
            --check "updater=$build_dir/stonekeep_update_tests --imported-edition" \
            --check "objectives_retail=$python -B $root/tests/objectives_retail.py" \
            --check "gps_floors=python3 -B $root/tests/waypoint_floors.py $build_dir/stonekeep_nav_evidence" \
            --check "gps_progression=$python -B $root/tests/objectives_progression.py $build_dir/stonekeep_objective_tests $build_dir/stonekeep_nav_evidence" \
            --check "shared=ctest --test-dir $build_dir --output-on-failure --timeout 120 -R ^($shared)\$" "${research[@]}"
        rmdir "$work"
        finish 'Edition tests' ;;
    updater)
        step 'Updater'
        configure
        build stonekeep_update_tests stonekeep_update_network_tests stonekeep_download_tests stonekeep_launcher_tests stonekeep_l10n_tests stonekeep_updater_ui
        ctest_run '^(update|update_network|download|launcher|l10n)$'
        python_tests 'test_updater_ui.py'
        finish 'Updater tests' ;;
    updater_ui)
        step 'Updater UI (manual)'
        : "${appimage:=$root/dist/Stonekeep-Recompiled-v$(tr -d '[:space:]' < "$root/VERSION")-x86_64.AppImage}"
        [[ -f $appimage ]] || die "No AppImage at $appimage: package one first or pass --appimage"
        configure
        build stonekeep_updater_ui
        bash "$root/tools/updater-ui-linux.sh" "$build_dir/stonekeep_updater_ui" "$appimage" "$scenario" ;;
    scene_parity)
        step 'Renderer pixels'
        configure
        build stonekeep_gfx_tests stonekeep_video_pass_tests
        mkdir -p "$log_dir/scene/linux"
        STONEKEEP_SCENE_DUMP=$log_dir/scene/linux ctest_run '^(gfx_scene|video_pass)$'
        if [[ -f $log_dir/scene/windows/scene.list ]]; then
            timeout 600 python3 -B "$root/tools/scene_parity.py" "$log_dir/scene/windows" "$log_dir/scene/linux" \
                --out "$log_dir/scene_parity.json"
        else
            echo 'No Windows pixels to compare: run tools/test.ps1 -SceneParity first'
        fi
        finish 'Renderer pixel tests' ;;
    localization)
        step 'Localization'
        configure
        build stonekeep_l10n_tests stonekeep_exit_text_tests stonekeep_movie_clock_tests stonekeep_objective_tests \
              stonekeep_launcher_tests stonekeep_save_editor_tests stonekeep_platform_tests stonekeep_present_tests
        ctest_run '^(l10n|exit_text|movie_clock|present|launcher|save_editor|objectives|platform|localization_unicorn)$'
        finish 'Localization tests' ;;
    navigation)
        step 'Campaign GPS'
        configure
        build stonekeep_navigation_tests stonekeep_waypoint_tests stonekeep_objective_tests stonekeep_gates_tests stonekeep_nav_evidence
        ctest_run '^(navigation|navigation_overlay|waypoints|waypoint_floors|objectives|objectives_retail|objectives_progression|objectives_party_unicorn|gates|campaign_.*_unicorn)$'
        finish 'Campaign GPS tests' ;;
    bug_report)
        step 'Bug Report'
        configure
        build stonekeep_bug_report_tests stonekeep_launcher_tests
        ctest_run '^(bug_report|launcher)$'
        command -v node >/dev/null || die 'Node.js is required for the Bug Report Worker tests'
        worker_tests
        finish 'Bug Report tests' ;;
    save_editor)
        step 'Save Editor'
        configure
        build stonekeep_save_editor_tests stonekeep_launcher_tests stonekeep_l10n_tests stonekeep_objective_tests
        ctest_run '^(save_editor|launcher|l10n|objectives|objectives_retail)$'
        finish 'Save Editor tests' ;;
    noclip)
        step 'No Clip'
        configure
        build stonekeep_noclip_tests stonekeep_core_tests stonekeep_present_tests stonekeep_launcher_tests stonekeep_l10n_tests stonekeep_waypoint_tests
        ctest_run '^(noclip|core|present|launcher|l10n|waypoints)$'
        python_tests 'test_noclip.py'
        finish 'No Clip tests' ;;
    all)
        step 'Python checks'
        python_tests 'test_*.py'
        step 'Application icon'
        timeout 120 python3 "$root/tools/make-app-icon.py" --check
        step 'SoundFont'
        "$root/tools/fetch-soundfont.sh"
        step 'CMake test targets'
        configure
        build
        ctest --preset linux-clang-tests --parallel 1
        if command -v node >/dev/null; then
            step 'Bug Report Worker'
            worker_tests
        fi
        finish 'Tests' ;;
esac
