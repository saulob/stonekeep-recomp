#!/usr/bin/env bash
# Packages the Linux Release build as dist/Stonekeep-Recompiled-v<version>-x86_64.AppImage (and its .sha256). Local only:
# nothing is published, tagged or uploaded. The Linux counterpart of tools/package.ps1.
#
#   tools/package-linux.sh                build with tools/build.sh --release --skip-lift, then package
#   tools/package-linux.sh --skip-build   package the existing build/cmake/linux-release/stonekeep
#   tools/package-linux.sh --out-dir DIR  write the AppImage, .sha256 and symbols to DIR instead of dist/
#   tools/package-linux.sh --verify DIR   check an existing AppDir
#
# Needs patchelf, binutils, curl and dpkg (licence texts come from the packages of the bundled libraries). Build on
# Ubuntu 20.04 (UbuntuBuild, or packaging/linux/ci-deps.sh): the glibc of the build host is the oldest one the AppImage runs on. GPU
# drivers, the Vulkan loader, X11/Wayland, audio daemons and glibc always come from the player's system.
set -euo pipefail
[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project stonekeep --config release -- bash "$0" "$@"
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
skip_build=0 verify_dir= out_dir=
while (($#)); do
    case $1 in
        --skip-build) skip_build=1 ;;
        --out-dir) out_dir=${2:?--out-dir needs a folder}; shift ;;
        --verify) verify_dir=$(cd -- "${2:?--verify needs a folder}" && pwd) || exit 2; shift ;;
        -h|--help) sed -n '2,12p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
if [[ -n $out_dir ]]; then
    mkdir -p -- "$out_dir" && out_dir=$(cd -- "$out_dir" && pwd) || exit 2
fi
cd "$root"

step() { printf '\n==> %s\n' "$*"; }
die() { echo "ERROR: $*" >&2; exit 1; }

max_glibc=2.31
app_id=stonekeep-recompiled
desktop_file=$app_id.desktop
metainfo=usr/share/metainfo/$app_id.metainfo.xml
appimagetool_version=1.9.1
appimagetool_sha256=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0

# Libraries the player's system provides: glibc, the Vulkan loader and drivers, the display servers, audio daemons.
excluded='^(ld-linux.*|libc|libm|libdl|librt|libpthread|libresolv|libutil|libnsl|libanl|libcrypt|libmvec|libvulkan|libGL|libGLX|libGLdispatch|libEGL|libOpenGL|libgbm|libdrm.*|libX11|libX11-xcb|libxcb.*|libXau|libXdmcp|libXext|libXfixes|libXrender|libXi|libXcursor|libXrandr|libxkbcommon.*|libwayland-.*|libdecor.*|libasound|libudev|libpulse.*|libpipewire.*|libdbus-1|libfontconfig|libva.*|libvdpau|libnvidia-.*|libcuda|libz|libselinux|libpcre2-.*|libsystemd|libcap)\.so'
# Fallback copies, used only when the system's are older than the build's.
compat_libs='^(libstdc\+\+|libgcc_s)\.so'

forbidden_names='^(game|user|logs|cache|build|prepared|savegame|staging|config|sk\.exe|voices|master|scene_capture_[0-9]+|\.git|\.claude|__pycache__|research-venv)$'
forbidden_patterns='\.(pdb|debug|log|dmp|ini|sav|hmp|mve|bin|cue|iso|zip|json|spv|o|a|tmp|bak|py|ps1|c|cpp|h)$'
glibc_parts='^(ld-linux.*|libc|libm|libdl|libpthread|librt|libresolv|libutil|libmvec|libanl|libnsl|libBrokenLocale|libthread_db|libnss_.*)\.so'

newer_than() { [[ $1 != "$2" && $(printf '%s\n' "$1" "$2" | sort -V | tail -1) == "$1" ]]; }
# The bytes of a text as UTF-16LE, as a grep -P pattern.
utf16_pattern() { printf '%s' "$1" | od -An -tx1 | tr -d ' \n' | sed 's/../\\x&\\x00/g'; }
is_elf() { [[ $(head -c 4 -- "$1" | od -An -tx1 | tr -d ' ') == 7f454c46 ]]; }
newest_glibc() {
    local needs
    needs=$(readelf --version-info -W -- "$1") || return 1
    awk '/^Version needs section/ {needs = 1; next} /^Version / {needs = 0} needs' <<<"$needs" |
        { grep -oE 'Name: GLIBC_[0-9]+(\.[0-9]+)*' || true; } | sed 's/^Name: GLIBC_//' | sort -V | tail -1
}
check_glibc() { # label root files...
    local label=$1 base=$2 file newest
    shift 2
    for file in "$@"; do
        is_elf "$file" || continue
        newest=$(newest_glibc "$file") || { problem "unreadable ELF: ${file#"$base"/}"; continue; }
        printf '  %-40s glibc %s\n' "${file#"$base"/}" "${newest:-(none)}"
        if [[ -n $newest ]] && newer_than "$newest" "$max_glibc"; then
            problem "$label ${file#"$base"/} needs glibc $newest, newer than the $max_glibc baseline (build on Ubuntu 20.04)"
        fi
    done
}

