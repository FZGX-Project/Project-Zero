#!/usr/bin/env bash
# Makes the Linux build's tools on a machine whose system cannot take them, such as the Steam Deck (SteamOS keeps its
# system read-only and replaces it at every update): an Ubuntu 24.04 container made with distrobox (SteamOS 3.5 and
# newer have distrobox and podman), which shares the home folder with the machine, then the pinned tools of
# tools/ci/fetch_tools_linux.sh built inside it (docs/BUILDING.md "Linux"):
#   bash tools/ci/setup_distrobox.sh [--name <container>] <cache folder> <tools folder>
# <container> defaults to pz-build. The container, the packages it gets (those of docs/BUILDING.md "Linux" and Mesa's
# Vulkan drivers) and the two folders (under the home folder, so a system update keeps them) are made once; running
# the script again only checks them. Then build and test inside the container, for example:
#   distrobox enter pz-build -- bash -c '. <tools folder>/tools_env.sh && cmake --preset linux-clang \
#     -DCMAKE_PREFIX_PATH="$SDL3_ROOT" && cmake --build --preset linux-clang'
# The programs it builds need only the machine's own libraries (glibc 2.39 or newer, the graphics driver) and SDL 3,
# so they also start outside the container with LD_LIBRARY_PATH naming <tools folder>/sdl3/lib. The script removes
# nothing. Over SSH, start long runs as a user unit (systemd-run --user --unit=<name> bash -c '...'): SteamOS ends
# nohup / setsid jobs with the session. Two distrobox enter at once on a stopped container can fail (its .fifo file):
# run the second again.
set -uo pipefail
name=pz-build
if [ "${1:-}" = "--name" ] && [ $# -ge 2 ]; then
  name="$2"
  shift 2
fi
if [ $# -ne 2 ]; then
  sed -n '2,/^set -uo pipefail$/{/^set -uo/!s/^# \{0,1\}//p}' "$0"
  exit 2
fi
here="$(cd "$(dirname "$0")" && pwd)"
fail() {
  echo "setup_distrobox: FAILED: $*"
  exit 1
}
say() {
  echo "setup_distrobox: $*"
}
command -v distrobox > /dev/null || fail "no distrobox on PATH (SteamOS 3.5 or newer has it)"
mkdir -p "$1" "$2" || fail "cannot make the folders"
cache="$(cd "$1" && pwd)"
tools="$(cd "$2" && pwd)"
case "$cache/:$tools/:$here/" in
  "$HOME"/*:"$HOME"/*:"$HOME"/*) ;;
  *) fail "the folders and the repository must be under the home folder $HOME (the container sees only that)" ;;
esac

if ! distrobox list --no-color 2> /dev/null | awk -F'|' '{gsub(/ /, "", $2); print $2}' | grep -qx "$name"; then
  say "making the container $name (Ubuntu 24.04)"
  distrobox create --yes --name "$name" --image docker.io/library/ubuntu:24.04 || fail "distrobox create"
fi

packages=(
  build-essential clang pkg-config git python3 curl unzip xz-utils ca-certificates libvulkan-dev glslc
  mesa-common-dev libgl-dev mesa-vulkan-drivers vulkan-tools libasound2-dev libpulse-dev libpipewire-0.3-dev
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev
  libdrm-dev libgbm-dev libegl1-mesa-dev libdbus-1-dev libibus-1.0-dev libudev-dev libwayland-dev libdecor-0-dev
  wayland-protocols
)
if ! distrobox enter "$name" -- dpkg -s "${packages[@]}" > /dev/null 2>&1; then
  say "installing the build packages in $name"
  distrobox enter "$name" -- sudo env DEBIAN_FRONTEND=noninteractive apt-get update -q ||
    fail "apt-get update in $name"
  distrobox enter "$name" -- sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y -q "${packages[@]}" ||
    fail "apt-get install in $name"
fi

distrobox enter "$name" -- bash "$here/fetch_tools_linux.sh" "$cache" "$tools" || fail "fetch_tools_linux.sh in $name"
distrobox enter "$name" -- clang --version | head -1
say "ok: distrobox enter $name, then . $tools/tools_env.sh"
