#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# Build everything: Linux debug + unit tests, then both release plugins into dist/VRKnob/.
# Usage: ./build.sh [dev|linux|windows|all|release]   (default: all)
#   release = all, then dist/VRKnob-<version>.zip (what users install) and
#             dist/VRKnob-<version>-symbols.zip (VRKnob.pdb, keep it for crash reports)
set -euo pipefail
cd "$(dirname "$0")"

what="${1:-all}"
case "$what" in
  dev)     cmake --workflow --preset dev ;;
  linux)   cmake --workflow --preset linux-release ;;
  windows) cmake --workflow --preset windows-release ;;
  all|release)
    cmake --workflow --preset dev
    cmake --workflow --preset linux-release
    cmake --workflow --preset windows-release
    ;;
  *) echo "usage: $0 [dev|linux|windows|all|release]" >&2; exit 1 ;;
esac

if [[ -d dist/VRKnob ]]; then
  rm -rf dist/VRKnob/sim-tests && cp -r sim-tests dist/VRKnob/sim-tests
  # Only community profiles are shipped; profiles/<acf>.json belong to the user.
  rm -rf dist/VRKnob/profiles
  mkdir -p dist/VRKnob/profiles/community
  cp profiles/README.md dist/VRKnob/profiles/
  cp profiles/community/*.json profiles/community/README.md dist/VRKnob/profiles/community/
  cp README.md CHANGELOG.md THIRD_PARTY_NOTICES.txt LICENSE dist/VRKnob/
  rm -rf dist/VRKnob/extras && mkdir -p dist/VRKnob/extras && cp -r extras/knobster dist/VRKnob/extras/
  echo
  echo "Staged plugin (copy this folder to X-Plane 12/Resources/plugins/):"
  find dist/VRKnob -type f | sort
fi

if [[ "$what" == release ]]; then
  version=$(sed -n 's/^#define VRKNOB_VERSION_STRING "\(.*\)"/\1/p' build/linux-release/core/generated/vrknob/version.h)
  git=$(git describe --always --dirty --abbrev=7 --exclude="*" 2>/dev/null || true)
  for f in lin_x64/VRKnob.xpl win_x64/VRKnob.xpl openxr/VRKnob_xr.dll openxr/XR_APILAYER_VRKNOB_input.json; do
    [[ -f "dist/VRKnob/$f" ]] || { echo "missing dist/VRKnob/$f" >&2; exit 1; }
  done
  # Stage from an explicit list: never ship sim-tests, symbols or files X-Plane wrote.
  stage=dist/release/VRKnob
  rm -rf dist/release
  mkdir -p "$stage/lin_x64" "$stage/win_x64" "$stage/openxr" "$stage/profiles/community"
  cp dist/VRKnob/lin_x64/VRKnob.xpl "$stage/lin_x64/"
  cp dist/VRKnob/win_x64/VRKnob.xpl "$stage/win_x64/"
  cp dist/VRKnob/openxr/VRKnob_xr.dll dist/VRKnob/openxr/XR_APILAYER_VRKNOB_input.json "$stage/openxr/"
  cp profiles/README.md "$stage/profiles/"
  cp profiles/community/*.json profiles/community/README.md "$stage/profiles/community/"
  cp README.md CHANGELOG.md THIRD_PARTY_NOTICES.txt "$stage/"
  mkdir -p "$stage/extras" && cp -r extras/knobster "$stage/extras/"
  [[ -f LICENSE ]] && cp LICENSE "$stage/"
  zip="VRKnob-$version.zip"
  rm -f "dist/$zip" "dist/VRKnob-$version-symbols.zip"
  (cd dist/release && cmake -E tar cf "../$zip" --format=zip VRKnob)
  (cd dist/VRKnob && cmake -E tar cf "../VRKnob-$version-symbols.zip" --format=zip win_x64/VRKnob.pdb openxr/VRKnob_xr.pdb)
  rm -rf dist/release
  echo
  echo "Release $version (git $git):"
  echo "  dist/$zip"
  echo "  dist/VRKnob-$version-symbols.zip (not for users; matches this build only)"
  [[ "$git" == *-dirty ]] && echo "  WARNING: built from uncommitted changes; commit, then build the release again."
  [[ -f LICENSE ]] || echo "  NOTE: no LICENSE file in the repository; the zip has none."
fi
