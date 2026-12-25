#!/usr/bin/env bash
# Pack the programs of build/ (made by ./build.sh) for other computers: dist/open-striker-2-<version>-<system>.tar.gz, or
# .zip on Windows. No game files are needed or included.
#
#   tools/package.sh <version>
#
# Windows and macOS packages carry the libraries they need; on Linux those come from the distribution.
# macOS needs dylibbundler (Homebrew), Windows needs zip (MSYS2).
set -euo pipefail
cd "$(dirname "$0")/.."
version="${1:?usage: tools/package.sh <version>}"
machine="$(uname -m)"
[ "$machine" != aarch64 ] || machine=arm64
case "$(uname -s)" in
    Linux) system=linux ;;
    Darwin) system=macos ;;
    MINGW*|MSYS*) system=windows ;;
    *) echo "no package for $(uname -s)" >&2; exit 2 ;;
esac
name="open-striker-2-$version-$system-$machine"
out="dist/$name"
[ ! -e "$out" ] || { echo "$out exists already" >&2; exit 2; }
mkdir -p "$out"
cp README.md LICENSE "$out/"

{
    echo "Open Striker 2 $version"
    echo
    echo "You need your own disc image (.cdi) of Virtua Striker 2 for the Dreamcast, USA version. It is not included."
    echo
    case $system in
        linux)
            echo "Install SDL2, FreeType and fontconfig if they are missing. On Debian and Ubuntu:"
            echo "    sudo apt install libsdl2-2.0-0 libfreetype6 libfontconfig1 libgl1 zlib1g"
            echo "Then start ./vs2-launcher" ;;
        macos)
            echo "Made on macOS $(sw_vers -productVersion); older versions may not run it."
            echo "The programs are not signed by a registered developer, so macOS blocks them after a download. If you trust"
            echo "them, allow them in a terminal, in this folder, and start the launcher:"
            echo "    xattr -dr com.apple.quarantine ."
            echo "    ./vs2-launcher" ;;
        windows)
            echo "Unpack the whole folder, then start vs2-launcher.exe. The programs are not signed, so Windows may warn"
            echo "about an unknown publisher." ;;
    esac
    echo
    echo "Free software under the GNU GPL, version 3 or later (LICENSE). Source code of this version:"
    echo "    https://github.com/offsidebit/open-striker-2/tree/$version"
    [ $system = linux ] || echo "The licenses of the libraries that come with it are in the folder licenses."
} > "$out/READ ME FIRST.txt"

case $system in
    linux)
        cp build/vs2 build/vs2-launcher "$out/"
        strip "$out/vs2" "$out/vs2-launcher" ;;
    macos)
        cp build/vs2 build/vs2-launcher "$out/"
        # Homebrew's SDL2 may be a layer over SDL3, which it loads by name from its own folder.
        extra=()
        if otool -L build/vs2 | grep -q sdl2-compat || [ -d "$(brew --prefix)/opt/sdl2-compat" ]; then
            mkdir -p "$out/libs"
            cp "$(brew --prefix sdl3)/lib/libSDL3.0.dylib" "$out/libs/"
            chmod u+w "$out/libs/libSDL3.0.dylib"
            extra=(-x "$out/libs/libSDL3.0.dylib")
        fi
        dylibbundler -of -cd -b -x "$out/vs2" -x "$out/vs2-launcher" ${extra[@]+"${extra[@]}"} \
                     -d "$out/libs" -p @executable_path/libs/
        for program in "$out/vs2" "$out/vs2-launcher" "$out"/libs/*.dylib; do codesign --force --sign - "$program"; done
        if otool -L "$out/vs2" "$out/vs2-launcher" "$out"/libs/*.dylib | grep -E '^[[:space:]]+(/opt/homebrew|/usr/local)'; then
            echo "a library is still taken from Homebrew" >&2; exit 1
        fi
        mkdir "$out/licenses"
        for library in "$out"/libs/*.dylib; do
            file="$(find -L "$(brew --prefix)/opt" -maxdepth 3 -name "$(basename "$library")" 2>/dev/null | head -1)"
            [ -n "$file" ] || { echo "no package found for $library" >&2; exit 1; }
            package="$(cd "$(dirname "$file")/.." && pwd -P)"          # .../Cellar/<package>/<version>
            formula="$(basename "$(dirname "$package")")"
            mkdir -p "$out/licenses/$formula"
            find "$package" -maxdepth 1 \( -iname 'licen*' -o -iname 'copying*' -o -iname 'copyright*' \) \
                 -exec cp -R {} "$out/licenses/$formula/" \;
            brew info "$formula" | head -12 > "$out/licenses/$formula/package.txt"
        done ;;
    windows)
        cp build/vs2.exe build/vs2-launcher.exe build/*.dll "$out/"
        strip "$out/vs2.exe" "$out/vs2-launcher.exe"
        mkdir "$out/licenses"
        for library in build/*.dll; do pacman -Qqo "$MINGW_PREFIX/bin/$(basename "$library")"; done | sort -u |
        while read -r package; do
            short="${package#"$MINGW_PACKAGE_PREFIX"-}"
            mkdir -p "$out/licenses/$short"
            pacman -Qi "$package" > "$out/licenses/$short/package.txt"
            { pacman -Qlq "$package" | grep '/share/licenses/.*[^/]$' || true; } |
            while read -r file; do cp "$file" "$out/licenses/$short/"; done
        done ;;
esac

cd dist
if [ $system = windows ]; then zip -qr "$name.zip" "$name"; else tar czf "$name.tar.gz" "$name"; fi
ls -l "$name".*
