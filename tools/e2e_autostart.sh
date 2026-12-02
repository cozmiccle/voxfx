#!/usr/bin/env bash
# "Start at login" + single-instance + clean shutdown, with the packaged build in a
# throwaway home and PipeWire session:
#   1. first launch can show the start-at-login question (screenshot)
#   2. install.sh and the app keep the autostart entry pointing at the installed copy,
#      and the entry passes desktop-file-validate
#   3. SIGTERM (what logout sends) quits cleanly and saves settings
#   4. running the entry's Exec line like the desktop does starts voxfx in tray mode
#   5. a second --tray launch exits at once (no second copy, no window); a normal
#      second launch just brings the running one up
#
# Usage: tools/e2e_autostart.sh dist/voxfx-<version>-linux-x86_64.tar.gz [screenshot.png]
set -uo pipefail
TARBALL=$(realpath "$1")
SHOT=$(realpath -m "${2:-voxfx-autostart-prompt.png}")
WORK=$(mktemp -d)   # short path: unix socket paths are limited to 108 characters
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/home/.config/autostart" && mkdir -m 700 "$WORK/run"
export HOME="$WORK/home" XDG_CONFIG_HOME="$WORK/home/.config" XDG_DATA_HOME="$WORK/home/.local/share"
export XDG_RUNTIME_DIR="$WORK/run" WORK SHOT
ENTRY="$XDG_CONFIG_HOME/autostart/voxfx.desktop"
export ENTRY

tar -C "$WORK" -xzf "$TARBALL"
DIR=$(ls -d "$WORK"/voxfx-*/)
sh "$DIR/install.sh" >/dev/null

session() {
    fail=0
    check() { if eval "$2"; then echo "  ok   $1"; else echo "  FAIL $1"; fail=1; fi; }
    pipewire >/dev/null 2>&1 &
    sleep 0.8
    wireplumber >/dev/null 2>&1 &
    sleep 1.2
    V="$HOME/.local/opt/voxfx/voxfx"
    nodes() { pw-cli ls Node 2>/dev/null | grep -c '"voxfx_mic"'; }

    # 1. First launch, no entry yet: capture the question.
    QT_QPA_PLATFORM=offscreen VOXFX_DEV=1 timeout 30 "$V" > "$WORK/a.log" 2>&1 &
    A=$!
    sleep 2.5
    check "app running (ctl answers)" '[ "$(timeout 5 "$V" ctl list >/dev/null 2>&1; echo $?)" = 0 ]'
    timeout 5 "$V" ctl dev-screenshot "autostart:$SHOT" >/dev/null
    sleep 0.8
    check "start-at-login question captured" '[ -s "$SHOT" ]'

    # 3. SIGTERM -> clean quit that saves settings.
    timeout 5 "$V" ctl preset deep >/dev/null
    kill -TERM $A
    s=$(date +%s%N); wait $A; rc=$?
    check "SIGTERM: quit within 3 s (rc $rc)" '[ $(( ($(date +%s%N) - s) / 1000000 )) -lt 3000 ] && [ $rc -eq 0 ]'
    check "settings saved on SIGTERM" 'grep -q "^preset=1" "$XDG_CONFIG_HOME/voxfx/voxfx.conf"'

    # 2. A stale entry (old download folder) gets repointed by install.sh and the app.
    printf '[Desktop Entry]\nType=Application\nName=voxfx\nExec="/home/x/Desktop/old/voxfx" --tray\nIcon=voxfx\n' > "$ENTRY"
    sh "$(ls -d "$WORK"/voxfx-*/)/install.sh" >/dev/null
    check "install.sh repointed the entry" 'grep -q "^Exec=\"$HOME/.local/opt/voxfx/voxfx\" --tray$" "$ENTRY"'
    check "entry passes desktop-file-validate" 'desktop-file-validate "$ENTRY"'

    # 4. Login: run the Exec line as the desktop would.
    EXEC=$(sed -n 's/^Exec=//p' "$ENTRY")
    eval "QT_QPA_PLATFORM=offscreen timeout 30 $EXEC" > "$WORK/b.log" 2>&1 &
    B=$!
    sleep 2.5
    check "login launch running (ctl answers)" '[ "$(timeout 5 "$V" ctl list >/dev/null 2>&1; echo $?)" = 0 ]'
    check "one voxfx Mic" '[ "$(nodes)" = 1 ]'

    # 5. Second launches.
    s=$(date +%s%N); QT_QPA_PLATFORM=offscreen timeout 8 "$V" --tray; rc=$?
    ms=$(( ($(date +%s%N) - s) / 1000000 ))
    check "second --tray exits at once (rc $rc, $ms ms)" '[ $rc -eq 0 ] && [ $ms -lt 2000 ]'
    QT_QPA_PLATFORM=offscreen timeout 8 "$V"; rc=$?
    check "second normal launch hands over and exits (rc $rc)" '[ $rc -eq 0 ]'
    check "still one voxfx Mic" '[ "$(nodes)" = 1 ]'

    kill -TERM $B; wait $B
    check "login instance quit on SIGTERM" '! kill -0 $B 2>/dev/null'
    grep -hiE "error|critical" "$WORK"/a.log "$WORK"/b.log | grep -v propagateSize | head -5
    [ $fail -eq 0 ] && echo "AUTOSTART E2E PASS" || { echo "AUTOSTART E2E FAIL"; return 1; }
}
export -f session
dbus-run-session -- bash -c session 2>&1 | grep -v dbus-daemon
exit "${PIPESTATUS[0]}"
