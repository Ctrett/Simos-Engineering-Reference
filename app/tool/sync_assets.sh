#!/bin/sh
# Copies the built-in layouts from spec/layouts into the app bundle.
# Run from anywhere; re-run whenever spec/layouts changes.
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
rm -f "$HERE/assets/layouts/"*.json
cp "$HERE/../spec/layouts/"*.json "$HERE/assets/layouts/"
ls "$HERE/assets/layouts/" | sed 's/^/  assets\/layouts\//'
