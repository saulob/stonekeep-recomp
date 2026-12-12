#!/usr/bin/env bash
# tools/test.sh --updater-ui: a manual look at the self-update of a COPY of the release AppImage in a throwaway folder,
# with a fictitious release served on 127.0.0.1. It opens the launcher, so only a person runs it.
#   updater-ui-linux.sh TEST_LAUNCHER APPIMAGE [SCENARIO]
set -euo pipefail

ui_prefix=stonekeep-updater-ui-
ui_minutes=30
declare -A ui_evidence=(
    [success]='Updated AppImage started'
    [no-release]='No release has been published yet'
    [up-to-date]='No update available'
    [server-error]='Update check failed'
    [bad-checksum]='does not match its SHA-256 checksum'
    [interrupted]='Update error:'
    [cancel]='Update download cancelled'
    [rollback]='Update error: Could not start the program'
)

ui_die() { echo "ERROR: $*" >&2; exit 1; }
ui_sha() { sha256sum -- "$1" | cut -d' ' -f1; }

ui_offered_version() { # current scenario
    if [[ $2 == up-to-date ]]; then echo "$1"; else echo "${1%.*}.$((${1##*.} + 1))"; fi
}

ui_new_folder() { # repository
    local parent repository
    parent=$(realpath -e -- "${TMPDIR:-/tmp}") || return 1
    repository=$(realpath -e -- "$1") || return 1
    [[ $parent/ != "$repository"/* && $repository/ != "$parent"/* && $parent/ != */.git/* && $parent/ != */.claude/* ]] ||
        return 1
    mktemp -d "$parent/${ui_prefix}XXXXXXXX"
}

# Removes only a folder ui_new_folder made directly in $2, and never through a link.
ui_remove_folder() { # folder parent
    local folder parent
    [[ -n ${1:-} && ! -L $1 && -d $1 ]] || return 1
    folder=$(realpath -e -- "$1") || return 1
    parent=$(realpath -e -- "$2") || return 1
    [[ ${folder%/*} == "$parent" && ${folder##*/} == "$ui_prefix"???????? ]] || return 1
    rm -rf --one-file-system -- "$folder"
}

# program/ is the test launcher, app/ the installed AppImage with the player's data beside it, served/ the release.
ui_prepare() { # folder test-launcher appimage offered-version scenario
    local folder=$1 name=${3##*/} served=$1/served/Stonekeep-Recompiled-v$4-x86_64.AppImage file
    mkdir -p "$folder"/{program,app/game/prepared/gog-en,app/game/prepared/retail-en,app/logs,served,temp} \
        "$folder"/app/user/{saves/updater-ui,backups/saves/updater-ui}
    cp -- "$2" "$folder/program/stonekeep-updater-ui"
    cp -- "$3" "$folder/app/$name"
    for file in game/prepared/gog-en/updater-ui-player-file.bin game/prepared/retail-en/updater-ui-player-file.bin \
        user/saves/updater-ui/keep.bin user/backups/saves/updater-ui/keep.bin logs/updater-ui-older.log; do
        echo "synthetic player data: $file" >"$folder/app/$file"
        (cd "$folder/app" && sha256sum -- "$file") >>"$folder/player.sha256"
    done
    printf '%s\n' '[updater_ui]' 'player_setting = keep' >"$folder/app/user/stonekeep.ini"
    chmod 755 "$folder/program/stonekeep-updater-ui" "$folder/app/$name"
    ui_sha "$folder/app/$name" >"$folder/installed.sha256"
    # Bytes after the AppImage's filesystem are ignored, so the updated file runs and differs from the installed one.
    cp -- "$3" "$served"
    printf '\0updater ui %s' "$4" >>"$served"
    # An ELF of no runnable type: it passes the AppImage check, cannot be started, and the old one must come back.
    if [[ $5 == rollback ]]; then printf '\0\0' | dd of="$served" bs=1 seek=16 conv=notrunc status=none; fi
}

# Prints every check; false when one failed.
ui_check() { # folder installed-name served-file scenario
    local folder=$1 installed=$2 served=$3 scenario=$4 failed=0
    report() { if eval "$2" >/dev/null 2>&1; then echo "  [ok]   $1"; else echo "  [FAIL] $1"; failed=1; fi; }
    case $scenario in
        success | bad-checksum | interrupted | cancel | rollback)
            report 'package requested from the local server' 'grep -qF "GET /download/${served##*/} " "$folder/server.log"' ;;
    esac
    if [[ $scenario == success ]]; then
        report 'the installed file is the new AppImage' '[[ $(ui_sha "$folder/app/$installed") == "$(ui_sha "$served")" ]]'
    else
        report 'the AppImage was left as it was' '[[ $(ui_sha "$folder/app/$installed") == "$(cat "$folder/installed.sha256")" ]]'
    fi
    report 'its permissions are kept' '[[ -x $folder/app/$installed ]]'
    report 'no swap, backup or journal file is left' '[[ -z $(find "$folder/app" -maxdepth 1 -name ".*trg-update*") ]]'
    report "logs report the '$scenario' outcome" 'cat "$folder"/app/logs/stonekeep_*.log | grep -qF "${ui_evidence[$scenario]}"'
    report 'games, saves, backups and earlier log unchanged' '(cd "$folder/app" && sha256sum -c --quiet ../player.sha256)'
    report "player's settings kept" 'grep -qxF "player_setting = keep" "$folder/app/user/stonekeep.ini"'
    return "$failed"
}

