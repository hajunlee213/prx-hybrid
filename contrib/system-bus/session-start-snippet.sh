#!/bin/sh
# prx-system-bus-start: start the System D-Bus in a prx guest if it does not answer yet.
# Install it as /usr/local/libexec/prx-system-bus-start (mode 755) and run it from the guest script
# that starts the desktop session, before the desktop starts (puland does this), or paste the body
# into that script (for example before `exec dbus-launch ... startxfce4`). Use it in a
# `prx login --no-root-id` session.
# A bus that is alive but did not answer in time (dbus-send timed out) keeps its socket. Only a bus whose pid
# is gone leaves stale files behind, which are removed before a new one starts. A failure must not stop the desktop.
if ! timeout 3 dbus-send --system --dest=org.freedesktop.DBus --print-reply /org/freedesktop/DBus org.freedesktop.DBus.GetId >/dev/null 2>&1; then
  busy_pid=$(cat /run/dbus/pid 2>/dev/null)
  if [ -z "$busy_pid" ] || ! kill -0 "$busy_pid" 2>/dev/null; then
    rm -f /run/dbus/pid /run/dbus/system_bus_socket
    dbus-daemon --system --fork >/dev/null 2>&1 || true
  fi
fi
