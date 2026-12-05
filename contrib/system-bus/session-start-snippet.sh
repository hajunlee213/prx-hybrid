# Start the System D-Bus if it does not answer yet. Put this in the guest script that starts the desktop
# session (for example before `exec dbus-launch ... startxfce4`), in a `prx login --no-root-id` session.
# Stale files from a killed bus are removed first. A failure must not stop the desktop.
if ! timeout 3 dbus-send --system --dest=org.freedesktop.DBus --print-reply / org.freedesktop.DBus.GetId >/dev/null 2>&1; then
  rm -f /run/dbus/pid /run/dbus/system_bus_socket
  dbus-daemon --system --fork >/dev/null 2>&1 || true
fi
# GTK4 apps (gnome-software and others): the default GL renderer showed a black window under Termux:X11.
export GSK_RENDERER=cairo
