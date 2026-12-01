#!/usr/bin/env bash
# Runs on the freshly flashed AutoSD guest as root. No SET operations, service
# restarts, policy changes or changes to cgroups are performed by this test.
set -euo pipefail
expected_revision=${1:?expected Git SHA required}
metadata=/etc/auto-apps-ci-build.json
[[ $EUID == 0 ]]
trap 'rc=$?; if (( rc )); then echo "CI: target diagnostics (exit $rc)"; getenforce || :; semodule -s automotive -lfull | grep -E "auto-apps|vsomeip" || :; systemctl --no-pager --failed || :; journalctl -b --no-pager -n 50 -u controller.service -u auto-apps-controller-host-agent.service -u routingmanagerd.service || :; timeout 15 podman exec qm journalctl -b --no-pager -n 50 -u controller-qm-agent.service -u auto-apps-qm-resource-agent.service -u multimedia.service || :; ausearch -m AVC,USER_AVC -ts boot -i | tail -80 || :; fi; exit "$rc"' EXIT
read_meta() {
    python3 - "$metadata" "$@" <<'PY'
import json, sys
with open(sys.argv[1]) as f:
    data = json.load(f)
for key in sys.argv[2:]:
    data = data[key]
print(data)
PY
}
[[ $(read_meta revision) == "$expected_revision" ]]
[[ $(uname -m) == aarch64 ]]
[[ $(getenforce) == Enforcing ]]
sestatus
sestatus | grep -E 'Loaded policy name:[[:space:]]+automotive$'
ready_deadline=$((SECONDS + 180))
wait_active() {
    local deadline=$ready_deadline
    until "$@"; do
        if (( SECONDS >= deadline )); then echo "CI: not ready: $*" >&2; return 1; fi
        sleep 3
    done
}
# systemctl is-active with multiple units succeeds when ANY is active; explicitly
# require each unit independently below.
for unit in qm.service routingmanagerd.service engine.service sensors.service controller.service auto-apps-controller-host-agent.service auto-apps-controller-host-agent.socket; do
    wait_active systemctl is-active --quiet "$unit"
done
for unit in multimedia.service routingmanagerd.service controller-qm-agent.service auto-apps-qm-resource-agent.service auto-apps-qm-resource-agent.socket; do
    wait_active timeout 15 podman exec qm systemctl is-active --quiet "$unit"
done
# All RPM copies must be the exact build, not a numerically higher old package.
qf='%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}\n'
app=$(read_meta packages auto-apps)
policy=$(read_meta packages auto-apps-selinux)
[[ $(rpm -q --qf "$qf" auto-apps) == "$app" ]]
[[ $(rpm -q --qf "$qf" auto-apps-selinux) == "$policy" ]]
[[ $(podman exec qm rpm -q --qf "$qf" auto-apps) == "$app" ]]
check_hash() {
    local path=$1; shift
    local expected actual
    expected=$(read_meta files "$path")
    actual=$("$@" sha256sum "$path")
    [[ ${actual%% *} == "$expected" ]] || { echo "CI: SHA256 mismatch: $path ($*)" >&2; return 1; }
    echo "CI: verified $path ($*)"
}
# Check the copies in the running containers as well as native helpers.
for name in engine-service multimedia-service multimedia-client sensors-service controller-service controller-qm-agent controller-host-agent; do
    check_hash "/usr/bin/$name"
done
check_hash /usr/share/selinux/packages/automotive/auto-apps.pp
check_hash /usr/bin/controller-host-agent podman exec qm
for binding in 'engine engine-service' 'sensors sensors-service' 'controller controller-service'; do
    read -r name binary <<<"$binding"
    [[ $(podman exec "systemd-$name" rpm -q --qf "$qf" auto-apps) == "$app" ]]
    check_hash "/usr/bin/$binary" podman exec "systemd-$name"
    check_hash /usr/share/auto-apps/vsomeip-ipc.json podman exec "systemd-$name"
done
for binding in 'multimedia multimedia-service' 'controller-qm-agent controller-qm-agent'; do
    read -r name binary <<<"$binding"
    [[ $(podman exec qm podman exec "systemd-$name" rpm -q --qf "$qf" auto-apps) == "$app" ]]
    check_hash "/usr/bin/$binary" podman exec qm podman exec "systemd-$name"
    check_hash /usr/share/auto-apps/vsomeip-ipc.json podman exec qm podman exec "systemd-$name"
done
semodule -s automotive -l | grep -x auto-apps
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
check_allow vsomeip_t ipc_var_run_t dir remove_name
root_socket=/run/ipc/auto-apps-controller/host.sock
qm_socket=/run/auto-apps-qm-agent/qm.sock
[[ -S $root_socket && $(stat -c %a "$root_socket") == 600 ]]
podman exec qm test -S "$qm_socket"
[[ $(podman exec qm stat -c %a "$qm_socket") == 600 ]]
systemctl show auto-apps-controller-host-agent.socket -p Listen -p ActiveState -p SocketMode
podman exec qm systemctl show auto-apps-qm-resource-agent.socket -p Listen -p ActiveState -p SocketMode
ss -xln | grep -F "$root_socket" | grep -E '^u_seq[[:space:]]'
podman exec qm ss -xln | grep -F "$qm_socket" | grep -E '^u_seq[[:space:]]'
# Run the read-only protocol client in an ipc_t container, not privileged and
# without mounting the host D-Bus or private resource sockets.
timeout 180 podman run --rm --pull=never --network none \
    --security-opt label=type:ipc_t \
    -v /run/vsomeip/:/run/vsomeip/ -v /run/dlt/:/run/dlt/ \
    -e SOCKET_PATH=/run/vsomeip/vsomeip-0 \
    -e VSOMEIP_CONFIGURATION=/usr/share/auto-apps/vsomeip-ipc.json \
    --entrypoint /usr/local/bin/auto-apps-ci-controller-probe localhost/auto-apps
[[ $(getenforce) == Enforcing ]]
echo 'CI: AutoSD target validation passed'
