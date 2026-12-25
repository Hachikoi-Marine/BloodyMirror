#!/bin/sh
# Checks, tests and builds the Linux program: linux/build.sh OUT_FILE. The parts shared with Windows
# are copied next to the Linux ones, because Blood keeps one package in one folder.
set -eu
cd "$(dirname "$0")/.."
out=$(realpath -m "${1:-build/bloodymirror}")
rm -rf build/linux && mkdir -p build/linux/app "$(dirname "$out")"
for f in about secure secure_tests wire share settings style; do cp "app/$f.blood" build/linux/app/; done
cp linux/app/* build/linux/app/
cp -r pkg build/linux/pkg
cp workspace.blood build/linux/
cd build/linux
blood check
[ -n "${SKIP_TESTS:-}" ] || blood test bloodymirror
blood build bloodymirror.main -o "$out" ${BLOOD_TARGET:+--target "$BLOOD_TARGET"}
