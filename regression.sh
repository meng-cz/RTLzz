#!/usr/bin/env bash
# Run lite after each change and full before every version commit.
# See scripts/README.md for the matrix, dependencies and failure logs.
(
    cd -- "$(dirname -- "${BASH_SOURCE[0]}")" || exit 1
    exec python3 scripts/regression.py "$@"
)
