#!/usr/bin/env bash
# Builds the WebAssembly demos and stages the GitHub Pages site.
# Used by local builds (`nix develop .#web -c ./tools/build-web.sh`) and by CI.
#
# Optional environment: CELG_WEB_BUILD_DIR (build/web), CELG_WEB_DIST_DIR (dist),
# CELG_WEB_FETCH_DIR (build/web-deps), CELG_WEB_MONO_FONT, CELG_WEB_PROP_FONT.
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."

BUILD_DIR="${CELG_WEB_BUILD_DIR:-build/web}"
DIST_DIR="${CELG_WEB_DIST_DIR:-dist}"
FETCH_DIR="${CELG_WEB_FETCH_DIR:-build/web-deps}"
[[ "$FETCH_DIR" = /* ]] || FETCH_DIR="$PWD/$FETCH_DIR"

if ! command -v emcc >/dev/null || ! command -v emcmake >/dev/null; then
    echo "error: emcc/emcmake not found; run inside 'nix develop .#web' or an emsdk shell" >&2
    exit 1
fi

# The Nix package ships its cache in the read-only store. Seed a writable copy so
# that emcc can take its lock and build any missing system libraries.
emcc_path="$(command -v emcc)"
if [[ -z "${EM_CACHE:-}" && "$emcc_path" == /nix/store/* ]]; then
    case "$BUILD_DIR" in
        /*) EM_CACHE="$BUILD_DIR/emcache" ;;
        *) EM_CACHE="$PWD/$BUILD_DIR/emcache" ;;
    esac
    export EM_CACHE
    seed="${emcc_path%/bin/emcc}/share/emscripten/cache"
    if [[ ! -d "$EM_CACHE" && -d "$seed" ]]; then
        mkdir -p "$(dirname "$EM_CACHE")"
        rm -rf "$EM_CACHE.tmp"
        cp -R "$seed" "$EM_CACHE.tmp"
        chmod -R u+w "$EM_CACHE.tmp"
        mv "$EM_CACHE.tmp" "$EM_CACHE"
    fi
    mkdir -p "$EM_CACHE"
fi

cmake_args=(
    -G Ninja
    -DCMAKE_BUILD_TYPE=Release
    -DCELG_BUILD_TESTS=OFF
    -DCELG_BUILD_EXAMPLES=ON
    -DCELG_WARNINGS_AS_ERRORS=ON
    "-DFETCHCONTENT_BASE_DIR=$FETCH_DIR"
)
if [[ -n "${CELG_WEB_MONO_FONT:-}" ]]; then
    cmake_args+=("-DCELG_WEB_MONO_FONT=$CELG_WEB_MONO_FONT")
fi
if [[ -n "${CELG_WEB_PROP_FONT:-}" ]]; then
    cmake_args+=("-DCELG_WEB_PROP_FONT=$CELG_WEB_PROP_FONT")
fi

emcmake cmake -S . -B "$BUILD_DIR" "${cmake_args[@]}"
cmake --build "$BUILD_DIR"

mkdir -p "$DIST_DIR/roguelike" "$DIST_DIR/console_ui"
touch "$DIST_DIR/.nojekyll"
cp web/index.html web/style.css web/LICENSES-FONTS.txt "$DIST_DIR/"
staged=(.nojekyll index.html style.css LICENSES-FONTS.txt)
for demo in roguelike console_ui; do
    for ext in html js wasm data; do
        cp "$BUILD_DIR/examples/$demo/index.$ext" "$DIST_DIR/$demo/"
        staged+=("$demo/index.$ext")
    done
done

echo "Staged in $DIST_DIR:"
for file in "${staged[@]}"; do
    path="$DIST_DIR/$file"
    if [[ "$file" == .nojekyll ]]; then
        [[ -f "$path" ]] || { echo "error: missing $path" >&2; exit 1; }
    else
        [[ -s "$path" ]] || { echo "error: missing or empty $path" >&2; exit 1; }
    fi
    printf '%10d  %s\n' "$(wc -c <"$path")" "$file"
done