# This run's processes, told apart by the marker they inherit through the restart.
ui_pids() { # folder
    local environment
    for environment in /proc/[0-9]*/environ; do
        if grep -qzxF -- "STONEKEEP_UPDATER_UI_RUN=$1" "$environment" 2>/dev/null; then echo "${environment//[!0-9]/}"; fi
    done
}

ui_save_logs() { # folder repository
    local root=$2/build/logs/updater-ui number=1 target
    while [[ -e $root/$(printf '%03d' "$number") ]]; do number=$((number + 1)); done
    target=$root/$(printf '%03d' "$number")
    mkdir -p "$target"
    cp -- "$1"/app/logs/stonekeep_*.log "$1/server.log" "$1/launcher.log" "$target/" 2>/dev/null || true
    echo "  Logs: $target"
}

ui_steps() { # scenario current offered
    case $1 in
        success)
            echo "banner 'Update available', Version $3; Release notes opens a local page"
            echo "About > Updates: Installed version $2"
            echo 'UPDATE NOW: progress bar, then verification'
            echo 'RESTART TO UPDATE: the launcher closes and the updated AppImage opens by itself'
            echo "the reopened AppImage still shows $2: the test package is the same build, asking the real GitHub"
            echo 'close it and wait for the results' ;;
        no-release)
            echo "About > Updates reads 'No release has been published yet.' and there is no banner"
            echo 'Check for updates: it shows that it is checking, then answers the same'
            echo 'close the launcher' ;;
        up-to-date)
            echo "About > Updates reads 'You have the latest version.' and there is no banner"
            echo 'Check for updates: it shows that it is checking, then answers the same'
            echo 'close the launcher' ;;
        server-error)
            echo 'no banner at start (the start check fails quietly)'
            echo "About > Updates > Check for updates: 'Update check failed' with RETRY"
            echo 'close the launcher' ;;
        bad-checksum)
            echo 'UPDATE NOW: the download finishes, then the SHA-256 error is shown'
            echo 'close the launcher' ;;
        interrupted)
            echo 'UPDATE NOW: the download stops halfway and an error is shown (RETRY fails the same way)'
            echo 'close the launcher' ;;
        cancel)
            echo 'UPDATE NOW, then Cancel while the bar advances (the download takes 60 s)'
            echo 'the update is offered again; do not restart it'
            echo 'close the launcher' ;;
        rollback)
            echo 'UPDATE NOW, then RESTART TO UPDATE'
            echo 'the new AppImage cannot start: an error is shown and the old AppImage is back in place'
            echo 'close the launcher' ;;
    esac
}

