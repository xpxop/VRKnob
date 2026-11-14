#!/usr/bin/env bash
# Build everything: Linux debug + unit tests, then both release plugins into dist/VRKnob/.
# Usage: ./build.sh [dev|linux|windows|all]   (default: all)
set -euo pipefail
cd "$(dirname "$0")"

what="${1:-all}"
case "$what" in
  dev)     cmake --workflow --preset dev ;;
  linux)   cmake --workflow --preset linux-release ;;
  windows) cmake --workflow --preset windows-release ;;
  all)
    cmake --workflow --preset dev
    cmake --workflow --preset linux-release
    cmake --workflow --preset windows-release
    ;;
  *) echo "usage: $0 [dev|linux|windows|all]" >&2; exit 1 ;;
esac

if [[ -d dist/VRKnob ]]; then
  rm -rf dist/VRKnob/sim-tests && cp -r sim-tests dist/VRKnob/sim-tests
  mkdir -p dist/VRKnob/profiles && cp profiles/*.json profiles/README.md dist/VRKnob/profiles/
  echo
  echo "Staged plugin (copy this folder to X-Plane 12/Resources/plugins/):"
  find dist/VRKnob -type f | sort
fi
