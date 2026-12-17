#!/usr/bin/env bash
# Runs ONLY on the freshly flashed disposable AutoSD CI guest as root.
# Exercises a controlled QM outage/cold client startup before the SOME/IP
# probes (read-only Controller and temporary video playback). No tuning SET
# operations, policy changes or cgroup writes.
set -euo pipefail
# Read-only RPM and policy checks are defined before main so the regression
# suite can exercise them with mock commands, without a running guest.
verify_rpm_database() {
    local diagnostics
    # RPM can skip a corrupt/signature-invalid header without failing the
    # entire query. Check stderr as well as the exit status. Never use
    # --nosignature or --nodigest for acceptance.
    if ! diagnostics=$(LC_ALL=C rpm -qa 2>&1 >/dev/null) || [[ -n "$diagnostics" ]]; then
        printf 'CI: RPM database/header verification failed:\n%s\n' "$diagnostics" >&2
        return 1
    fi
    if ! rpm -q bash vsomeip3-selinux; then
        echo 'CI: bash or vSomeIP policy RPM is missing/unreadable' >&2
        return 1
    fi
    if ! rpm -q --whatprovides /bin/sh; then
        echo 'CI: no RPM provider for /bin/sh' >&2
        return 1
    fi
    /bin/sh -c 'echo "CI: /bin/sh works"' || return 1
    # Check RPM dependencies, not all mutable OS file contents or custom
    # verification scriptlets. The binary and policy hashes are checked below.
    if ! diagnostics=$(LC_ALL=C rpm -V --nofiles --noscripts bash auto-apps auto-apps-selinux vsomeip3-selinux 2>&1) || [[ -n "$diagnostics" ]]; then
        printf 'CI: RPM dependency/header verification failed:\n%s\n' "$diagnostics" >&2
        return 1
    fi
    echo 'CI: RPM headers and selected package dependencies verified'
}

verify_selinux_module() (
    local_module=${1:-/usr/share/selinux/packages/automotive/auto-apps.pp}
    modules=$(LC_ALL=C semodule -s automotive -lfull) || exit 1
    printf '%s\n' "$modules" | awk '$2 == "auto-apps" || $2 == "vsomeip"'
    # A clean CI image must contain exactly our enabled priority-200 copy.
    # Even a legitimate local override would invalidate build provenance.
    if ! printf '%s\n' "$modules" | awk '
        $2 == "auto-apps" { count++; if ($1 == 200 && ($3 == "pp" || $3 == "cil") && NF == 3) good++ }
        END { exit !(count == 1 && good == 1) }
    '; then
        echo 'CI: expected exactly one enabled auto-apps module at priority 200' >&2
        exit 1
    fi
    enabled=$(LC_ALL=C semodule -s automotive -l) || exit 1
    if ! grep -Fxq auto-apps <<<"$enabled" || ! grep -Fxq vsomeip <<<"$enabled"; then
        echo 'CI: auto-apps and vsomeip must both be enabled' >&2
        exit 1
    fi
    # Compare the actual stored module's CIL to the CIL generated from the
    # RPM payload by the same target converter. This also works when the
    # store keeps only CIL rather than the original HLL (.pp).
    scratch=$(mktemp -d) || exit 1
    trap 'rm -rf -- "$scratch"' EXIT
    cd "$scratch" || exit 1
    LC_ALL=C /usr/libexec/selinux/hll/pp "$local_module" > expected.cil || exit 1
    LC_ALL=C semodule -s automotive -X 200 --cil -E auto-apps || exit 1
    if [[ ! -s expected.cil || ! -s auto-apps.cil ]] || ! cmp -s expected.cil auto-apps.cil; then
        echo 'CI: installed auto-apps policy does not match the RPM module' >&2
        exit 1
    fi
    echo 'CI: stored policy matches the exact RPM module'
)

# The migration guard is read-only and intentionally does not remove files:
# a legacy drop-in can also originate from the image builder/vendor packages.
verify_qm_launcher() (
    shopt -s nullglob dotglob
    local root=${1:-} base path
    local failed=0
    for base in /etc /run /usr/lib /usr/share; do
        for path in "$root$base/containers/systemd/qm.container" \
                    "$root$base/containers/systemd/qm.container.d/"*.conf; do
            if [[ -f $path || -L $path ]]; then
                echo "CI: legacy outer QM configuration requires migration: $path" >&2
                failed=1
            fi
        done
    done
    if (( failed )); then
        echo 'CI: use a qmc-compatible QM package AND image builder; do not delete generated policy blindly' >&2
        return 1
    fi
    command -v qmc >/dev/null || { echo 'CI: qmc not installed' >&2; return 1; }
)

