#!/usr/bin/env bash
#
# Select the active Anbernic H700 device tree (dtb.img) on either:
#   - a mounted ROMAKASE FAT32 partition directory, or
#   - a raw romakase-h700.img disk image (using mtools, no mount required).
#
# Usage:
#   ./scripts/select-h700-board.sh --list
#   ./scripts/select-h700-board.sh <board-id> <romakase-mount-dir | romakase-h700.img>
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BOARDS_TSV="$ROOT/config/h700/boards.tsv"
BOOT_OFFSET_BYTES=$((4 * 1024 * 1024)) # Partition 1 starts at 4 MiB in build-h700.sh

usage() {
  cat <<'EOF'
Usage:
  ./scripts/select-h700-board.sh --list
  ./scripts/select-h700-board.sh <board-id> <romakase-mount-dir | romakase-h700.img>

Examples:
  ./scripts/select-h700-board.sh rg35xx-h /run/media/$USER/ROMAKASE
  ./scripts/select-h700-board.sh rg40xx-h out/h700/romakase-h700.img
EOF
  ram_note
}

ram_note() {
  echo "Board selection changes only dtb.img. Choose the image by RAM type:" >&2
  echo "  LPDDR4: romakase-h700.img.zst    LPDDR3: romakase-h700-lpddr3.img.zst" >&2
}

list_boards() {
  printf '%-18s %-48s %-6s %s\n' "BOARD ID" "DTB FILE" "ASPECT" "MODEL"
  awk -F'\t' '!/^#/ && NF >= 5 { printf "%-18s %-48s %-6s %s\n", $1, $2, $3, $5 }' "$BOARDS_TSV"
}

if [[ "${1:-}" == "--list" || "${1:-}" == "-l" ]]; then
  ram_note
  list_boards
  exit 0
fi

if (($# != 2)); then
  usage >&2
  exit 1
fi

BOARD="$1"
TARGET="$2"

DTB="$(awk -F'\t' -v b="$BOARD" '$1 == b { print $2; exit }' "$BOARDS_TSV")"
[[ -n "$DTB" ]] || { echo "select-h700-board: unknown board '$BOARD' (run --list)" >&2; exit 1; }

if [[ -d "$TARGET" ]]; then
  SRC="$TARGET/dtbs/$DTB"
  [[ -f "$SRC" ]] || { echo "select-h700-board: missing $SRC" >&2; exit 1; }
  cp "$SRC" "$TARGET/dtb.img"
  sync
  echo "select-h700-board: set $TARGET/dtb.img -> $DTB ($BOARD)"
elif [[ -f "$TARGET" ]]; then
  command -v mcopy >/dev/null || { echo "select-h700-board: mtools (mcopy) is required to edit .img files" >&2; exit 1; }
  TMP="$(mktemp)"
  trap 'rm -f "$TMP"' EXIT
  export MTOOLS_SKIP_CHECK=1
  mcopy -o -i "${TARGET}@@${BOOT_OFFSET_BYTES}" "::/dtbs/$DTB" "$TMP"
  mcopy -o -i "${TARGET}@@${BOOT_OFFSET_BYTES}" "$TMP" ::/dtb.img
  mcopy -i "${TARGET}@@${BOOT_OFFSET_BYTES}" ::/dtb.img - | cmp - "$TMP"
  echo "select-h700-board: set dtb.img inside $TARGET -> $DTB ($BOARD)"
else
  echo "select-h700-board: target not found: $TARGET" >&2
  exit 1
fi
ram_note
