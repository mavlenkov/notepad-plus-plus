#!/usr/bin/env bash
# Regression: reusing one case directory for repeated or concurrent
# npp_isolate_begin/end cycles. The fixed iso.env path once handed a second
# invocation the OBSOLETE readiness fragment of the first (same address and
# guid, dead bus — private-bus-restart evidence). Every invocation must get
# a fresh supervisor, its own profile/runtime, atomically published OWN
# readiness, and cleanup that never steals a neighbour's.
set -u
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
. "$preview/tests/desktop-isolation.sh"

caseroot=$(mktemp -d /tmp/nppisorestart-XXXXXX) || exit 1
fails=0
say() { echo "$1"; }
note_fail() { echo "FAIL $1"; fails=$((fails + 1)); }

bus_names() {
    # Exact private address only — never autolaunch: dbus-send uses the
    # explicitly passed address and fails closed if the bus is dead.
    env DBUS_SESSION_BUS_ADDRESS="$1" DBUS_STARTER_ADDRESS= DBUS_STARTER_BUS_TYPE= \
        dbus-send --session --dest=org.freedesktop.DBus --print-reply \
        /org/freedesktop/DBus org.freedesktop.DBus.ListNames 2>/dev/null
}

# 1. begin -> end -> begin over the SAME directory: fresh everything.
if ! npp_isolate_begin "$caseroot"; then
    note_fail "first isolation did not come up"
else
    addr1=$DBUS_SESSION_BUS_ADDRESS rt1=$XDG_RUNTIME_DIR pid1=$npp_isolate_pid dir1=$npp_isolate_dir
    bus_names "$addr1" >/dev/null || note_fail "first bus does not respond"
    npp_isolate_end
    [[ -n ${pid1:-} && ! -e /proc/$pid1 ]] || note_fail "first supervisor survives end"
    [[ ! -e ${dir1:-/nonexistent} ]] || note_fail "first service directory not removed"
    if npp_isolate_begin "$caseroot"; then
        addr2=$DBUS_SESSION_BUS_ADDRESS rt2=$XDG_RUNTIME_DIR pid2=$npp_isolate_pid
        [[ $addr2 != "$addr1" ]] || note_fail "second invocation reused the first bus address"
        [[ $rt2 != "$rt1" ]] || note_fail "second invocation reused the first runtime dir"
        [[ $pid2 != "${pid1:-}" ]] || note_fail "second invocation did not start a fresh supervisor"
        if bus_names "$addr2" >/dev/null; then
            say "PASS restarted isolation over a reused directory has its own live bus"
        else
            note_fail "second bus does not respond (obsolete readiness fragment consumed)"
        fi
        npp_isolate_end
    else
        note_fail "second isolation over the reused directory did not come up"
    fi
fi

# 2. Two CONCURRENT invocations sharing one directory: independent
# readiness, independent teardown — neither steals the other's.
if npp_isolate_begin "$caseroot"; then
    addra=$DBUS_SESSION_BUS_ADDRESS pida=$npp_isolate_pid dira=$npp_isolate_dir
    # A second begin in the same shell would overwrite the handle variables,
    # so the neighbour runs in a subshell that keeps its own state in files.
    (
        npp_isolate_begin "$caseroot" || exit 1
        echo "$DBUS_SESSION_BUS_ADDRESS" > "$caseroot/neigh.addr"
        echo "$npp_isolate_pid" > "$caseroot/neigh.pid"
        bus_names "$DBUS_SESSION_BUS_ADDRESS" >/dev/null || exit 2
        # Stay up until the main line has torn ITS OWN isolation down.
        for i in $(seq 1 100); do
            [[ -e $caseroot/neigh.release ]] && break
            sleep 0.05
        done
        npp_isolate_end
    ) &
    neighshell=$!
    for i in $(seq 1 100); do
        [[ -s $caseroot/neigh.pid ]] && break
        sleep 0.05
    done
    if [[ -s $caseroot/neigh.addr ]]; then
        neighaddr=$(cat "$caseroot/neigh.addr")
        [[ $neighaddr != "$addra" ]] || note_fail "concurrent invocation shares the first bus address"
        bus_names "$neighaddr" >/dev/null || note_fail "concurrent neighbour bus does not respond"
    else
        note_fail "concurrent neighbour never published its address"
    fi
    # Tear down the FIRST isolation while the neighbour keeps running:
    # the neighbour's bus must stay alive — no stolen cleanup.
    npp_isolate_end
    if [[ -s $caseroot/neigh.addr ]]; then
        if bus_names "$neighaddr" >/dev/null; then
            say "PASS neighbour bus survives the first invocation's teardown"
        else
            note_fail "first invocation's teardown killed the neighbour bus"
        fi
    fi
    touch "$caseroot/neigh.release"
    wait "$neighshell"
    [[ $? -eq 0 ]] || note_fail "neighbour isolation subshell failed"
    [[ ! -e ${dira:-/nonexistent} ]] || note_fail "first concurrent service directory leaks"
    leftover=$(find "$caseroot" -maxdepth 1 -name 'iso-*' -print -quit 2>/dev/null)
    [[ -z $leftover ]] || note_fail "service directories leak after both teardowns: $leftover"
    say "PASS concurrent isolations over one directory are independent"
else
    note_fail "first concurrent isolation did not come up"
fi

# 3. Startup failure after a successful run must surface as a failure, not
# as a stale success: a supervisor that cannot start (module path replaced
# by a directory) must make begin fail. Simulated without touching the real
# module by pointing the isolation at a root whose service directory cannot
# be created — a regular file occupying the case path.
badroot="$caseroot/blocked"
echo occupied > "$badroot"
if npp_isolate_begin "$badroot" 2>/dev/null; then
    note_fail "begin over an impossible root reported success"
    npp_isolate_end
else
    say "PASS impossible service root is a visible begin failure, never a stale success"
fi

rm -rf -- "$caseroot"
if [[ $fails -eq 0 ]]; then
    echo "PASS isolation restart independence"
    exit 0
fi
echo "FAIL isolation restart independence ($fails)"
exit 1