verify_qm_mounts() {
    # Inspect the OCI bundle used at the most recent launch, not merely the
    # current on-disk drop-in. Vendor mounts unrelated to IPC are allowed.
    timeout 15 qmc inspect --oci --field /mounts | python3 -c '
import json, sys
from pathlib import PurePosixPath
mounts = json.load(sys.stdin)
for path in ("/run/ipc", "/run/vsomeip", "/run/dlt", "/run/auto-apps-shared"):
    matches = [m for m in mounts if m.get("destination") == path]
    if len(matches) != 1:
        sys.exit(f"CI: expected exactly one active QM mount for {path}")
    m = matches[0]
    opts = m.get("options", [])
    if (m.get("source") != path or m.get("type") != "bind"
            or "rbind" not in opts or "rw" not in opts or "ro" in opts):
        sys.exit(f"CI: incorrect active QM mount: {m}")
profile_path = "/run/auto-apps-config"
profiles = [m for m in mounts if m.get("destination") == profile_path]
if len(profiles) != 1:
    sys.exit("CI: expected exactly one staged-profile mount")
m = profiles[0]
opts = m.get("options", [])
if m.get("source") != profile_path or m.get("type") != "bind" or "ro" not in opts or "rw" in opts:
    sys.exit(f"CI: staged profile must be read-only: {m}")
for m in mounts:
    if m.get("type") != "bind":
        continue
    for key in ("source", "destination"):
        parts = PurePosixPath(m.get(key, "")).parts
        if {"auto-apps-qm-agent", "auto-apps-controller"}.intersection(parts):
            sys.exit(f"CI: unexpected explicit private resource-socket mount: {m}")
        if key == "source" and (m.get(key, "") == "/etc/auto-apps" or m.get(key, "").startswith("/etc/auto-apps/")):
            sys.exit(f"CI: unexpected mount of Root profile store: {m}")
        if m.get(key, "").rstrip("/") in ("", "/run"):
            sys.exit(f"CI: unexpected broad host bind mount: {m}")
print("CI: launched QM OCI IPC mounts verified")
'
}

verify_qm_memory_limit() {
    # Percent-based systemd limits are converted to bytes and page-rounded.
    # Allow at most one percentage point of total RAM for rounding/accounting.
    local bytes=$1 total_kib=$2 percent=${3:-40}
    python3 - "$bytes" "$total_kib" "$percent" <<'PYMEM'
import sys
try:
    limit, total_kib, percent = map(int, sys.argv[1:])
except ValueError:
    sys.exit("CI: QM MemoryMax must be a finite byte limit")
total = total_kib * 1024
if total <= 0 or not (percent - 1) * total <= 100 * limit <= (percent + 1) * total:
    sys.exit(f"CI: expected QM MemoryMax={percent}% of RAM, got {limit} of {total} bytes")
print(f"CI: QM MemoryMax {limit} bytes ({100 * limit / total:.2f}% of host RAM)")
PYMEM
}

