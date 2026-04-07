#!/usr/bin/env bash
set -eu

root_dir="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$root_dir"

tmp_list="$(mktemp)"
trap 'rm -f "$tmp_list"' EXIT

find kernel user libs utils host-tools -type f \
  \( -name '*.c' -o -name '*.h' -o -name '*.S' -o -name '*.s' \) \
  | sort > "$tmp_list"

if command -v cscope >/dev/null 2>&1; then
  cp "$tmp_list" cscope.files
  cscope -b -q -k -i cscope.files
  rm -f cscope.files
  echo "generated cscope database"
elif command -v ctags >/dev/null 2>&1; then
  ctags -L "$tmp_list"
  echo "generated tags with ctags"
else
  echo "error: neither cscope nor ctags is installed" >&2
  exit 1
fi
