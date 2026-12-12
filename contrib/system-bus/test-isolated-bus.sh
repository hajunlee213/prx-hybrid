# prx: isolated System D-Bus check for issue #6. Runs inside the ubuntu guest; no desktop needed:
#   prx login ubuntu --no-root-id -- sh -c "$(cat contrib/system-bus/test-isolated-bus.sh)"
# It starts private system buses under a mktemp dir and never touches /run/dbus/system_bus_socket.
# A stock-helper bus is started as a control, to show the PermissionsInvalid failure this fixes.
# Exits 0 when every check passed, 1 otherwise. Its private buses and their services are stopped at the end.
set -u
T=$(mktemp -d /tmp/dbus-iso.XXXXXX) || exit 1
PRX_HELPER=/usr/local/libexec/prx-dbus-helper
STOCK_HELPER=/usr/lib/dbus-1.0/dbus-daemon-launch-helper
OBJ=/org/freedesktop/timedate1
fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

# mkconf FILE LISTEN_SOCKET PIDFILE HELPER [local]: a system bus config like the stock system.conf, with
# the local include (system-local.conf) only when the 5th argument is "local".
mkconf() {
  # With "local" the <servicehelper> comes only from system-local.conf, so the check below proves that file works.
  helper_xml="  <servicehelper>$4</servicehelper>"
  if [ "${5:-}" = local ]; then helper_xml=""; fi
  {
    cat <<XML
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>system</type>
  <standard_system_servicedirs/>
$helper_xml
  <pidfile>$3</pidfile>
  <auth>EXTERNAL</auth>
  <listen>unix:path=$2</listen>
  <policy context="default">
    <allow user="*"/>
    <deny own="*"/>
    <deny send_type="method_call"/>
    <allow send_type="signal"/>
    <allow send_requested_reply="true" send_type="method_return"/>
    <allow send_requested_reply="true" send_type="error"/>
    <allow receive_type="method_call"/>
    <allow receive_type="method_return"/>
    <allow receive_type="error"/>
    <allow receive_type="signal"/>
    <allow send_destination="org.freedesktop.DBus" send_interface="org.freedesktop.DBus"/>
    <allow send_destination="org.freedesktop.DBus" send_interface="org.freedesktop.DBus.Introspectable"/>
    <allow send_destination="org.freedesktop.DBus" send_interface="org.freedesktop.DBus.Properties"/>
    <allow send_destination="org.freedesktop.DBus" send_interface="org.freedesktop.DBus.Peer"/>
  </policy>
  <includedir>/usr/share/dbus-1/system.d</includedir>
  <includedir>/etc/dbus-1/system.d</includedir>
XML
    if [ "${5:-}" = local ]; then
      echo '  <include ignore_missing="yes">/etc/dbus-1/system-local.conf</include>'
    fi
    echo '</busconfig>'
  } > "$1"
}

# start_bus CONF SOCKET: start dbus-daemon --fork on the config and wait for its socket
start_bus() {
  dbus-daemon --config-file="$1" --fork || return 1
  i=0
  while [ ! -S "$2" ] && [ "$i" -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
  [ -S "$2" ]
}

# sd NAME: StartServiceByName on the bus named by DBUS_SYSTEM_BUS_ADDRESS
sd() {
  timeout 40 dbus-send --system --dest=org.freedesktop.DBus --print-reply /org/freedesktop/DBus \
    org.freedesktop.DBus.StartServiceByName string:"$1" uint32:0 2>&1
}

# owner_pid NAME: pid of the connection that owns NAME on the bus named by DBUS_SYSTEM_BUS_ADDRESS
owner_pid() {
  timeout 10 dbus-send --system --dest=org.freedesktop.DBus --print-reply /org/freedesktop/DBus \
    org.freedesktop.DBus.GetConnectionUnixProcessID string:"$1" 2>/dev/null | sed -n 's/.*uint32 \([0-9][0-9]*\).*/\1/p'
}

ppid_of() { awk '/^PPid:/ {print $2}' "/proc/$1/status" 2>/dev/null; }

# is_under PID ROOT: 0 when PID is ROOT or a descendant of ROOT
is_under() {
  x=$1
  n=0
  while [ -n "$x" ] && [ "$x" -gt 1 ] && [ "$n" -lt 64 ]; do
    [ "$x" = "$2" ] && return 0
    x=$(ppid_of "$x")
    n=$((n + 1))
  done
  return 1
}

# stop_bus PIDFILE: stop the services of one private bus and the bus itself. Only processes under the bus
# (or that the bus reported as connections on this private bus) are signalled.
stop_bus() {
  root=$(cat "$1" 2>/dev/null)
  [ -n "$root" ] || return 0
  victims=""
  for p in /proc/[0-9]*; do
    pid=${p#/proc/}
    [ "$pid" = "$$" ] && continue
    if is_under "$pid" "$root"; then victims="$victims $pid"; fi
  done
  for extra in $RECORDED; do
    case " $victims " in *" $extra "*) ;; *) victims="$victims $extra" ;; esac
  done
  victims="$victims $root"
  echo "stopping private bus pid $root and: $victims"
  # shellcheck disable=SC2086
  kill -TERM $victims 2>/dev/null
  sleep 1
  for pid in $victims; do
    [ -d "/proc/$pid" ] && kill -KILL "$pid" 2>/dev/null
  done
}