verify_qm_resources() {
    local limit weight total_kib group actual percent=${1:-40} expected_weight=${2:-0}
    systemctl show qm.service -p Slice -p ControlGroup -p CPUWeight -p MemoryMax -p AllowedCPUs || return 1
    limit=$(systemctl show qm.service -p MemoryMax --value) || return 1
    weight=$(systemctl show qm.service -p CPUWeight --value) || return 1
    group=$(systemctl show qm.service -p ControlGroup --value) || return 1
    total_kib=$(awk '$1 == "MemTotal:" {print $2}' /proc/meminfo) || return 1
    verify_qm_memory_limit "$limit" "$total_kib" "$percent" || return 1
    if [[ $weight == idle ]]; then weight=0; fi
    if [[ $weight != "$expected_weight" ]]; then
        echo "CI: expected QM CPUWeight=$expected_weight, got $weight" >&2
        return 1
    fi
    if [[ $group != /* || $group == / || $group == *..* ]]; then
        echo "CI: invalid QM ControlGroup: $group" >&2
        return 1
    fi
    actual=$(cat "/sys/fs/cgroup$group/memory.max") || return 1
    verify_qm_memory_limit "$actual" "$total_kib" "$percent" || return 1
    # An additional finite OCI payload limit would silently constrain the
    # controller's MemoryMax tuning even when the service limit is raised.
    timeout 15 qmc inspect --oci --field /linux/resources | python3 -c '
import json, sys
memory = json.load(sys.stdin).get("memory", {}) or {}
limit = memory.get("limit")
if limit not in (None, -1):
    sys.exit(f"CI: unexpected independent QM payload memory limit: {limit}")
'
}

verify_shared_qm_socket() {
    local path=$1 host_inode qm_inode
    [[ -S $path ]] || { echo "CI: host socket missing: $path" >&2; return 1; }
    timeout 15 qmc exec test -S "$path" || { echo "CI: QM shared socket missing: $path" >&2; return 1; }
    host_inode=$(stat -Lc '%d:%i' "$path") || return 1
    qm_inode=$(timeout 15 qmc exec stat -Lc '%d:%i' "$path") || return 1
    [[ $host_inode == "$qm_inode" ]] || { echo "CI: QM socket is not the host socket: $path ($host_inode != $qm_inode)" >&2; return 1; }
    echo "CI: shared Root/QM socket verified: $path ($host_inode)"
}

# Root masks are essential: disabling a service does not prevent activation.
verify_root_router_masked() {
    local unit state
    for unit in routingmanagerd.service routingmanagerd.socket; do
        state=$(systemctl is-enabled "$unit" 2>/dev/null || :)
        if [[ $state != masked ]]; then
            echo "CI: Root $unit is not persistently masked ($state)" >&2
            return 1
        fi
        state=$(systemctl show "$unit" -p ActiveState --value) || return 1
        if [[ $state != inactive ]]; then
            echo "CI: Root $unit is not inactive ($state)" >&2
            return 1
        fi
    done
}

verify_root_client_dependencies() {
    local unit deps
    for unit in engine.service sensors.service controller.service; do
        deps=$(systemctl show "$unit" --value -p Requires -p Requisite -p Wants \
                    -p After -p BindsTo -p PartOf -p Upholds) || return 1
        if grep -Eq '(^|[[:space:]])(qm\.service|routingmanagerd\.(service|socket))([[:space:]]|$)' <<<"$deps"; then
            echo "CI: forbidden Root startup/lifecycle dependency: $unit: $deps" >&2
            return 1
        fi
    done
}

# Capture the actual application container PID AND systemd invocation, rather
# than accepting a service that is only briefly active during a restart loop.
root_client_identity() {
    local unit=$1 invocation container
    systemctl is-active --quiet "$unit" || return 1
    invocation=$(systemctl show "$unit" -p InvocationID --value) || return 1
    [[ $invocation =~ ^[0-9a-f]{32}$ && $invocation != 00000000000000000000000000000000 ]] || return 1
    container=$(timeout 10 podman inspect --format '{{.State.Running}} {{.State.Pid}}' \
                    "systemd-${unit%.service}") || return 1
    [[ $container =~ ^true\ [1-9][0-9]*$ ]] || return 1
    printf '%s %s\n' "$invocation" "$container"
}

# vSomeIP changes its main thread's comm (e.g. 0101_io00). Match argv[0]
# instead, anchored to avoid matching unrelated diagnostic commands.
routingmanager_pids() {
    pgrep -f '^([^[:space:]]*/)?routingmanagerd([[:space:]]|$)'
}

# Snapshot the outer service before stopping it: after teardown systemd may
# release its cgroup, losing the memory.events counters. Use the actual unit
# ControlGroup, not a hard-coded slice. Diagnostics never change the verdict.
qm_state_snapshot() {
    local phase=$1 properties group file path
    echo "CI: QM state snapshot ($phase)"
    if ! properties=$(timeout 10 systemctl show qm.service \
            -p ActiveState -p SubState -p Result -p InvocationID -p NRestarts \
            -p MainPID -p ControlPID -p ExecMainCode -p ExecMainStatus \
            -p ExecStart -p ExecStop -p ExecStopPost -p TimeoutStartUSec -p TimeoutStopUSec \
            -p ControlGroup -p MemoryCurrent -p MemoryPeak -p MemoryMax \
            -p MemoryHigh -p OOMPolicy -p CPUWeight -p StartupCPUWeight -p AllowedCPUs); then
        echo "CI: could not read QM unit properties ($phase)" >&2
        return 0
    fi
    printf '%s\n' "$properties"
    group=$(awk -F= '$1 == "ControlGroup" {print substr($0, index($0, "=")+1)}' <<<"$properties")
    if [[ $group == /* && $group != / && $group != *..* && $group != *$'\n'* && -d /sys/fs/cgroup$group ]]; then
        for file in cgroup.events memory.current memory.peak memory.max memory.high \
                    memory.events memory.events.local memory.oom.group cpu.stat cpu.idle cpu.weight cpu.pressure; do
            path="/sys/fs/cgroup$group/$file"
            if [[ -r $path ]]; then
                echo "CI: QM cgroup $group/$file ($phase)"
                timeout 5 cat "$path" || :
            fi
        done
    else
        echo "CI: QM cgroup unavailable ($phase)"
    fi
    return 0
}

qm_failure_diagnostics() {
    qm_state_snapshot 'failure'
    # Separate QM from high-volume SOME/IP reconnect logs. Boot-relative
    # timestamps remain comparable across guest clock synchronization.
    echo 'CI: outer QM service journal'
    timeout 15 journalctl -b --no-pager -o short-monotonic -n 120 -u qm.service || :
    echo 'CI: kernel OOM and memory-cgroup journal'
    timeout 15 journalctl -b -k --no-pager -o short-monotonic -n 80 \
        --case-sensitive=no --grep='oom|out of memory|killed process|memory cgroup' || :
    return 0
}

verify_qm_stopped() {
    local phase=$1 state rc
    state=$(systemctl show qm.service -p ActiveState --value) || return 1
    [[ $state == inactive ]] || {
        echo "CI: QM unexpectedly $state ($phase); expected inactive" >&2
        return 1
    }
    # The host PID namespace sees descendant processes as well. This check is
    # deliberately global within the dedicated freshly flashed CI guest.
    if routingmanager_pids; then
        echo 'CI: routingmanagerd process while QM is stopped' >&2
        return 1
    else
        rc=$?
        [[ $rc == 1 ]] || return 1
    fi
    [[ ! -e /run/vsomeip/vsomeip-0 && ! -L /run/vsomeip/vsomeip-0 ]] || {
        echo 'CI: stale routing socket after QM stop; not deleting it' >&2
        return 1
    }
}

# Wait for the *first* invocation to become ready, not for automatic recovery
# from a failed boot. StartupCPUWeight applies during the system boot phase,
# not to a subsequent service start on an already running host.
require_initial_qm() {
    local deadline=$((SECONDS + 200)) state result restarts
    while :; do
        state=$(systemctl show qm.service -p ActiveState --value) || return 1
        result=$(systemctl show qm.service -p Result --value) || return 1
        restarts=$(systemctl show qm.service -p NRestarts --value) || return 1
        if [[ $result != success || $restarts != 0 || ( $state != activating && $state != active ) ]]; then
            echo "CI: QM initial boot failed: state=$state result=$result restarts=$restarts" >&2
            return 1
        fi
        if [[ $state == active ]] && timeout 15 qmc exec /bin/true; then
            echo 'CI: first QM invocation is active and accessible'
            return 0
        fi
        if (( SECONDS >= deadline )); then
            echo 'CI: first QM invocation did not become ready' >&2
            return 1
        fi
        sleep 3
    done
}

# This deliberately tests independent Root startup, not worst-case QM
# lifecycle latency under idle scheduling. Temporarily use normal scheduling
# for the CI-triggered restart; restore the exact staged profile before
# checking QM resource contracts and doing the end-to-end protocol probes.
# Runtime-only systemd overrides never modify the packaged/staged profile.
restart_qm_for_validation() {
    local weight=$1 unit deadline rc=0
    local restore=$weight
    if [[ $weight == 0 || $weight == idle ]]; then
        restore=idle
        echo 'CI: using CPUWeight=100 for QM lifecycle restart (runtime only)'
        timeout 15 systemctl set-property --runtime qm.service CPUWeight=100 || return 1
    fi
    if ! timeout 210 systemctl start qm.service; then
        rc=1
    else
        deadline=$((SECONDS + 120))
        for unit in routingmanagerd.service multimedia.service multimedia-client.service controller-qm-agent.service \
                    auto-apps-qm-resource-agent.service auto-apps-qm-resource-agent.socket; do
            until timeout 15 qmc exec systemctl is-active --quiet "$unit"; do
                if ! systemctl is-active --quiet qm.service || (( SECONDS >= deadline )); then
                    echo "CI: QM restart readiness failed: $unit" >&2
                    rc=1
                    break 2
                fi
                sleep 3
            done
        done
    fi
    if [[ $restore == idle ]]; then
        echo 'CI: restoring staged QM CPUWeight=idle'
        timeout 15 systemctl set-property --runtime qm.service CPUWeight=idle || return 1
    fi
    if (( rc != 0 )); then
        qm_state_snapshot 'QM restart failed'
        return 1
    fi
    local actual
    actual=$(systemctl show qm.service -p CPUWeight --value) || return 1
    [[ $actual == 0 ]] && actual=idle
    [[ $actual == "$restore" ]] || { echo "CI: QM CPUWeight restoration mismatch: $actual != $restore" >&2; return 1; }
    echo "CI: QM runtime CPUWeight verified: $actual"
}

# Explicitly prove cold startup with no QM process and no vsomeip-0 path.
# Retain the clients across the subsequent QM start: the end-to-end probe
# below must succeed without restarting those Root applications.
verify_root_startup_without_qm() {
    local invocation container_id journal_output
    local unit after output marker state rc weight=${1:-0}
    local -a units=(engine.service sensors.service controller.service)
    declare -A identities=()
    verify_root_router_masked || return 1
    verify_root_client_dependencies || return 1
    qm_state_snapshot 'before controlled stop'
    state=$(systemctl show qm.service -p ActiveState --value) || return 1
    if [[ $state != active ]]; then
        echo "CI: QM already $state before controlled stop; refusing to erase startup failure" >&2
        return 1
    fi
    # Require a reachable outer container, not merely an active systemd unit.
    if ! timeout 15 qmc exec /bin/true; then
        echo 'CI: QM container inaccessible before controlled stop' >&2
        return 1
    fi
    echo 'CI: requesting controlled QM stop'
    if timeout 200 systemctl stop qm.service; then
        rc=0
    else
        rc=$?
    fi
    echo "CI: systemctl stop qm.service returned $rc"
    qm_state_snapshot 'after controlled stop'
    if (( rc != 0 )); then
        echo 'CI: controlled QM stop command failed' >&2
        return 1
    fi
    # systemctl stop can succeed as a job even if the service Result is a
    # failure. Do not reset-failed, ignore that result or loosen the gate.
    verify_qm_stopped 'immediately after controlled stop' || return 1
    timeout 45 systemctl stop "${units[@]}" || return 1
    timeout 45 systemctl start "${units[@]}" || return 1
    verify_qm_stopped 'after Root client startup' || return 1
    for unit in "${units[@]}"; do
        identities[$unit]=$(root_client_identity "$unit") || { echo "CI: $unit not running without QM" >&2; return 1; }
    done
    # Check sustained process startup, not just conmon's readiness signal.
    sleep 10
    verify_qm_stopped 'after 10-second Root observation' || return 1
    for unit in "${units[@]}"; do
        after=$(root_client_identity "$unit") || return 1
        [[ $after == "${identities[$unit]}" ]] || { echo "CI: $unit restarted without QM" >&2; return 1; }
        case "$unit" in
            engine.service) marker='ENGINE: fixed CPU period=' ;;
            sensors.service) marker='SENSORS: Simulated camera' ;;
            controller.service) marker='CONTROLLER: local resource observation started' ;;
        esac
        # These containers were just recreated. Search their complete logs,
        # not a rolling tail: reconnect warnings can exceed 500 lines in 10s.
        output=$(timeout 15 podman logs --tail=-1 "systemd-${unit%.service}" 2>&1) || {
            printf 'CI: could not read startup logs for %s:\n%s\n' "$unit" "$output" >&2
            return 1
        }
        # Podman can return success with empty or partial output. Never
        # accept messages from an earlier instance of the same unit/name.
        if ! grep -Fq "$marker" <<<"$output" ||
           { [[ $unit == engine.service ]] && ! grep -Fq 'ENGINE: Parking (holding)...' <<<"$output"; }; then
            invocation=${identities[$unit]%% *}
            container_id=$(timeout 10 podman inspect --format '{{.Id}}' "systemd-${unit%.service}") || return 1
            if [[ ! $container_id =~ ^[0-9a-f]{64}$ ]]; then
                echo "CI: invalid container ID for $unit" >&2
                return 1
            fi
            echo "CI: incomplete Podman startup log for $unit; checking journal for invocation $invocation and container $container_id"
            # Conmon records may carry the container ID instead of the
            # systemd invocation field. Both selectors refer to this run.
            journal_output=$(timeout 15 journalctl -b --no-pager -q -o cat \
                "_SYSTEMD_UNIT=$unit" "_SYSTEMD_INVOCATION_ID=$invocation" + \
                "CONTAINER_ID_FULL=$container_id") || {
                echo "CI: cannot read startup journal for $unit" >&2
                return 1
            }
            after=$(root_client_identity "$unit") || {
                echo "CI: cannot read $unit identity after journal query" >&2
                return 1
            }
            [[ $after == "${identities[$unit]}" ]] || {
                echo "CI: $unit changed while reading startup evidence (expected ${identities[$unit]}, got $after)" >&2
                return 1
            }
            # Preserve any evidence of departure present in either source.
            output+=$'\n'"$journal_output"
        fi
        if ! grep -Fq "$marker" <<<"$output"; then
            printf 'CI: no local workload startup for %s (expected %s)\n' "$unit" "$marker" >&2
            printf '%s\n' "$output" | sed -n '1,35p' >&2
            return 1
        fi
        if [[ $unit == engine.service ]]; then
            if ! grep -Fq 'ENGINE: Parking (holding)...' <<<"$output" ||
               grep -Eq 'ENGINE: (Drive|Slow|Halt|Reverse|Fast)\.\.\.' <<<"$output"; then
                echo 'CI: Engine did not remain held in Parking at cold startup' >&2
                return 1
            fi
            echo 'CI: Engine started held in Parking without QM'
        fi
        echo "CI: $unit started and remained running without QM ($after)"
    done
    echo 'CI: restarting QM after Root-only observation'
    restart_qm_for_validation "$weight" || return 1
    qm_state_snapshot 'after QM restart'
    for unit in "${units[@]}"; do
        after=$(root_client_identity "$unit") || return 1
        [[ $after == "${identities[$unit]}" ]] || { echo "CI: $unit restarted during QM startup" >&2; return 1; }
        printf '%s\t%s\n' "$unit" "$after"
    done
    # Publish identities to main without parsing diagnostic output.
    ROOT_CLIENT_IDENTITIES=()
    for unit in "${units[@]}"; do ROOT_CLIENT_IDENTITIES[$unit]=${identities[$unit]}; done
}

verify_qm_router_listener() {
    verify_root_router_masked || return 1
    local pids argv0 listeners fds inode host_inode router_inode router_path count=0
    pids=$(routingmanager_pids) || return 1
    [[ $pids =~ ^[1-9][0-9]*$ ]] || { echo "CI: expected one routingmanagerd process, got $pids" >&2; return 1; }
    argv0=$(timeout 15 qmc exec podman exec systemd-routingmanagerd cat /proc/1/cmdline | tr '\0' '\n' | awk 'NR==1 {print}') || return 1
    [[ ${argv0##*/} == routingmanagerd ]] || { echo "CI: unexpected QM router process: $argv0" >&2; return 1; }
    # The router has its own network namespace. Inspect /proc/net/unix there
    # rather than using Root ss, and match the listening kernel socket inode
    # to an FD of the actual router process. This inode is not the stat inode.
    listeners=$(timeout 15 qmc exec podman exec systemd-routingmanagerd cat /proc/net/unix) || return 1
    fds=$(timeout 15 qmc exec podman exec systemd-routingmanagerd ls -l /proc/1/fd) || return 1
    while IFS= read -r inode; do
        [[ -n $inode ]] || continue
        if grep -Fq "socket:[$inode]" <<<"$fds"; then count=$((count+1)); fi
    done < <(awk '$4 == "00010000" && $5 == "0001" && $8 == "/run/vsomeip/vsomeip-0" {print $7}' <<<"$listeners")
    [[ $count == 1 ]] || { echo 'CI: QM router does not own exactly one listening vsomeip-0 FD' >&2; return 1; }
    verify_shared_qm_socket /run/vsomeip/vsomeip-0 || return 1
    host_inode=$(stat -Lc '%d:%i' /run/vsomeip/vsomeip-0) || return 1
    # Inspect the actual router's filesystem view through the host procfs
    # magic link. A stat executed in qm_container_ipc_t can be denied getattr
    # on a qm_file_t socket even while routing works (observed AVC). Do not
    # broaden application policy for a read-only CI diagnostic. This is the
    # filesystem inode, distinct from the listening kernel socket FD above.
    router_path="/proc/$pids/root/run/vsomeip/vsomeip-0"
    [[ -S $router_path ]] || {
        echo "CI: missing or inaccessible socket in router filesystem: $router_path" >&2
        return 1
    }
    router_inode=$(timeout 15 stat -Lc '%d:%i' "$router_path") || {
        echo "CI: cannot inspect router filesystem from Root: $router_path" >&2
        return 1
    }
    [[ $router_inode == "$host_inode" ]] || {
        echo "CI: nested router socket differs from Root socket ($router_inode != $host_inode)" >&2
        return 1
    }
    echo 'CI: sole QM routingmanagerd owns the shared listener'
}

