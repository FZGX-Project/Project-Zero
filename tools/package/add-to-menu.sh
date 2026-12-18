#!/bin/sh
# Adds Project Zero to the desktop's application menu (Linux play folder; HOW_TO_PLAY.txt "A menu entry"), or takes it
# away again:
#   ./add-to-menu.sh            the entry "Project Zero" with the game's icon starts the program of this folder
#   ./add-to-menu.sh --remove   removes that entry (this script's own file, nothing else)
# The entry is one file, io.github.FZGX_Project.ProjectZero.desktop, in the user's own applications folder
# ($XDG_DATA_HOME/applications, normally ~/.local/share/applications): no password, nothing outside the home folder.
# It names this folder's program and icon by their paths, so after moving the folder run the script again. Its name is
# the program's application id (src/app/main.cpp kLinuxAppId), by which the desktop matches the game's window to it.
set -eu

app_id="io.github.FZGX_Project.ProjectZero"
folder="$(cd "$(dirname "$0")" && pwd -P)"
applications="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
entry="$applications/$app_id.desktop"

# Stops the script with a message.
fail() {
  echo "add-to-menu: $*" >&2
  exit 1
}

# Tells the desktop that its applications folder changed, where it has the tool for that (most desktops notice by
# themselves).
refresh_menu() {
  if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$applications" >/dev/null 2>&1 || true
  fi
}

case "${1:-}" in
  --remove)
    if [ -f "$entry" ]; then
      rm -f "$entry"
      refresh_menu
      echo "add-to-menu: the menu entry is gone ($entry)"
    else
      echo "add-to-menu: there is no menu entry to remove ($entry)"
    fi
    exit 0
    ;;
  "") ;;
  *) fail "unknown option $1 (none adds the entry, --remove takes it away)" ;;
esac

[ -x "$folder/ProjectZero" ] || fail "no program ProjectZero in $folder (start this script from the play folder)"
# The entry quotes the folder's paths; the few characters a menu entry would have to escape are refused instead.
case "$folder" in
  *[\"\`\$\\%]*) fail "the folder's path holds one of \" \` \$ \\ %: move the folder and start the script again" ;;
esac

mkdir -p "$applications"
cat >"$entry.part" <<EOF
[Desktop Entry]
Type=Application
Name=Project Zero
GenericName=Racing game
Comment=F-Zero GX rebuilt as a native program (needs your own disc)
Exec="$folder/ProjectZero"
Path=$folder
Icon=$folder/ProjectZero.png
Terminal=false
Categories=Game;
StartupWMClass=$app_id
EOF
mv "$entry.part" "$entry"
refresh_menu
echo "add-to-menu: Project Zero is in the application menu ($entry)"
