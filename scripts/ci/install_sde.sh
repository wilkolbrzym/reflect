#!/usr/bin/env bash
set -euo pipefail

# Download and extract the pinned Intel SDE package used for AVX-512
# emulation in CI and locally. Prints the absolute path to sde64 on stdout
# and logs progress to stderr.

SDE_URL="${SDE_URL:-https://downloadmirror.intel.com/934942/sde-external-10.17.0-2026-12-02-lin.tar.xz}"
SDE_SHA256="${SDE_SHA256:-3e09681a4580a9385fb9446b949797ac2a36478aa0af6486ccab96481361035c}"
SDE_DEST="${SDE_DEST:-/tmp/sde}"

log() {
  echo "install_sde: $*" >&2
}

find_sde() {
  find "$SDE_DEST" -maxdepth 3 -type f -name sde64 -perm -u+x 2>/dev/null | head -n 1
}

export_sde_path() {
  local path="$1"
  echo "$path"
  if [[ -n "${GITHUB_ENV:-}" ]]; then
    echo "SDE64=$path" >> "$GITHUB_ENV"
  fi
}

existing="$(find_sde || true)"
if [[ -n "$existing" ]]; then
  log "using existing sde64 at $existing"
  export_sde_path "$existing"
  exit 0
fi

mkdir -p "$SDE_DEST"
archive="$SDE_DEST/sde.tar.xz"

if [[ ! -f "$archive" ]]; then
  log "downloading $SDE_URL"
  curl -fsSL --retry 5 --retry-delay 3 --retry-all-errors \
    -o "$archive" "$SDE_URL"
else
  log "reusing downloaded archive $archive"
fi

if command -v sha256sum >/dev/null 2>&1; then
  log "verifying SHA-256 checksum"
  if ! printf '%s  %s\n' "$SDE_SHA256" "$archive" | sha256sum -c - >&2; then
    log "checksum mismatch; removing $archive"
    rm -f "$archive"
    exit 1
  fi
fi

log "extracting archive into $SDE_DEST"
tar -xJf "$archive" -C "$SDE_DEST"

path="$(find_sde || true)"
if [[ -z "$path" ]]; then
  log "sde64 was not found under $SDE_DEST after extraction"
  exit 1
fi
chmod +x "$path" || true
log "installed sde64 at $path"
export_sde_path "$path"
