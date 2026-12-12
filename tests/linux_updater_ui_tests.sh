#!/usr/bin/env bash
# Headless checks of tools/updater-ui-linux.sh: synthetic files, no build, no window. Run by tests/test_updater_ui.py.
set -euo pipefail
repository=$(cd -- "$(dirname -- "$0")/.." && pwd)
source "$repository/tools/updater-ui-linux.sh"

failures=0
check() { if ! eval "$2"; then echo "FAIL $1"; failures=$((failures + 1)); fi; }

sandbox=$(mktemp -d "${TMPDIR:-/tmp}/stonekeep-updater-ui-tests.XXXXXXXX")
trap 'rm -rf --one-file-system -- "$sandbox"' EXIT
mkdir -p "$sandbox"/{repo/.git,temp,.claude}

check 'refuses a temporary folder inside the repository' '! (TMPDIR=$sandbox/repo/.git ui_new_folder "$sandbox/repo") 2>/dev/null'
check 'refuses a temporary folder above the repository' '! (TMPDIR=$sandbox ui_new_folder "$sandbox/repo") 2>/dev/null'
check 'refuses .claude' '! (TMPDIR=$sandbox/.claude ui_new_folder "$sandbox/repo") 2>/dev/null'
check 'refuses a missing temporary folder' '! (TMPDIR=$sandbox/missing ui_new_folder "$sandbox/repo") 2>/dev/null'
folder=$(TMPDIR=$sandbox/temp ui_new_folder "$sandbox/repo")
temp=$(realpath -e -- "$sandbox/temp")
check 'makes its folder directly in the temporary folder' '[[ ${folder%/*} == "$temp" ]]'
check 'never removes the parent, the repository or nothing' \
    '! ui_remove_folder "$temp" "$temp" && ! ui_remove_folder "$sandbox/repo" "$temp" && ! ui_remove_folder "" "$temp"'
ln -s "$folder" "$sandbox/temp/${ui_prefix}linklink"
check 'never removes through a link' '! ui_remove_folder "$sandbox/temp/${ui_prefix}linklink" "$temp" && [[ -d $folder ]]'
check 'offers the next patch version' '[[ $(ui_offered_version 0.1.0 success) == 0.1.1 ]]'
check 'offers the same version when up to date' '[[ $(ui_offered_version 0.1.0 up-to-date) == 0.1.0 ]]'

printf '\x7fELF\2\1\1\0AI\2\0\0\0\0\0\2\0payload' >"$sandbox/Stonekeep.AppImage"
printf 'launcher' >"$sandbox/launcher"
ui_prepare "$folder" "$sandbox/launcher" "$sandbox/Stonekeep.AppImage" 0.1.1 success
served=$folder/served/Stonekeep-Recompiled-v0.1.1-x86_64.AppImage
installed=$folder/app/Stonekeep.AppImage
log=$folder/app/logs/stonekeep_001.log
check 'the served AppImage differs from the installed one' '! cmp -s "$served" "$installed"'
echo "GET /download/${served##*/} HTTP/1.1" >"$folder/server.log"
echo 'updater: Updated AppImage started' >"$log"
check 'an untouched installation fails the success check' '! ui_check "$folder" Stonekeep.AppImage "$served" success >/dev/null'
cp -- "$served" "$installed"
chmod 755 "$installed"
check 'a replaced AppImage passes' 'ui_check "$folder" Stonekeep.AppImage "$served" success >/dev/null'
echo changed >"$folder/app/user/saves/updater-ui/keep.bin"
check 'a changed save fails' '! ui_check "$folder" Stonekeep.AppImage "$served" success >/dev/null'

second=$(TMPDIR=$sandbox/temp ui_new_folder "$sandbox/repo")
ui_prepare "$second" "$sandbox/launcher" "$sandbox/Stonekeep.AppImage" 0.1.1 rollback
served=$second/served/Stonekeep-Recompiled-v0.1.1-x86_64.AppImage
check 'the rollback AppImage keeps the magic and has no runnable type' \
    '[[ $(od -An -tx1 -j8 -N3 "$served" | tr -d " ") == 414902 && $(od -An -tx1 -j16 -N2 "$served" | tr -d " ") == 0000 ]]'
echo "GET /download/${served##*/} HTTP/1.1" >"$second/server.log"
echo 'updater: Update error: Could not start the program (8).' >"$second/app/logs/stonekeep_001.log"
check 'a restored AppImage passes the rollback check' 'ui_check "$second" Stonekeep.AppImage "$served" rollback >/dev/null'
touch "$second/app/.Stonekeep.AppImage.trg-update.pending"
check 'a leftover journal fails' '! ui_check "$second" Stonekeep.AppImage "$served" rollback >/dev/null'

STONEKEEP_UPDATER_UI_RUN=$second timeout 20 sleep 10 &
sleeper=$!
sleep 0.5
check 'finds the processes of a run' '[[ -n $(ui_pids "$second") && -z $(ui_pids "$folder") ]]'
kill "$sleeper" 2>/dev/null || true
wait "$sleeper" 2>/dev/null || true

check 'removes its own folder' 'ui_remove_folder "$second" "$temp" && [[ ! -e $second ]]'
if ((failures)); then echo "$failures updater UI script checks failed"; exit 1; fi
echo 'updater UI script checks passed'