# The metadata is a strict, revision-bound contract, not a best-effort lookup.
read_meta() {
    python3 - "$metadata" "$@" <<'PY_META'
import json, sys
path = sys.argv[1]
keys = sys.argv[2:]
try:
    with open(path) as f:
        data = json.load(f)
    for key in keys:
        data = data[key]
    if not isinstance(data, str) or not data:
        raise ValueError('expected a nonempty string')
except (OSError, ValueError, KeyError, TypeError) as exc:
    sys.exit(f"CI: invalid build metadata {path}, key {' / '.join(keys)}: {exc}")
print(data)
PY_META
}

# Require the exact package identity in the requested filesystem. In particular,
# the outer QM rootfs has its own RPM database, separate from nested Podman.
verify_package_version() {
    local expected=$1 package=$2; shift 2
    local actual context
    context=${*:-Root}
    if ! actual=$("$@" /usr/bin/rpm -q --qf '%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}\n' "$package" 2>&1); then
        printf 'CI: RPM query failed for %s (%s): %s\n' "$package" "$context" "$actual" >&2
        return 1
    fi
    if [[ $actual != "$expected" ]]; then
        printf 'CI: RPM identity mismatch for %s (%s): expected %s, got %s\n' "$package" "$context" "$expected" "$actual" >&2
        return 1
    fi
    echo "CI: verified RPM $actual ($context)"
}

