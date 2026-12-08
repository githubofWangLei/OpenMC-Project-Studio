#!/usr/bin/env bash
# Run inside the conda-forge SDK described in the Unix release workflow.
set -euo pipefail
source_root="$(cd "$(dirname "$0")/.." && pwd)"
: "${CONDA_PREFIX:?Activate the Studio SDK environment before building}"
build_dir="${STUDIO_BUILD_DIR:-$source_root/build-unix}"
output_dir="${STUDIO_RELEASE_DIR:-$source_root/release-out/artifacts}"
cmake -S "$source_root" -B "$build_dir" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$CONDA_PREFIX" \
  -DBUILD_TESTING="${STUDIO_BUILD_TESTS:-OFF}" -DSTUDIO_PUBLIC_TESTS_ONLY=ON
cmake --build "$build_dir" --parallel "${STUDIO_BUILD_JOBS:-3}"
if [[ "${STUDIO_BUILD_TESTS:-OFF}" == ON ]]; then
  ctest --test-dir "$build_dir" --output-on-failure
fi
python3 "$source_root/scripts/package_unix.py" --source "$source_root" \
  --build "$build_dir" --prefix "$CONDA_PREFIX" --output "$output_dir"
