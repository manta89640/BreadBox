#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CC:-cc} -std=gnu11 -O2 -Wall -Werror -pthread -fsanitize=address,undefined \
  -DGPU_PICA -DUSE_ASYNC_GPU tests/gpu_async/check.c -o "$scratch/check"
"$scratch/check"