check_hash() {
    local path=$1; shift
    local expected actual
    expected=$(read_meta files "$path") || return 1
    [[ $expected =~ ^[0-9a-f]{64}$ ]] || {
        echo "CI: invalid expected SHA256 for $path" >&2; return 1;
    }
    actual=$("$@" sha256sum "$path") || return 1
    [[ ${actual%% *} == "$expected" ]] || { echo "CI: SHA256 mismatch: $path ($*)" >&2; return 1; }
    echo "CI: verified $path ($*)"
}

target_failure_diagnostics() {
    local rc=$1
    echo "CI: target diagnostics (exit $rc)"
    # Preserve the primary QM evidence before any secondary diagnostics.
    qm_failure_diagnostics
    getenforce || :
    semodule -s automotive -lfull | grep -E "auto-apps|vsomeip" || :
    systemctl --no-pager --failed || :
    echo 'CI: Root application journal'
    timeout 15 journalctl -b --no-pager -o short-monotonic -n 50 \
        -u engine.service -u sensors.service -u controller.service \
        -u auto-apps-controller-host-agent.service -u routingmanagerd.service -u routingmanagerd.socket || :
    if systemctl is-active --quiet qm.service; then
        echo 'CI: QM-local application journal'
        timeout 15 qmc exec journalctl -b --no-pager -o short-monotonic -n 50 \
            -u routingmanagerd.service -u controller-qm-agent.service \
            -u auto-apps-qm-resource-agent.service -u multimedia.service -u multimedia-client.service || :
    else
        echo 'CI: QM-local journal unavailable: outer QM is not active'
    fi
    timeout 15 ausearch -m AVC,USER_AVC -ts boot -i | tail -80 || :
    return 0
}

