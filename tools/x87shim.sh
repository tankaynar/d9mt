#!/bin/zsh
# Make rosettax87_jit actually apply to a Wine (CrossOver) Windows process.
#
# CrossOver starts every Windows process by exec'ing a hard link of wine-preloader named after the exe, in
# $TMPDIR/winetemp-<inode>-<size>-<mtime>-<mtime_nsec>/ (ntdll.so: "/winetemp-%llu-%llu-%lu-%lu/"). Launching
# runtime_loader around `wine` only patched the start.exe stub process, never the game (measured: identical x87 speed
# with and without it). This replaces that link for the given exe names with a shim that exec's runtime_loader in
# place (same pid) on a real copy of the preloader named like the exe, so the process name stays the same.
# ntdll keeps existing entries, so the shim survives; the folder is in $TMPDIR, so run this before every launch.
#
#   x87shim.sh install <wine dir> <exe name>...    (e.g. ".../SharedSupport/wine" gta_sa.exe)
#   x87shim.sh uninstall <wine dir> <exe name>...  (back to the plain hard link)
set -e
mode=$1 wine=$2; shift 2
loader="$HOME/rosettax87_jit/build/bin/runtime_loader"
pre="$wine/bin/wine-preloader"
# the per-user temp dir Wine uses; ask macOS rather than trust $TMPDIR (Dock/launchd launches may not set it)
tmp="$(/usr/bin/getconf DARWIN_USER_TEMP_DIR 2>/dev/null)"; [[ -n "$tmp" ]] || tmp="${TMPDIR:-/tmp}"; tmp="${tmp%/}"
dir="$tmp/winetemp-$(stat -f '%i-%z-%m' "$pre")-0"
mkdir -p "$dir" "$wine/x87real"
for exe in "$@"; do
  rm -f "$dir/$exe"
  if [[ $mode == install ]]; then
    [[ -x "$loader" ]] || { echo "x87shim: $loader missing - leaving $exe unshimmed"; ln "$pre" "$dir/$exe"; continue; }
    cmp -s "$pre" "$wine/x87real/$exe" || cp -p "$pre" "$wine/x87real/$exe"
    printf '#!/bin/sh\n# x87shim.sh: run this Windows process under rosettax87_jit (same pid)\nexec "%s" "%s" "$@"\n' \
      "$loader" "$wine/x87real/$exe" > "$dir/$exe"
    chmod +x "$dir/$exe"
  else
    ln "$pre" "$dir/$exe"
  fi
done