check_appdir() { # dir [the AppImage file, whose runtime is an ELF too]
    local dir=$1 problems=0 item rel name needles files=() patterns=() i
    problem() { echo "  $*" >&2; problems=$((problems + 1)); }
    needles=("$root" "${HOME:-/nonexistent-home}" VisualStudio DEBUG_SAULO Decomp_Downloads)
    for needle in "${needles[@]}"; do patterns+=("$(utf16_pattern "$needle")"); done
    while IFS= read -r -d '' item; do
        rel=${item#"$dir"/}
        name=$(basename -- "$item")
        [[ ${name,,} =~ $forbidden_names ]] && problem "forbidden name: $rel"
        [[ $name =~ $glibc_parts ]] && problem "glibc must come from the player's system: $rel"
        if [[ -f $item && ! -L $item ]]; then
            files+=("$item")
            [[ $rel != usr/share/licenses/* && $rel != usr/share/doc/* && ${name,,} =~ $forbidden_patterns ]] &&
                problem "forbidden file type: $rel"
            for needle in "${needles[@]}"; do
                grep -a -q -F -- "$needle" "$item" && { problem "local path '$needle' in $rel"; break; }
            done
            for i in "${!patterns[@]}"; do
                LC_ALL=C grep -a -q -P -- "${patterns[$i]}" "$item" && { problem "UTF-16 local path '${needles[$i]}' in $rel"; break; }
            done
        fi
    done < <(find "$dir" -mindepth 1 -print0)
    for leaf in AppRun "$desktop_file" $app_id.png "$metainfo" usr/bin/stonekeep usr/bin/soundfonts/GeneralUser-GS.sf2 \
                usr/share/licenses/StonekeepRecompiled/LICENSE.txt usr/share/licenses/StonekeepRecompiled/THIRD-PARTY-NOTICES.txt \
                usr/share/licenses/StonekeepRecompiled/GeneralUser-GS-License.txt usr/share/doc/StonekeepRecompiled/README.txt; do
        [[ -e $dir/$leaf ]] || problem "missing: $leaf"
    done
    readelf -d "$dir/usr/bin/stonekeep" | grep -q '(RPATH)' || problem 'usr/bin/stonekeep must carry DT_RPATH, not RUNPATH'
    local missing
    missing=$(env -u LD_LIBRARY_PATH ldd "$dir/usr/bin/stonekeep" | grep 'not found' || true)
    [[ -z $missing ]] || problem "unresolved libraries: $missing"
    echo "glibc needed by each ELF (baseline $max_glibc):"
    check_glibc 'the AppDir:' "$dir" "${files[@]}"
    (($# < 2)) || check_glibc 'the AppImage runtime:' "$(dirname -- "$2")" "$2"
    ((problems == 0)) || die "release check failed ($problems problem(s))"
    echo 'AppDir is clean'
}

if [[ -n $verify_dir ]]; then
    check_appdir "$verify_dir"
    exit 0
fi

[[ $(uname -s) == Linux && $(uname -m) == x86_64 ]] || die 'Packaging needs Linux x86_64 (Windows: tools\package.ps1).'
for tool in patchelf objdump objcopy readelf strip curl dpkg dpkg-query ldd sha256sum appstreamcli; do
    command -v "$tool" >/dev/null || die "Missing $tool"
done
host_glibc=$(getconf GNU_LIBC_VERSION | cut -d' ' -f2)
newer_than "$host_glibc" "$max_glibc" &&
    die "This system has glibc $host_glibc. Release AppImages are built on Ubuntu 20.04 (glibc $max_glibc): in UbuntuBuild, or on a machine prepared by packaging/linux/ci-deps.sh."

version=$(tr -d '[:space:]' < VERSION)
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "VERSION is not MAJOR.MINOR.PATCH: '$version'"
name=Stonekeep-Recompiled-v$version-x86_64
build_dir=$root/build/cmake/linux-release
program=$build_dir/stonekeep
dist=${out_dir:-$root/dist}
work=$root/build/appimage
appdir=$work/AppDir
symbols=$dist/$name-symbols

step "Stonekeep Recompiled $version - Linux AppImage (local only)"
((skip_build)) || "$root/tools/build.sh" --release --skip-lift
[[ -x $program ]] || die "Missing $program (run without --skip-build)"
if ((skip_build)); then
    command -v ninja >/dev/null || die 'ninja is needed to check that the Release build is current.'
    # ninja -n stops at the CONFIGURE_DEPENDS glob check, so the manifest is updated first and a copy of it is dry-run.
    ninja -C "$build_dir" build.ninja >/dev/null || die 'The build manifest could not be brought up to date.'
    manifest=$(mktemp)
    cp -- "$build_dir/build.ninja" "$manifest"
    pending_status=0
    pending=$(ninja -C "$build_dir" -f "$manifest" -n stonekeep 2>&1) || pending_status=$?
    rm -f -- "$manifest"
    ((pending_status == 0)) || die 'The pending work of the Release build could not be read.'
    grep -qE '^\[[0-9]+/[0-9]+\]' <<<"$pending" && die 'The Release build has pending work: its inputs changed after it was built (run without --skip-build).'
fi
grep -qsx 'CMAKE_BUILD_TYPE:STRING=Release' "$build_dir/CMakeCache.txt" ||
    die 'The program must be built in Release configuration (run without --skip-build).'
[[ $program -nt $root/VERSION ]] || die "$program is older than VERSION: build again so the packaged version is the program's"
"$root/tools/fetch-soundfont.sh"

rm -rf "$appdir"
mkdir -p "$dist" "$symbols" "$appdir/usr/bin/soundfonts" "$appdir/usr/lib/compat" \
         "$appdir/usr/share/licenses/StonekeepRecompiled" "$appdir/usr/share/doc/StonekeepRecompiled" \
         "$appdir/usr/share/applications" "$appdir/usr/share/icons/hicolor/256x256/apps" "$appdir/usr/share/metainfo"
rm -f "$dist/$name.AppImage" "$dist/$name.AppImage.sha256"

step 'Staging stonekeep without debug information'
objcopy --only-keep-debug "$program" "$symbols/stonekeep.debug"
objcopy --strip-debug --add-gnu-debuglink="$symbols/stonekeep.debug" "$program" "$appdir/usr/bin/stonekeep"
chmod 755 "$appdir/usr/bin/stonekeep"
grep -aqF "$version" "$appdir/usr/bin/stonekeep" || die "stonekeep does not carry the version $version (a stale build)"
install -m644 third_party/soundfont/GeneralUser-GS.sf2 "$appdir/usr/bin/soundfonts/GeneralUser-GS.sf2"

step 'Staging the libraries it loads'
declare -A seen=()
declare -A owners=()
bundle() {
    local elf=$1 line lib file
    while read -r line; do
        lib=$(awk '/=> \//{print $3}' <<<"$line")
        [[ -n $lib ]] || continue
        file=$(basename -- "$lib")
        [[ -n ${seen[$file]:-} ]] && continue
        seen[$file]=1
        [[ $file =~ $excluded ]] && continue
        if [[ $file =~ $compat_libs ]]; then
            install -m755 "$(readlink -f -- "$lib")" "$appdir/usr/lib/compat/$file"
        else
            install -m755 "$(readlink -f -- "$lib")" "$appdir/usr/lib/$file"
            bundle "$lib"
        fi
        owners[$file]=$lib
    done < <(env -u LD_LIBRARY_PATH ldd "$elf")
}
bundle "$program"
for lib in "$appdir"/usr/lib/*.so*; do
    strip --strip-unneeded "$lib"
    patchelf --set-rpath '$ORIGIN' "$lib"
done
strip --strip-unneeded "$appdir"/usr/lib/compat/*.so* 2>/dev/null || true
# DT_RPATH (not RUNPATH) is inherited by the libraries' own dependencies and wins over LD_LIBRARY_PATH.
# patchelf 0.10 (Ubuntu 20.04) keeps an existing DT_RUNPATH, and removing it alone leaves the build folder's path in the
# file: the first call overwrites that path, the second drops the entry.
patchelf --set-rpath '$ORIGIN/../lib' "$appdir/usr/bin/stonekeep"
patchelf --remove-rpath "$appdir/usr/bin/stonekeep"
patchelf --force-rpath --set-rpath '$ORIGIN/../lib' "$appdir/usr/bin/stonekeep"
echo "Bundled: $(cd "$appdir/usr/lib" && ls -- *.so* | tr '\n' ' ')"
echo "Fallback: $(cd "$appdir/usr/lib/compat" && ls -- *.so* 2>/dev/null | tr '\n' ' ')"

step 'Staging AppRun, desktop entry, icon, licences and README'
glibcxx_need=$(objdump -T "$appdir/usr/bin/stonekeep" "$appdir"/usr/lib/*.so* | grep -o 'GLIBCXX_3\.4\.[0-9]*' |
               sed 's/.*\.//' | sort -n | tail -1)
gcc_need=$(objdump -T "$appdir/usr/bin/stonekeep" "$appdir"/usr/lib/*.so* | grep -o 'GCC_[0-9][0-9.]*' |
           sed 's/^GCC_//; s/\..*//' | sort -n | tail -1)
sed "s/@GLIBCXX_NEED@/${glibcxx_need:-0}/g; s/@GCC_NEED@/${gcc_need:-0}/g" packaging/linux/AppRun > "$appdir/AppRun"
chmod 755 "$appdir/AppRun"
install -m644 packaging/linux/$desktop_file "$appdir/$desktop_file"
install -m644 packaging/linux/$desktop_file "$appdir/usr/share/applications/$desktop_file"
install -m644 packaging/icons/app-icon-256.png "$appdir/$app_id.png"
install -m644 packaging/icons/app-icon-256.png "$appdir/usr/share/icons/hicolor/256x256/apps/$app_id.png"
ln -s $app_id.png "$appdir/.DirIcon"
desktop-file-validate "$appdir/$desktop_file" 2>/dev/null || true
release_date=${STONEKEEP_RELEASE_DATE:-$(date -u +%Y-%m-%d)}
[[ $release_date =~ ^[0-9]{4}-[0-9]{2}-[0-9]{2}$ ]] || die "STONEKEEP_RELEASE_DATE is not YYYY-MM-DD: $release_date"
sed "s/@VERSION@/$version/g; s/@DATE@/$release_date/g" packaging/linux/$app_id.metainfo.xml > "$appdir/$metainfo"
chmod 644 "$appdir/$metainfo"
grep -qF "<release version=\"$version\" date=\"$release_date\"/>" "$appdir/$metainfo" || die 'the metainfo has no release entry'
# The id is the desktop entry's (also the window class and the data folder), not reverse-DNS: only errors fail.
appstream_report=$(appstreamcli validate --no-net "$appdir/$metainfo" 2>&1 || true)
printf '%s\n' "$appstream_report"
grep -q '^E:' <<<"$appstream_report" && die "$metainfo does not validate"
sed "s/@VERSION@/$version/" packaging/README-linux.txt > "$appdir/usr/share/doc/StonekeepRecompiled/README.txt"

licenses=$appdir/usr/share/licenses/StonekeepRecompiled
install -m644 LICENSE "$licenses/LICENSE.txt"
install -m644 NOTICE "$licenses/NOTICE.txt"
for notice in THIRD-PARTY-NOTICES.txt FluidSynth-LGPL-2.1.txt NukedOPL3-LGPL-2.1.txt SDL3-zlib.txt SDL3_mixer-zlib.txt FidelityFX-CAS-MIT.txt; do
    install -m644 "packaging/licenses/$notice" "$licenses/"
done
install -m644 third_party/soundfont/LICENSE-GeneralUser-GS.txt "$licenses/GeneralUser-GS-License.txt"
declare -A built_in=([Dear-ImGui]=third_party/imgui/LICENSE.txt [nanosvg]=third_party/nanosvg/LICENSE.txt
                     [pcrecomp]=third_party/pcrecomp/LICENSE [TRG-Launcher]=third_party/trg-launcher/LICENSE
                     [miniz]=third_party/miniz/LICENSE)
for component in "${!built_in[@]}"; do
    [[ -f ${built_in[$component]} ]] || die "Missing licence file: ${built_in[$component]}"
    mkdir -p "$licenses/$component"
    install -m644 "${built_in[$component]}" "$licenses/$component/"
done
# The licence texts of the distribution packages the bundled libraries come from, or of the sources
# packaging/linux/ci-deps.sh built them from (it installs those texts in /usr/local/share/licenses/<component>).
declare -A source_built=([libSDL3]=SDL3 [libcrypto]=openssl [libssl]=openssl)
manifest=$licenses/SYSTEM-PACKAGES.txt
{
    echo "Libraries bundled in the AppImage, with the Ubuntu packages or sources they come from and their licence texts."
    echo "Libraries and drivers the player's system provides (glibc, Vulkan, X11/Wayland, audio) are not bundled."
    echo "libfluidsynth is built by this project from the pinned FluidSynth source (FluidSynth-LGPL-2.1.txt)."
    echo "libnukedopl3 is built by this project from the pinned Nuked-OPL3 source (NukedOPL3-LGPL-2.1.txt)."
} > "$manifest"
for lib in $(cd "$appdir/usr/lib" && ls -- *.so* compat/*.so* 2>/dev/null | sed 's|.*/||' | sort -u); do
    path=${owners[$lib]:-}
    [[ -n $path ]] || continue
    [[ $lib == libfluidsynth* || $lib == libnukedopl3* ]] && continue
    package=$(dpkg-query -S "$(readlink -f -- "$path")" "$path" 2>/dev/null | head -1 | cut -d: -f1 || true)
    if [[ -n $package ]]; then
        version_of=$(dpkg-query -W -f='${Version}' "$package")
        mkdir -p "$licenses/system/$package"
        install -m644 "/usr/share/doc/$package/copyright" "$licenses/system/$package/copyright"
        printf '\n%s (%s %s)\n  Licence text: licenses/system/%s/copyright\n' "$lib" "$package" "$version_of" "$package" >> "$manifest"
    elif component=${source_built[${lib%%.so*}]:-} && [[ -n $component && $(readlink -f -- "$path") == /usr/local/lib/* ]]; then
        texts=(/usr/local/share/licenses/"$component"/*)
        [[ -f ${texts[0]} ]] || die "No licence text in /usr/local/share/licenses/$component (UbuntuBuild is provisioned once for all projects, ub-doctor checks it; another machine: packaging/linux/ci-deps.sh)"
        mkdir -p "$licenses/system/$component"
        install -m644 "${texts[@]}" "$licenses/system/$component/"
        printf '\n%s (%s, built from source by packaging/linux/ci-deps.sh)\n  Licence text: licenses/system/%s/\n' \
            "$lib" "$component" "$component" >> "$manifest"
    else
        die "No package owns $path: add its licence handling to tools/package-linux.sh"
    fi
done

step 'Checking the AppDir'
check_appdir "$appdir"

step 'Writing the AppImage'
tool=$work/appimagetool-$appimagetool_version-x86_64.AppImage
if [[ ! -x $tool ]]; then
    cached=${UB_DL_CACHE:+$UB_DL_CACHE/$appimagetool_sha256}
    rm -f -- "$tool.part"
    [[ -n $cached && -f $cached ]] && cp -- "$cached" "$tool.part"
    if ! echo "$appimagetool_sha256  $tool.part" | sha256sum -c --status - 2>/dev/null; then
        curl -fL --retry 3 -o "$tool.part" \
            "https://github.com/AppImage/appimagetool/releases/download/$appimagetool_version/appimagetool-x86_64.AppImage"
        echo "$appimagetool_sha256  $tool.part" | sha256sum -c - || die 'appimagetool does not match the pinned checksum'
        [[ -z $cached ]] || { mkdir -p -- "${cached%/*}" && cp -- "$tool.part" "$cached.part.$$" && mv -f -- "$cached.part.$$" "$cached"; }
    fi
    chmod +x "$tool.part"
    mv "$tool.part" "$tool"
fi
# appimagetool would otherwise download the unpinned "continuous" runtime.
runtime=$work/runtime-x86_64
bash tools/build-appimage-runtime.sh "$runtime" "$work/appimage-runtime"
ARCH=x86_64 "$tool" --appimage-extract-and-run --runtime-file "$runtime" "$appdir" "$dist/$name.AppImage.new" \
    >"$work/appimagetool.log" 2>&1 || { cat "$work/appimagetool.log" >&2; die 'appimagetool failed'; }
chmod 755 "$dist/$name.AppImage.new"
bash tools/build-appimage-runtime.sh --check "$dist/$name.AppImage.new"

step 'Checking the contents of the written AppImage'
rm -rf "$work/written"
mkdir -p "$work/written"
(cd "$work/written" && "$dist/$name.AppImage.new" --appimage-extract >/dev/null)
check_appdir "$work/written/squashfs-root" "$dist/$name.AppImage.new"
rm -rf "$work/written"
mv -f "$dist/$name.AppImage.new" "$dist/$name.AppImage"
(cd "$dist" && sha256sum "$name.AppImage" > "$name.AppImage.sha256")

printf '\nAPPIMAGE READY (nothing was published)\n'
printf '  AppImage: %s (%s)\n' "$dist/$name.AppImage" "$(du -h "$dist/$name.AppImage" | cut -f1)"
printf '  SHA-256:  %s\n' "$(cut -d' ' -f1 "$dist/$name.AppImage.sha256")"
printf '  Symbols:  %s (not in the package)\n' "$symbols/stonekeep.debug"