# When sourced by tests, define functions only.
if [[ ${BASH_SOURCE[0]} != "$0" ]]; then
    return 0
fi

expected_revision=${1:?expected Git SHA required}
metadata=/etc/auto-apps-ci-build.json
[[ $EUID == 0 ]]
trap 'rc=$?; if (( rc )); then target_failure_diagnostics "$rc"; fi; exit "$rc"' EXIT
actual_revision=$(read_meta revision)
[[ $actual_revision == "$expected_revision" ]] || {
    echo "CI: build metadata revision mismatch: expected $expected_revision, got $actual_revision" >&2
    exit 1
}
[[ $(uname -m) == aarch64 ]]
[[ $(getenforce) == Enforcing ]]
sestatus
sestatus | grep -E 'Loaded policy name:[[:space:]]+automotive$'
verify_rpm_database
# All RPM copies must be the exact build, not a numerically higher old package.
app=$(read_meta packages auto-apps)
policy=$(read_meta packages auto-apps-selinux)
verify_package_version "$app" auto-apps
verify_package_version "$policy" auto-apps-selinux
# Check the copies in the running containers as well as native helpers.
for name in engine-service multimedia-service multimedia-client sensors-service controller-service controller-qm-agent controller-host-agent auto-apps-profile-config radio; do
    check_hash "/usr/bin/$name"
