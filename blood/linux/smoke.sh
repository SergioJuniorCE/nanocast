#!/bin/sh
# Run under a private X display and D-Bus session; see .github/workflows/build.yml.
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export XDG_DATA_HOME="$tmp" GTK_A11Y=none GSK_RENDERER=cairo GDK_BACKEND=x11
mkdir "$tmp/applications"
for name in Alpha Beta; do
    cat >"$tmp/applications/$name.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=NanoFixture $name
Exec=/usr/bin/touch $tmp/$name
EOF
done

open_palette() {
    "$1" &
    pid=$!
    window=$(xdotool search --sync --onlyvisible --name '^NanoCast$' | head -1)
    xdotool windowfocus --sync "$window"
}

open_palette "$1"
xdotool type nanofixture
xdotool key Down Return
wait "$pid"
for i in $(seq 1 50); do
    [ -f "$tmp/Beta" ] && break
    sleep 0.1
done
test -f "$tmp/Beta"
test ! -f "$tmp/Alpha"

open_palette "$1"
xdotool key Escape
wait "$pid"
