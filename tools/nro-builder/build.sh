#!/bin/sh
set -e

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
preset=Release
send=

for arg in "$@"; do
    case "$arg" in
        --send) send=1 ;;
        *) preset=$arg ;;
    esac
done

image=nox-builder
cache=${XDG_CACHE_HOME:-$HOME/.cache}/nox-ccache
mkdir -p "$cache"

docker build -t "$image" "$here"

in_image() {
    docker run --rm \
        -v "$root":/src -v "$cache":/ccache -w /src \
        "$image" sh -c "$1"
}

configure="cmake --preset $preset -DFETCHCONTENT_UPDATES_DISCONNECTED"
compile="cmake --build --preset $preset --parallel \$(nproc)"

pristine_deps() {
    for src in "$root/build/$preset"/_deps/*-src; do
        [ -d "$src/.git" ] || continue
        git -C "$src" reset --hard -q
        git -C "$src" clean -qfd
    done
}

if [ ! -f "$root/build/$preset/build.ninja" ]; then
    in_image "$configure=ON"
fi

if ! in_image "$compile"; then
    echo "Retrying with dependency updates connected..." >&2
    pristine_deps
    in_image "$configure=OFF && $compile"
    pristine_deps
    in_image "$configure=ON"
fi

nro="$root/build/$preset/nox.nro"
echo "Built $nro"

if [ -n "$send" ]; then
    nxlink -s "$nro"
fi