done
check_hash /usr/share/selinux/packages/automotive/auto-apps.pp
check_hash /etc/auto-apps/defaults
check_hash /usr/lib/systemd/system-generators/auto-apps-profile-generator
check_hash /usr/lib/systemd/system/auto-apps-config.service
[[ -x /usr/bin/radio ]]
/usr/bin/auto-apps-profile-config verify
source_rpm=$(read_meta source_rpm)
for name in auto-apps auto-apps-selinux; do
    [[ $(rpm -q --qf '%{SOURCERPM}\n' "$name") == "$source_rpm" ]]
done
verify_selinux_module
rpm -q qm
verify_qm_launcher
qm_state_snapshot 'before live SELinux checks'
require_initial_qm
profile_memory=$(/usr/bin/auto-apps-profile-config get qm.memory_max)
profile_weight=$(/usr/bin/auto-apps-profile-config get qm.cpu_weight)
verify_qm_resources "$profile_memory" "$profile_weight"
check_allow() {
    local result
    result=$(sesearch -A -s "$1" -t "$2" -c "$3" -p "$4" /sys/fs/selinux/policy)
    [[ -n "$result" ]] || { echo "CI: missing live SELinux rule: $*" >&2; return 1; }
    printf '%s\n' "$result"
}
# Regression test for the stale auto-apps-selinux RPM diagnosed previously.
check_allow qm_container_ipc_t qm_t unix_stream_socket connectto
check_allow qm_container_ipc_t vsomeip_var_run_t sock_file write
check_allow qm_t vsomeip_var_run_t sock_file read
check_allow qm_t vsomeip_var_run_t sock_file unlink
check_allow ipc_t qm_container_ipc_t unix_stream_socket connectto
check_allow qm_container_ipc_t ipc_t unix_stream_socket connectto
check_allow qm_container_ipc_t vsomeip_var_run_t file lock
check_allow qm_container_ipc_t vsomeip_var_run_t file unlink
check_allow qm_container_ipc_t vsomeip_var_run_t sock_file create
check_allow qm_container_ipc_t vsomeip_var_run_t sock_file unlink
for domain in ipc_t qm_container_ipc_t; do
    check_allow "$domain" auto_apps_mutex_t file map
    check_allow "$domain" auto_apps_mutex_t file write
done
declare -A ROOT_CLIENT_IDENTITIES=()
require_initial_qm
verify_root_startup_without_qm "$profile_weight"
ready_deadline=$((SECONDS + 120))
wait_active() {
    local deadline=$ready_deadline
    until "$@"; do
        if (( SECONDS >= deadline )); then echo "CI: not ready: $*" >&2; return 1; fi
        sleep 3
    done
}
# systemctl is-active with multiple units succeeds when ANY is active; explicitly
# require each unit independently below.
for unit in qm.service dlt.socket engine.service sensors.service controller.service auto-apps-controller-host-agent.service auto-apps-controller-host-agent.socket; do
    wait_active systemctl is-active --quiet "$unit"
done
verify_qm_mounts
verify_qm_resources "$profile_memory" "$profile_weight"
# The staged profile is identical in both partitions; consumers receive a
# read-only copy and never access the writable Root profile directory.
profile_hash=$(sha256sum /run/auto-apps-config/defaults)
[[ $(qmc exec sha256sum /run/auto-apps-config/defaults) == "$profile_hash" ]]
for name in engine sensors controller; do
    [[ $(podman exec "systemd-$name" sha256sum /run/auto-apps-config/defaults) == "$profile_hash" ]]
