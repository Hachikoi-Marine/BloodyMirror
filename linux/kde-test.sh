#!/bin/sh
# Inside `dbus-run-session`, as an ordinary user: starts a real Plasma compositor without a monitor,
# with its portal, and runs the test there. kde-test.sh PROGRAM OUT_FOLDER
set -u
cd "$(dirname "$0")/.."
mkdir -p "$2"
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/tmp/run-$(id -u)} XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland KDE_FULL_SESSION=true KDE_SESSION_VERSION=6 QT_QPA_PLATFORM=wayland
# Plasma normally logs to the system journal, and checks who asks against installed programs.
export QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_RULES="kwin*.debug=true;xdp*.debug=true;*kpipewire*.debug=true" KWIN_WAYLAND_NO_PERMISSION_CHECKS=1 KWIN_COMPOSE=O2
mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
pipewire > "$2/pipewire.txt" 2>&1 &
sleep 1; wireplumber > "$2/wireplumber.txt" 2>&1 &
kwin_wayland --virtual --width 1280 --height 720 --no-lockscreen --socket wayland-test > "$2/kwin.txt" 2>&1 &
sleep 5
# Mesa's helper that picks a graphics card crashes on the pretend one that this runs on.
export NODEVICE_SELECT=1
export WAYLAND_DISPLAY=wayland-test
dbus-update-activation-environment WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE XDG_RUNTIME_DIR KDE_FULL_SESSION KDE_SESSION_VERSION QT_QPA_PLATFORM
/usr/lib/xdg-permission-store > "$2/store.txt" 2>&1 &
/usr/lib/xdg-desktop-portal-kde > "$2/portal-kde.txt" 2>&1 &
sleep 3
/usr/lib/xdg-desktop-portal -v > "$2/portal.txt" 2>&1 &
sleep 3
# Nobody is here to click Allow, so say yes beforehand, the way Plasma lets an administrator do it.
for what in remote-desktop screencast; do
    gdbus call --session -d org.freedesktop.impl.portal.PermissionStore -o /org/freedesktop/impl/portal/PermissionStore -m org.freedesktop.impl.portal.PermissionStore.SetPermission kde-authorized true $what "" "['yes']"
done
python3 linux/test.py "$1" "$2" kde
result=$?
kill $(jobs -p) 2>/dev/null
exit $result
