#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CC:-cc} -std=c11 -O2 -Wall -Werror -fsanitize=address,undefined \
    -I tools/gpu-compare tests/pica_scanout/check.c -o "$scratch/check"
"$scratch/check"