ui_main() {
    (($# >= 2)) || ui_die 'usage: updater-ui-linux.sh TEST_LAUNCHER APPIMAGE [SCENARIO]'
    local program=$1 appimage=$2 scenario=${3:-success}
    local root folder parent server port='' name offered current variable idle=0 deadline passed=0 index=0 line extract=()
    root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
    [[ -n ${ui_evidence[$scenario]:-} ]] || ui_die "Unknown scenario '$scenario' (${!ui_evidence[*]})."
    [[ -x $program ]] || ui_die "Missing test launcher: $program"
    [[ -f $appimage ]] || ui_die "Missing AppImage: $appimage"
    [[ -n ${DISPLAY:-}${WAYLAND_DISPLAY:-} ]] || ui_die 'No display: this test opens the launcher.'
    command -v python3 >/dev/null || ui_die 'python3 is needed for the local server.'
    current=$(tr -d '[:space:]' <"$root/VERSION")
    offered=$(ui_offered_version "$current" "$scenario")
    name=${appimage##*/}
    folder=$(ui_new_folder "$root") || ui_die "Unsafe temporary folder '${TMPDIR:-/tmp}'."
    parent=${folder%/*}
    ui_prepare "$folder" "$program" "$appimage" "$offered" "$scenario"
    local served=$folder/served/Stonekeep-Recompiled-v$offered-x86_64.AppImage

    python3 -I -u "$root/tools/updater_ui_server.py" --package "$served" --version "$offered" --scenario "$scenario" \
        --port-file "$folder/port.txt" --minutes $((ui_minutes + 5)) >"$folder/server.log" 2>&1 &
    server=$!
    trap 'kill "$server" 2>/dev/null || true; for pid in $(ui_pids "$folder"); do kill "$pid" 2>/dev/null || true; done' EXIT
    for ((deadline = SECONDS + 15; SECONDS < deadline; )); do
        [[ -f $folder/port.txt ]] && port=$(<"$folder/port.txt") && break
        sleep 0.2
    done
    [[ -n $port ]] || ui_die "The local server did not start; see $folder/server.log"
    printf 'http://127.0.0.1:%s/releases/latest\n%s\n' "$port" "$offered" >"$folder/program/updater-ui-test.txt"

    printf '\nMANUAL UPDATER TEST: %s\n  Throwaway installation: %s\n  In the launcher that opens now:\n' \
        "$scenario" "$folder/app"
    while IFS= read -r line; do index=$((index + 1)); printf '    %d. %s\n' "$index" "$line"; done \
        < <(ui_steps "$scenario" "$current" "$offered")
    printf '  Do not use Play, import a game or send a Bug Report here. Ctrl+C abandons the test and keeps its folder.\n\n'

    # The launcher gets no STONEKEEP_ variable of this shell (one could point at the real game) and its own TMPDIR.
    for variable in $(compgen -e); do [[ $variable != STONEKEEP_* ]] || unset "$variable"; done
    unset APPDIR ARGV0 OWD
    # Without FUSE (some WSL distributions) the restarted AppImage must unpack itself instead of mounting.
    command -v fusermount >/dev/null || extract=(APPIMAGE_EXTRACT_AND_RUN=1)
    (cd "$folder/program" && exec env "${extract[@]}" STONEKEEP_UPDATER_UI_RUN="$folder" APPIMAGE="$folder/app/$name" \
        TMPDIR="$folder/temp" ./stonekeep-updater-ui >"$folder/launcher.log" 2>&1) &

    deadline=$((SECONDS + ui_minutes * 60))
    while ((idle < 5)); do
        ((SECONDS < deadline)) || { echo "The launcher was still open after $ui_minutes minutes."; break; }
        sleep 1
        if [[ -n $(ui_pids "$folder") ]]; then idle=0; else idle=$((idle + 1)); fi
    done

    echo
    if ui_check "$folder" "$name" "$served" "$scenario" && ((idle >= 5)); then passed=1; fi
    ui_save_logs "$folder" "$root"
    if ((passed)) && ui_remove_folder "$folder" "$parent"; then
        printf '\nUPDATER UI TEST: AUTOMATIC CHECKS PASSED\n'
        return 0
    fi
    printf '\n  The test folder was kept for inspection: %s\nUPDATER UI TEST: FAILED\n' "$folder"
    return 1
}

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then ui_main "$@"; fi