cleanup() {
  RECORDED=""
  for n in org.freedesktop.PolicyKit1 org.kde.kcontrol.kcmkwallet5 org.kde.powerdevil.chargethresholdhelper \
    org.freedesktop.timedate1; do
    pid=$(export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$T/bus; owner_pid "$n")
    [ -n "$pid" ] && RECORDED="$RECORDED $pid"
  done
  stop_bus "$T/pid"
  RECORDED=""
  for n in org.freedesktop.PolicyKit1; do
    pid=$(export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$T/stock-bus; owner_pid "$n")
    [ -n "$pid" ] && RECORDED="$RECORDED $pid"
  done
  stop_bus "$T/stock.pid"
  rm -rf "$T"
  [ -e "$T" ] && echo "WARN: $T not removed"
}

echo "== private buses under $T (guest /run/dbus is not used)"
mkconf "$T/bus.conf" "$T/bus" "$T/pid" "$PRX_HELPER" local
mkconf "$T/stock.conf" "$T/stock-bus" "$T/stock.pid" "$STOCK_HELPER"
if start_bus "$T/bus.conf" "$T/bus"; then pass "prx bus started ($(cat "$T/pid"))"; else fail "prx bus did not start"; cleanup; exit 1; fi
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$T/bus

echo "== 1. org.freedesktop.timedate1"
out=$(timeout 40 busctl --system introspect org.freedesktop.timedate1 $OBJ 2>&1); rc=$?
echo "$out" | head -n 30
if [ $rc -eq 0 ] && echo "$out" | grep -q SetNTP; then pass "introspect (activation via prx-dbus-helper)"; else fail "introspect rc=$rc"; fi

out=$(timeout 40 busctl --system get-property org.freedesktop.timedate1 $OBJ org.freedesktop.timedate1 Timezone 2>&1); rc=$?
echo "$out"
if [ $rc -eq 0 ] && echo "$out" | grep -q '^s "'; then pass "get-property Timezone"; else fail "Timezone rc=$rc"; fi

out=$(timeout 40 busctl --system call org.freedesktop.timedate1 $OBJ org.freedesktop.DBus.Properties GetAll s org.freedesktop.timedate1 2>&1); rc=$?
echo "$out" | cut -c1-400
if [ $rc -eq 0 ] && echo "$out" | grep -q TimeUSec && echo "$out" | grep -q RTCTimeUSec; then pass "GetAll"; else fail "GetAll rc=$rc"; fi

out=$(timeout 40 dbus-send --system --dest=org.freedesktop.timedate1 --print-reply $OBJ \
  org.freedesktop.timedate1.SetNTP boolean:true boolean:false 2>&1); rc=$?
echo "$out"
if [ $rc -ne 0 ] && echo "$out" | grep -q 'Error org.freedesktop.DBus.Error.AccessDenied'; then
  pass "SetNTP -> AccessDenied"
else
  fail "SetNTP did not return AccessDenied (rc=$rc)"
fi

out=$(timeout 40 busctl --system call org.freedesktop.timedate1 $OBJ org.freedesktop.timedate1 ListTimezones 2>&1); rc=$?
echo "$out" | cut -c1-200
if [ $rc -eq 0 ] && echo "$out" | grep -q '^as [0-9]' && echo "$out" | grep -q Asia/Seoul; then pass "ListTimezones"; else fail "ListTimezones rc=$rc"; fi

echo "== 2. activation through StartServiceByName (prx bus)"
for n in org.freedesktop.PolicyKit1 org.kde.kcontrol.kcmkwallet5 org.kde.powerdevil.chargethresholdhelper; do
  out=$(sd "$n"); rc=$?
  echo "-- $n"
  echo "$out"
  if echo "$out" | grep -q -e PermissionsInvalid -e 'setuid helper'; then
    fail "$n: PermissionsInvalid still returned"
  elif [ $rc -eq 0 ] && echo "$out" | grep -q 'uint32 [12]'; then
    pass "$n: start reply accepted (1=started, 2=already running)"
  else
    fail "$n: StartServiceByName rc=$rc"
  fi
done

echo "-- org.freedesktop.PolicyKit1 answers a call"
out=$(timeout 30 busctl --system get-property org.freedesktop.PolicyKit1 /org/freedesktop/PolicyKit1/Authority org.freedesktop.PolicyKit1.Authority BackendName 2>&1); rc=$?
echo "$out"
if [ $rc -eq 0 ]; then pass "PolicyKit1 BackendName"; else fail "PolicyKit1 BackendName rc=$rc"; fi

echo "-- kcmkwallet5 and chargethresholdhelper name owners (informational)"
for n in org.kde.kcontrol.kcmkwallet5 org.kde.powerdevil.chargethresholdhelper; do
  o=$(owner_pid "$n")
  echo "$n owner pid: ${o:-none (helper exited or has not claimed the name)}"
done

echo "== 3. control: stock dbus-daemon-launch-helper on a second private bus"
if start_bus "$T/stock.conf" "$T/stock-bus"; then
  out=$(export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$T/stock-bus; sd org.freedesktop.PolicyKit1); echo "$out"
  if echo "$out" | grep -q -e PermissionsInvalid -e 'setuid helper'; then
    pass "control reproduces PermissionsInvalid with the stock helper"
  else
    echo "NOTE: control did not reproduce PermissionsInvalid (see output above)"
  fi
else
  fail "control bus did not start"
fi

echo "== 4. cleanup"
cleanup
echo "RESULT: $fails failure(s)"
[ "$fails" -eq 0 ]
