#!/usr/bin/env bash
# A build can outlive sccache's idle timer. Publishing also stops it before the statistics step.
set -euo pipefail

if output=$(sccache --stop-server 2>&1); then
    printf '%s\n' "$output"
else
    status=$?
    if [[ $status == 2 && "$output" == *"couldn't connect to server"*"(os error 10061)"* ]]; then
        echo 'The Windows compiler cache server is already stopped.'
        exit 0
    fi
    printf '%s\n' "$output" >&2
    exit "$status"
fi
