#!/bin/bash
# Installs Zest, or updates it, on Ubuntu 24.04 or 26.04, or a Mac with macOS 14 or later.
#
#   curl -fsSL https://raw.githubusercontent.com/DisheveledDev/Zest/main/install.sh | bash
#
# It downloads the package for this machine from Zest's releases on GitHub, checks it against the release's list of checksums, and
# installs it. Your library, settings and paired devices are kept when you update. Options go after "bash -s --":
#
#   --version 0.1.0    a particular release instead of the newest
#   --from DIR         files you have already downloaded
#   --uninstall        remove the program. Your library, settings and videos stay
set -euo pipefail

say() { printf '%s\n' "$*"; }
die() { printf 'Zest was not installed: %s\n' "$*" >&2; exit 1; }
root() { if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi; }

fetch() {
  if [ -n "$FROM" ]; then cp "$FROM/$1" "$T/$1" || die "$1 is not in $FROM."
  else curl -fsSL --proto '=https' --tlsv1.2 -o "$T/$1" "$URL/$1" || die "couldn't download $1. Check your connection, and that the release exists: $REPO/releases"; fi
}
download() {
  say "Downloading $1"; fetch "$1"; fetch SHA256SUMS
  local want have
  want=$(awk -v f="$1" '$2 == f { print $1 }' "$T/SHA256SUMS")
  if command -v sha256sum >/dev/null; then have=$(sha256sum "$T/$1"); else have=$(shasum -a 256 "$T/$1"); fi
  [ -n "$want" ] && [ "$want" = "${have%% *}" ] || die "the download doesn't match its checksum. Try again."
}
# The code to finish setting up, which the server prints when it first starts. Nothing if it has been set up already.
finish() {  # finish ADDRESS COMMAND-THAT-PRINTS-THE-LOG...
  local address=$1 code= i; shift
  for i in $(seq 40); do
    if "$@" 2>/dev/null | grep -q '^Web admin: '; then break; fi
    sleep .25
  done
  code=$("$@" 2>/dev/null | awk '/^Zest is listening/ { c = "" } /^One-time setup code: / { sub(/^[^:]*: /, ""); c = $0 } END { print c }')
  say ""
  if [ -z "$code" ]; then say "Zest is installed and running. Its web admin is at https://$address:42421"; return; fi
  say "Zest is running. To finish, open https://$address:42421 and enter this code: $code"
  say "Your browser will warn you about the certificate, because the server made its own. That is expected."
}

ubuntu() {
  local version arch since
  version=$(. /etc/os-release; echo "${ID:-} ${VERSION_ID:-}")
  case $version in "ubuntu 24.04" | "ubuntu 26.04") version=${version#ubuntu } ;; *) die "this needs Ubuntu 24.04 or 26.04. On other systems you can build it: $REPO" ;; esac
  arch=$(dpkg --print-architecture)
  case $arch in amd64 | arm64) ;; *) die "there is no package for $arch." ;; esac
  if [ "$(id -u)" != 0 ]; then command -v sudo >/dev/null || die "run this as root."; say "Installing needs administrator rights, so sudo may ask for your password."; fi
  if [ -n "$REMOVE" ]; then root apt-get -qy remove zest </dev/null; say "Zest is removed. Its library and settings are still in /var/lib/zest."; return; fi
  download "zest-ubuntu-$version-$arch.deb"
  chmod 755 "$T"  # so that apt can read it
  root apt-get -q update </dev/null >/dev/null
  since=$(date +%s)
  root env DEBIAN_FRONTEND=noninteractive NEEDRESTART_MODE=l apt-get -qy install --allow-downgrades --reinstall "$T/zest-ubuntu-$version-$arch.deb" </dev/null
  finish "$(hostname -I | awk '{ print $1 }')" root journalctl -u zestd --since "@$since" --no-pager -o cat
}

mac() {
  local arch data="$HOME/Library/Application Support/Zest" logs="$HOME/Library/Logs" agent="$HOME/Library/LaunchAgents/com.zestdeck.zest.plist" me
  me=gui/$(id -u)
  [ "$(id -u)" != 0 ] || die "run this as yourself, without sudo."
  [ "$(sw_vers -productVersion | cut -d. -f1)" -ge 14 ] || die "this needs macOS 14 or later."
  if [ -n "$REMOVE" ]; then
    launchctl bootout "$me/com.zestdeck.zest" 2>/dev/null || true
    rm -rf "$agent" "$data/program"; say "Zest is removed. Its library and settings are still in $data."; return
  fi
  arch=$(uname -m)
  if [ "$(sysctl -n hw.optional.arm64 2>/dev/null || true)" = 1 ]; then arch=arm64; fi  # even from a program made for Intel
  download "zest-macos-$arch.tar.gz"
  tar xzf "$T/zest-macos-$arch.tar.gz" -C "$T"
  launchctl bootout "$me/com.zestdeck.zest" 2>/dev/null || true
  mkdir -p "$data/program" "$logs" "$(dirname "$agent")"; chmod 700 "$data"
  mv -f "$T/zest/zestd" "$T/zest/LICENCES.txt" "$data/program/"
  if [ ! -e "$agent" ]; then sed "s|@DATA@|$data|g; s|@LOGS@|$logs|g" "$T/zest/com.zestdeck.zest.plist" > "$agent"; fi  # yours is kept, with any options you added
  : > "$logs/Zest.log"; chmod 600 "$logs/Zest.log"
  # The one just stopped can take a moment to go.
  for i in $(seq 20); do if launchctl bootstrap "$me" "$agent" 2>/dev/null; then break; fi; [ "$i" -lt 20 ] || die "macOS wouldn't start it. Try: launchctl bootstrap $me \"$agent\""; sleep .5; done
  finish localhost cat "$logs/Zest.log"
  command -v ffmpeg >/dev/null || say "To convert videos that can't play, install FFmpeg as well: brew install ffmpeg"
}

main() {
  REPO=https://github.com/DisheveledDev/Zest VERSION= FROM= REMOVE=
  while [ $# -gt 0 ]; do
    case $1 in
      --version) VERSION=${2:?--version needs a number, such as 0.1.0}; shift 2 ;;
      --from) FROM=$(cd "${2:?--from needs a folder}" && pwd); shift 2 ;;
      --uninstall) REMOVE=yes; shift ;;
      *) die "unknown option $1" ;;
    esac
  done
  if [ -n "$VERSION" ]; then URL=$REPO/releases/download/v${VERSION#v}; else URL=$REPO/releases/latest/download; fi
  T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
  case $(uname -s) in
    Linux) ubuntu ;;
    Darwin) mac ;;
    *) die "this works on Ubuntu and macOS." ;;
  esac
}
main "$@"  # on the last line, so that half a download does nothing
