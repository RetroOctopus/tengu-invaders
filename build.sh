#!/usr/bin/env sh
# Requires Espressif's Xtensa ESP32-S3 GCC cross-compiler, esp-15.2.0_20251204.
#   sh build.sh           tengu_invaders.elf: run from the SD card on the stock firmware
#   sh build.sh builtin   tengu_invaders_builtin.elf: built into the badge firmware, saving
#                         through the firmware's badge_save_read / badge_save_write
set -eu
cd "$(dirname "$0")"
tool_prefix="${XTENSA_PREFIX:-xtensa-esp32s3-elf-}"
name=tengu_invaders
extra=""
if [ "${1:-}" = builtin ]; then
    name=tengu_invaders_builtin
    extra="-DBADGE_SAVE_API"
fi
mkdir -p build
# source/text_pad.S must stay LAST: it rounds .text up to a multiple of 4 bytes.
# shellcheck disable=SC2086
"${tool_prefix}gcc" -std=c99 -Os -Wall -Wextra -Werror -mlongcalls $extra \
    -ffreestanding -fno-builtin -fno-stack-protector -fno-jump-tables -fno-tree-loop-distribute-patterns \
    -nostartfiles -nostdlib -fPIC -shared -e app_main \
    -fdata-sections -ffunction-sections -Wl,--gc-sections \
    -fvisibility=hidden -Wl,--strip-all -Wl,--strip-debug \
    -Wl,--strip-discarded -Wl,-u,invader_text_pad \
    source/tengu_invaders.c source/text_pad.S \
    -o "build/$name.unstripped.elf"
"${tool_prefix}strip" --strip-unneeded \
    --remove-section=.comment --remove-section=.dynamic \
    --remove-section=.got.loc --remove-section=.xt.lit \
    --remove-section=.xt.prop --remove-section=.xtensa.info \
    -o "$name.elf" "build/$name.unstripped.elf"
text_size=$("${tool_prefix}size" -A "$name.elf" | awk '$1==".text"{print $2}')
if [ $((text_size % 4)) -ne 0 ]; then
    rm -f "$name.elf"
    echo "ERROR: .text is $text_size bytes, not a multiple of 4. Do not run this ELF." >&2
    exit 1
fi
printf 'Built %s.elf (.text = %s bytes, word-aligned)\n' "$name" "$text_size"
