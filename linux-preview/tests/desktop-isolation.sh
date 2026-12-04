# Shared desktop isolation for shell test harnesses — the shell counterpart
# of tests/private_desktop.py. One compact contract for every shell entry:
# before the first Qt/KDE process exists, the harness runs with private HOME
# and all XDG directories, a short private runtime, one real private minimal
# D-Bus without service directories, and every inherited session pointer
# (DISPLAY/WAYLAND_DISPLAY/XAUTHORITY/DBUS*/SESSION_MANAGER/...) removed.
#
# The python supervisor is the single resource owner: it starts the bus (and
# the Xvfb in x11 mode), writes the environment fragment, and on ANY exit —
# normal, startup failure, SIGTERM/SIGINT — terminates exactly its own
# children by handle and removes exactly the runtime dir it created. The
# harness only ever signals this one supervisor pid.
#
# Usage:
#   . "$preview/tests/desktop-isolation.sh"
#   npp_isolate_begin "$case_dir"          # offscreen/headless probes
#   npp_isolate_begin "$case_dir" x11      # probes needing a real X display
#   trap 'npp_isolate_end; rm -rf -- "$case_dir"' EXIT
# (npp_isolate_end is idempotent and safe inside an existing EXIT trap.)

npp_isolate_pid=
npp_isolate_root=
npp_isolate_dir=

npp_isolate_begin() {
    local root=$1 mode=${2:-offscreen}
    npp_isolate_root=$root
    local module
    module="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/private_desktop.py"
    local args=()
    [[ $mode == x11 ]] && args+=(--x11)
    mkdir -p -- "$root"
    # Every invocation gets its own service directory and readiness fragment:
    # the case directory is routinely reused (test.sh keeps one across the
    # whole suite) and may even be shared concurrently, so a fixed iso.env
    # path would hand a later invocation the OBSOLETE readiness fragment of
    # an earlier, possibly already torn-down supervisor — same stale address
    # and guid, dead bus. The unique directory is owned by this invocation
    # alone and removed by npp_isolate_end.
    local token
    token=$(cat /proc/sys/kernel/random/uuid 2>/dev/null || echo "$$.${RANDOM}${RANDOM}")
    npp_isolate_dir="$root/iso-$token"
    mkdir -p -- "$npp_isolate_dir"
    local envfile="$npp_isolate_dir/iso.env"
    python3 -B "$module" supervise "$npp_isolate_dir" "$envfile" "${args[@]}" &
    npp_isolate_pid=$!
    local i
    for i in $(seq 1 200); do
        [[ -s $envfile ]] && break
        kill -0 "$npp_isolate_pid" 2>/dev/null || break
        sleep 0.05
    done
    if [[ ! -s $envfile ]]; then
        echo "FAIL private desktop supervisor did not come up" >&2
        npp_isolate_end
        return 1
    fi
    # The fragment unsets the inherited session pointers first and only then
    # exports the private values — order inside the file is part of the
    # contract, so a hostile DISPLAY never survives into any child. It is
    # published atomically by the supervisor, so sourcing it here can never
    # observe a partial write.
    # shellcheck disable=SC1090
    . "$envfile"
    return 0
}

npp_isolate_end() {
    if [[ -n ${npp_isolate_pid:-} ]]; then
        local pid=$npp_isolate_pid
        npp_isolate_pid=
        if kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
        fi
        # Reap the supervisor before returning: only then is the runtime dir
        # removal inside it finished and the case directory safe to remove.
        # `wait` reports the SIGTERM we asked for (143) — expected, never a
        # failure, and it must not trip the caller's set -e inside the trap.
        wait "$pid" 2>/dev/null || true
        local i
        for i in $(seq 1 100); do
            [[ ! -e /proc/$pid ]] && break
            sleep 0.05
        done
    fi
    # The service directory belongs to this invocation alone (unique token),
    # so removing it after the owner is reaped cannot steal a concurrent or
    # later invocation's readiness fragment or logs.
    if [[ -n ${npp_isolate_dir:-} ]]; then
        rm -rf -- "$npp_isolate_dir"
        npp_isolate_dir=
    fi
    return 0
}
