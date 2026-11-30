#!/bin/sh
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
for arg do
    shift
    if [ -e "$arg" ]; then arg=$(realpath "$arg"); fi
    set -- "$@" "$arg"
done
cd "$dir"
export LD_LIBRARY_PATH="$dir/libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export KO_MULTIUSER=1
while :; do
    status=0
    ./luajit reader.lua "$@" || status=$?
    [ "$status" -eq 85 ] || exit "$status"
    set --
done
