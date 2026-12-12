#!/usr/bin/env bash
# Starts the AppImage from the command line with a game folder that does not exist: the program opens its session log, records
# the missing game there and exits before any window or audio device. Checked: the extracted AppRun, --appimage-extract-and-run and the
# file itself (a FUSE mount where FUSE works, the runtime's extract-and-run fallback otherwise), and where the data lands.
# The game and the launcher are never started. As root it also checks the XDG fallback as an unprivileged user.
#
#   packaging/linux/headless-test.sh path/to/Stonekeep-Recompiled-*.AppImage
set -euo pipefail
appimage=$(readlink -f -- "${1:?usage: packaging/linux/headless-test.sh FILE.AppImage}")
[[ -f $appimage ]] || { echo "FAIL: missing $appimage" >&2; exit 1; }

temp_root=$(cd -- "${TMPDIR:-/tmp}" && pwd -P)
work=$(mktemp -d "$temp_root/stonekeep-headless.XXXXXX")
trap '[[ $work == "$temp_root"/stonekeep-headless.?????? ]] && rm -rf -- "$work"' EXIT
mkdir "$work/home" "$work/beside folder" "$work/tmp"
image="$work/beside folder/stonekeep.AppImage"
cp -- "$appimage" "$image"
chmod 755 "$image"
cd "$work"
export HOME=$work/home TMPDIR=$work/tmp SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
unset DISPLAY WAYLAND_DISPLAY APPIMAGE APPIMAGE_EXTRACT_AND_RUN XDG_DATA_HOME STONEKEEP_PORTABLE_DIR STONEKEEP_GAME_DIR \
      STONEKEEP_USER_DIR STONEKEEP_LOGS_DIR

fail() { echo "FAIL: $*" >&2; exit 1; }
sessions() { find "$1" -maxdepth 1 -name 'stonekeep_*.log' 2>/dev/null | wc -l; }
check_start() { # label logs-folder command...
    local label=$1 logs=$2 status=0 latest
    shift 2
    timeout 60 "$@" --headless --game "$work/no-game" >start.log 2>&1 || status=$?
    latest=$(find "$logs" -maxdepth 1 -name 'stonekeep_*.log' 2>/dev/null | sort | tail -n 1)
    if ((status != 2)) || grep -qE 'GLIBC_|GLIBCXX|CXXABI|error while loading|cannot open shared object' start.log ||
        [[ -z $latest ]] || ! grep -q 'game folder not found' "$latest"; then
        cat start.log ${latest:+"$latest"} >&2
        fail "$label: exit $status"
    fi
    echo "OK ($label)"
}

"$image" --appimage-extract >/dev/null
[[ -x squashfs-root/AppRun && -x squashfs-root/usr/bin/stonekeep ]] || fail '--appimage-extract'
find squashfs-root | sort >before.txt

beside="$work/beside folder/logs"
check_start 'extracted AppRun' "$beside" env APPIMAGE="$image" squashfs-root/AppRun
diff <(find squashfs-root | sort) before.txt >/dev/null || fail 'data was written inside the AppImage contents'
check_start '--appimage-extract-and-run' "$beside" "$image" --appimage-extract-and-run
if [[ -e /dev/fuse ]] && { command -v fusermount || command -v fusermount3; } >/dev/null; then
    mode='FUSE mount'
else
    mode='no FUSE: the runtime falls back to extract-and-run'
fi
check_start "the AppImage file, $mode" "$beside" "$image"
(($(sessions "$beside") == 3)) || fail 'each start must leave its own log beside the AppImage'
echo 'OK (data beside the AppImage, one log per start)'

check_start 'STONEKEEP_PORTABLE_DIR' "$work/chosen/logs" env STONEKEEP_PORTABLE_DIR="$work/chosen" "$image"
(($(sessions "$work/chosen/logs") == 1)) || fail 'STONEKEEP_PORTABLE_DIR did not move the data'

if [[ $(id -u) == 0 ]] && command -v setpriv >/dev/null; then
    mkdir "$work/readonly" "$work/xdg"
    cp -- "$image" "$work/readonly/stonekeep.AppImage"
    chmod 755 "$work" "$work/readonly"
    chmod 777 "$work/home" "$work/tmp" "$work/xdg"
    check_start 'a folder the user cannot write' "$work/xdg/stonekeep-recompiled/logs" env XDG_DATA_HOME="$work/xdg" \
        setpriv --reuid=65534 --regid=65534 --clear-groups "$work/readonly/stonekeep.AppImage"
    (($(sessions "$work/xdg/stonekeep-recompiled/logs") == 1)) || fail 'the data did not go to XDG_DATA_HOME'
    [[ $(ls -A "$work/readonly") == stonekeep.AppImage ]] || fail 'files were written into the read-only folder'
else
    echo 'XDG fallback not checked: it needs root and setpriv'
fi

[[ -z $(find "$work/tmp" -mindepth 1 -maxdepth 1 -name 'appimage_extracted_*') ]] || fail 'an extraction folder was left behind'
echo 'OK: every start mode ran headless and left nothing behind'
