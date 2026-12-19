#!/bin/sh
# Wait for the real product to finish startup before requesting a graceful shutdown.
set -eu

engine=$1
mode=$2
shift 2
directory=$(mktemp -d)
product=
cleanup() {
    if [ -n "$product" ]; then
        kill -KILL "$product" 2>/dev/null || true
        wait "$product" 2>/dev/null || true
    fi
    rm -f "$directory/output"
    rmdir "$directory"
}
trap cleanup EXIT
mkfifo "$directory/output"
"$engine" --run-network-product "$mode" 10000 "$@" >"$directory/output" &
product=$!
{
    IFS= read -r ready
    [ "$ready" = "network product started" ]
    kill -TERM "$product"
    kill -INT "$product"
    output=$(cat)
} <"$directory/output"
wait "$product"
product=
if [ "$output" != "network product stopped in mode $mode" ]; then
    printf 'Unexpected product shutdown output: %s\n' "$output" >&2
    exit 1
fi
