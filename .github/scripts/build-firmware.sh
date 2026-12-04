#!/usr/bin/env bash
# Builds every project whose showcase/project.json has a "firmware" block and
# copies the four files the web installer flashes into OUT_DIR/<slug>/.
# Run from the repository root: .github/scripts/build-firmware.sh website/public/firmware
set -euo pipefail
out="${1:?usage: build-firmware.sh OUT_DIR}"
mkdir -p "$out"
boot_app0="$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"

for manifest in */showcase/project.json; do
  dir="${manifest%%/*}"
  jq -e '.firmware' "$manifest" >/dev/null || continue
  slug=$(jq -r '.slug' "$manifest")
  env=$(jq -r '.firmware.env' "$manifest")
  version=$(jq -r '.firmware.version' "$manifest")
  # Published builds must never carry someone's Home Assistant token.
  if [ -e "$dir/src/secrets.h" ]; then
    echo "$dir/src/secrets.h exists: refusing to build an installer image with it" >&2
    exit 1
  fi
  echo "::group::$slug $version ($dir, env $env)"
  PLATFORMIO_BUILD_FLAGS="-DFW_VERSION='\"$version\"'" pio run -d "$dir" -e "$env"
  build="$dir/.pio/build/$env"
  mkdir -p "$out/$slug"
  cp "$build/bootloader.bin" "$build/partitions.bin" "$build/firmware.bin" "$boot_app0" "$out/$slug/"
  ls -l "$out/$slug"
  echo "::endgroup::"
done
