#!/usr/bin/env bash
# Downloads the pinned GeneralUser GS SoundFont into third_party/soundfont and checks its size and SHA-256: the Linux
# counterpart of tools/fetch-soundfont.ps1. A build-time step: the game itself never downloads anything. Inside UbuntuBuild the file
# is taken from and kept in the shared download cache ($UB_DL_CACHE, named by its SHA-256).
set -euo pipefail
folder=$(cd -- "$(dirname -- "$0")/../third_party/soundfont" && pwd)
manifest=$folder/manifest.json
field() { sed -nE "s/^[[:space:]]*\"$1\":[[:space:]]*\"?([^\",]*)\"?,?$/\1/p" "$manifest" | head -1; }
file=$(field file) url=$(field url) size=$(field size) sha256=$(field sha256)
[[ -n $file && -n $url && -n $size && -n $sha256 ]] || { echo "ERROR: unreadable $manifest" >&2; exit 1; }
target=$folder/$file

matches() {
    [[ -f $1 && $(stat -c %s -- "$1") == "$size" && $(sha256sum -- "$1" | cut -d' ' -f1) == "$sha256" ]]
}

if matches "$target"; then
    echo "SoundFont $file is present and matches its SHA-256."
    exit 0
fi
partial=$target.download
trap 'rm -f -- "$partial"' EXIT
cached=${UB_DL_CACHE:+$UB_DL_CACHE/$sha256}
if [[ -n $cached ]] && matches "$cached"; then
    cp -- "$cached" "$partial"
else
    command -v curl >/dev/null || { echo 'ERROR: Missing curl' >&2; exit 1; }
    echo "Downloading $file from $url"
    curl -fL --retry 3 --max-time 600 -o "$partial" "$url"
    matches "$partial" || { echo "ERROR: the download does not match the pinned SHA-256 $sha256" >&2; exit 1; }
    [[ -z $cached ]] || { mkdir -p -- "${cached%/*}" && cp -- "$partial" "$cached.part.$$" && mv -f -- "$cached.part.$$" "$cached"; }
fi
mv -f -- "$partial" "$target"
echo "SoundFont saved to $target"
