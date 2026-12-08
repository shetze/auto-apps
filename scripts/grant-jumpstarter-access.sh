#!/usr/bin/env bash
# Administrative opt-in: authorize the existing per-run Jumpstarter client lifecycle.
# The shared namespace holds credentials: run only for a trusted CI buildspace.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/ci/buildspace-common.sh"
if (( $# > 1 )) || [[ ${1:-} != '' && ${1:-} != --check ]]; then
    echo 'Usage: scripts/grant-jumpstarter-access.sh [--check]' >&2; exit 2
fi
check_only=${1:-}
require_tools oc git jq sha256sum
check_oc_login
resolve_buildspace
# Use the actual, administrator-provisioned buildspace and namespace contract.
# This script must not adopt a foreign project or create a Jumpstarter namespace.
if ! ns_json=$(oc get namespace "$NAMESPACE" -o json); then
    fail 'Administrator context required to inspect the buildspace and verify runtime identity.'; exit 1
fi
[[ $(jq -r '.metadata.labels["app.kubernetes.io/part-of"] // ""' <<<"$ns_json") == auto-apps ]] || {
    fail "Refusing to use existing namespace $NAMESPACE without app.kubernetes.io/part-of=auto-apps"; exit 1;
}
repo=$(oc -n "$NAMESPACE" get "repositories.pipelinesascode.tekton.dev/$REPOSITORY_NAME" -o jsonpath='{.spec.url}')
[[ "$repo" == "https://github.com/$GIT_REPO" ]] || { fail "PaC Repository URL mismatch: $repo"; exit 1; }
jmp_ns=$(oc -n "$NAMESPACE" get configmap jumpstarter-devspaces-config -o jsonpath='{.data.JUMPSTARTER_NAMESPACE}')
[[ "$jmp_ns" == auto-jumpstarter && ${JUMPSTARTER_NAMESPACE:-$jmp_ns} == "$jmp_ns" && "$jmp_ns" != "$NAMESPACE" ]] || {
    fail 'Jumpstarter namespace must match the provisioned configuration and PipelineRun default auto-jumpstarter'; exit 1;
}
oc get namespace "$jmp_ns" -o name >/dev/null
oc -n "$NAMESPACE" get sa pipeline -o name >/dev/null
# A distinct binding and Role per buildspace avoid overwriting grants for
# other projects. Kubernetes RBAC cannot limit dynamic names by prefix.
hash=$(printf '%s' "$NAMESPACE" | sha256sum | cut -c1-24)
name="auto-apps-client-$hash"
if [[ "$check_only" != --check ]]; then
    printf 'WARNING: granting %s/pipeline get access to ALL Secrets and create/get/delete of Clients in %s. Only authorized, trusted CI code may use this identity.\n' "$NAMESPACE" "$jmp_ns" >&2
    cat <<YAML | oc apply -f -
apiVersion: rbac.authorization.k8s.io/v1
kind: Role
metadata:
  name: $name
  namespace: $jmp_ns
  annotations:
    auto-apps.dev/buildspace: $NAMESPACE
rules:
- apiGroups: ["jumpstarter.dev"]
  resources: ["clients"]
  verbs: ["create", "get", "delete"]
- apiGroups: [""]
  resources: ["secrets"]
  verbs: ["get"]
- apiGroups: [""]
  resources: ["configmaps"]
  resourceNames: ["jumpstarter-service-ca-cert"]
  verbs: ["get"]
---
apiVersion: rbac.authorization.k8s.io/v1
kind: RoleBinding
metadata:
  name: $name
  namespace: $jmp_ns
  annotations:
    auto-apps.dev/buildspace: $NAMESPACE
roleRef:
  apiGroup: rbac.authorization.k8s.io
  kind: Role
  name: $name
subjects:
- kind: ServiceAccount
  name: pipeline
  namespace: $NAMESPACE
YAML
fi
sa="system:serviceaccount:$NAMESPACE:pipeline"
impersonate=(--as="$sa" --as-group=system:serviceaccounts --as-group="system:serviceaccounts:$NAMESPACE" --as-group=system:authenticated)
failed=0
for verb in create get delete; do
    require_access "$verb" clients.jumpstarter.dev -n "$jmp_ns" "${impersonate[@]}" || failed=1
    require_access "$verb" secrets -n "$NAMESPACE" "${impersonate[@]}" || failed=1
done
require_access get secrets -n "$jmp_ns" "${impersonate[@]}" || failed=1
require_access get configmaps/jumpstarter-service-ca-cert -n "$jmp_ns" "${impersonate[@]}" || failed=1
if (( failed )); then
    fail 'Jumpstarter runtime authorization not verified. Check the denied operations and administrator impersonation rights. To grant shared-namespace access explicitly, run scripts/grant-jumpstarter-access.sh as an administrator.'; exit 1
fi
printf 'Jumpstarter runtime access verified for %s in %s and %s.\n' "$sa" "$NAMESPACE" "$jmp_ns"
printf 'Revoke this script\x27s grant with: oc -n %q delete rolebinding %q --ignore-not-found; oc -n %q delete role %q --ignore-not-found\n' "$jmp_ns" "$name" "$jmp_ns" "$name"
