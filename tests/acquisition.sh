#!/usr/bin/env bash
set -euo pipefail
root=$1 work=$2
cmake "-DKNURL_CHECK_PATH=$work" -P "$root/cmake/OwnedPaths.cmake"
source "$root/scripts/lifecycle/cpkt-archive-cache.sh"
rm -rf -- "$work"
mkdir -p "$work/input"
printf 'small archive fixture\n' >"$work/input/data"
tar -czf "$work/archive.tar.gz" -C "$work/input" data
: >"$work/requests"
python3 "$root/tests/fixtures/archive-origin.py" "$work" >"$work/origin.log" 2>&1 &
origin=$!
trap 'kill "$origin" 2>/dev/null || :; wait "$origin" 2>/dev/null || :' EXIT
for ((attempt = 0; attempt < 100; attempt++)); do
  [[ ! -s "$work/port" ]] || break
  sleep 0.05
done
[[ -s "$work/port" ]] || { cat "$work/origin.log" >&2; exit 1; }
url="http://127.0.0.1:$(cat "$work/port")"
digest=$(cpkt_cached_archive_sha256 "$work/archive.tar.gz")
cache="$work/cache"
destination="$cache/archives/sha256/$digest/archive.tar.gz"
requests() {
  local count
  count=$(wc -l <"$work/requests")
  [[ $count -eq $1 ]] || { printf 'Expected %s requests, got %s\n' "$1" "$count" >&2; exit 1; }
}
acquire() {
  cmake "-DURL=$1" "-DSHA256=$2" "-DCACHE=$cache" -P "$root/cmake/AcquireArchive.cmake"
}
requests 0
actual=$(acquire "$url/archive.tar.gz" "$digest")
[[ "$actual" == "$destination" ]]
cmp "$work/archive.tar.gz" "$destination"
requests 1
actual=$(acquire "$url/archive.tar.gz" "$digest")
[[ "$actual" == "$destination" ]]
requests 1
renamed="${destination%/*}/renamed.tar.gz"
mv "$destination" "$renamed"
actual=$(acquire "$url/archive.tar.gz" "$digest")
[[ "$actual" == "$renamed" && ! -e "$destination" ]]
requests 1
rm "$renamed"
printf 'corrupt\n' >"$destination"
acquire "$url/archive.tar.gz" "$digest"
cmp "$work/archive.tar.gz" "$destination"
requests 2
bad=0000000000000000000000000000000000000000000000000000000000000000
reject() {
  if acquire "$url/$1" "$bad" >"$work/rejected.log" 2>&1; then
    printf 'Acquisition unexpectedly accepted %s\n' "$1" >&2; exit 1
  fi
  [[ -z $(find "$cache/archives/sha256/$bad" -type f -print -quit) ]] || {
    printf 'Failed acquisition left archive or temporary bytes\n' >&2; exit 1;
  }
}
reject archive.tar.gz
requests 3
reject missing.tar.gz
requests 4
reject truncated.tar.gz
printf 'borrowed archive\n' >"$work/borrowed"
rm "$destination"
ln -s "$work/borrowed" "$destination"
before=$(wc -l <"$work/requests")
if acquire "$url/archive.tar.gz" "$digest" >"$work/rejected.log" 2>&1; then
  printf 'Symlinked archive was accepted\n' >&2; exit 1
fi
[[ -L "$destination" && $(cat "$work/borrowed") == 'borrowed archive' ]]
requests "$before"
printf 'Archive acquisition: miss, zero-request hits, corruption and failure cleanup passed\n'