done
for unit in multimedia.service multimedia-client.service routingmanagerd.service controller-qm-agent.service auto-apps-qm-resource-agent.service auto-apps-qm-resource-agent.socket; do
    wait_active timeout 15 qmc exec systemctl is-active --quiet "$unit"
done
[[ $(qmc exec podman exec systemd-multimedia sha256sum /run/auto-apps-config/defaults) == "$profile_hash" ]]
[[ $(qmc exec podman exec systemd-multimedia-client sha256sum /run/auto-apps-config/defaults) == "$profile_hash" ]]
timeout 20 qmc exec podman exec systemd-multimedia-client multimedia-client --check-demo presentation.demo
# MAP_SHARED must refer to the same device/inode in both containers.
shared=/run/auto-apps-shared/mutex
[[ -f $shared && $(stat -c %a "$shared") == 660 ]]
ls -Z "$shared" | grep -F ':auto_apps_mutex_t:'
identity=$(stat -Lc '%d:%i' "$shared")
[[ $(podman exec systemd-engine stat -Lc '%d:%i' "$shared") == "$identity" ]]
[[ $(qmc exec podman exec systemd-multimedia stat -Lc '%d:%i' "$shared") == "$identity" ]]
wait_active verify_qm_router_listener
verify_shared_qm_socket /run/dlt/dlt.socket
verify_package_version "$app" auto-apps qmc exec podman exec systemd-routingmanagerd
check_hash /usr/share/auto-apps/vsomeip-ipc.json qmc exec podman exec systemd-routingmanagerd
verify_package_version "$app" auto-apps qmc exec
check_hash /usr/bin/controller-host-agent qmc exec
for binding in 'engine engine-service' 'sensors sensors-service' 'controller controller-service'; do
    read -r name binary <<<"$binding"
    verify_package_version "$app" auto-apps podman exec "systemd-$name"
    check_hash "/usr/bin/$binary" podman exec "systemd-$name"
    check_hash /usr/share/auto-apps/vsomeip-ipc.json podman exec "systemd-$name"
done
for binding in 'multimedia multimedia-service' 'multimedia-client multimedia-client' 'controller-qm-agent controller-qm-agent'; do
    read -r name binary <<<"$binding"
    verify_package_version "$app" auto-apps qmc exec podman exec "systemd-$name"
    check_hash "/usr/bin/$binary" qmc exec podman exec "systemd-$name"
    check_hash /usr/share/auto-apps/vsomeip-ipc.json qmc exec podman exec "systemd-$name"
done
root_socket=/run/ipc/auto-apps-controller/host.sock
qm_socket=/run/auto-apps-qm-agent/qm.sock
[[ -S $root_socket && $(stat -c %a "$root_socket") == 600 ]]
qmc exec test -S "$qm_socket"
# The private QM resource-agent socket must not be present on the host. This
# does not assert that the Root resource socket under /run/ipc is invisible.
[[ ! -e $qm_socket && ! -L $qm_socket ]]
[[ $(qmc exec stat -c %a "$qm_socket") == 600 ]]
systemctl show auto-apps-controller-host-agent.socket -p Listen -p ActiveState -p SocketMode
qmc exec systemctl show auto-apps-qm-resource-agent.socket -p Listen -p ActiveState -p SocketMode
ss -xln | grep -F "$root_socket" | grep -E '^u_seq[[:space:]]'
qmc exec ss -xln | grep -F "$qm_socket" | grep -E '^u_seq[[:space:]]'
# Run the read-only protocol client in an ipc_t container, not privileged and
# without mounting the host D-Bus or private resource sockets.
timeout 180 podman run --rm --pull=never --network none \
    --security-opt label=type:ipc_t \
    -v /run/vsomeip/:/run/vsomeip/ -v /run/dlt/:/run/dlt/ \
    -v /run/auto-apps-config:/run/auto-apps-config:ro \
    -e SOCKET_PATH=/run/vsomeip/vsomeip-0 \
    -e VSOMEIP_CONFIGURATION=/usr/share/auto-apps/vsomeip-ipc.json \
    --entrypoint /usr/local/bin/auto-apps-ci-controller-probe localhost/auto-apps
# The controller probe has exited and released the fixed UI identity. Test
# the real playback interface in the same QM container as the production UI.
timeout 40 qmc exec podman exec systemd-multimedia-client /usr/local/bin/auto-apps-ci-video-probe
# The actual protocol exchange above must have been reached by the same
# Root clients that started without a router, not by replacement processes.
for unit in engine.service sensors.service controller.service; do
    [[ $(root_client_identity "$unit") == "${ROOT_CLIENT_IDENTITIES[$unit]}" ]] || {
        echo "CI: $unit did not survive QM startup and SOME/IP registration" >&2
        exit 1
    }
done
verify_qm_router_listener
[[ $(getenforce) == Enforcing ]]
echo 'CI: AutoSD target validation passed'
