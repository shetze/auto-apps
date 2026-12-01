#!/usr/bin/env bash
# Administrative migration / preflight for direct Tekton Buildah builds.
# No operator installation, PAT, cluster-wide role binding or privileged SCC.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/ci/buildspace-common.sh"
if (( $# > 1 )) || [[ ${1:-} != '' && ${1:-} != --check ]]; then
    echo 'Usage: scripts/grant-container-build-access.sh [--check]' >&2; exit 2
fi
check_only=${1:-}
require_tools oc git jq sha256sum
check_oc_login
resolve_buildspace
# Work only in a previously provisioned auto-apps namespace and verify the
# PaC repository before applying RBAC, including on an old buildspace.
ns_json=$(oc get namespace "$NAMESPACE" -o json)
[[ $(jq -r '.metadata.labels["app.kubernetes.io/part-of"] // ""' <<<"$ns_json") == auto-apps ]] || {
    fail "Refusing to use existing namespace $NAMESPACE without app.kubernetes.io/part-of=auto-apps"; exit 1;
}
repo=$(oc -n "$NAMESPACE" get "repositories.pipelinesascode.tekton.dev/$REPOSITORY_NAME" -o jsonpath='{.spec.url}')
[[ "$repo" == "https://github.com/$GIT_REPO" ]] || { fail "PaC Repository URL mismatch: $repo"; exit 1; }
# Use the actual AIB namespace provisioned by the existing buildspace, not a
# guess based on the console URL. The current ADO uses the ado-build SA.
configured_builder=$(oc -n "$NAMESPACE" get configmap builder-devspaces-config -o jsonpath='{.data.BUILDER_NAMESPACE}')
aib_ns=${AIB_NAMESPACE:-${configured_builder:-automotive-dev-operator-system}}
aib_sa=${AIB_SERVICE_ACCOUNT:-ado-build}
scc=${BUILDAH_SCC:-pipelines-scc}
for name in "$aib_ns" "$aib_sa" "$scc"; do
    [[ "$name" =~ ^[a-z0-9]([a-z0-9.-]*[a-z0-9])?$ ]] || { fail "Invalid Kubernetes resource name: $name"; exit 1; }
done
[[ -z "$configured_builder" || "$aib_ns" == "$configured_builder" ]] || {
    fail "AIB_NAMESPACE differs from builder-devspaces-config ($configured_builder); verify the actual AIB build namespace first"; exit 1;
}
if ! oc -n "$aib_ns" get sa "$aib_sa" -o name >/dev/null; then
    fail "AIB ServiceAccount $aib_ns/$aib_sa not found. Inspect existing AIB PipelineRuns' spec.taskRunTemplate.serviceAccountName; set AIB_SERVICE_ACCOUNT to the actual build identity. No grant was applied."; exit 1
fi
oc -n openshift-image-registry get service image-registry -o name >/dev/null || {
    fail 'Internal OpenShift image registry service is unavailable'; exit 1;
}
for role in system:image-builder system:image-puller; do
    oc get clusterrole "$role" -o name >/dev/null || { fail "Required registry ClusterRole unavailable: $role"; exit 1; }
done
scc_json=$(oc get scc "$scc" -o json)
if ! jq -e '(.allowPrivilegedContainer != true) and (.runAsUser.type == "RunAsAny" or (.runAsUser.type == "MustRunAs" and .runAsUser.uid == 0)) and ((.allowedCapabilities // []) | any(. == "SETFCAP" or . == "*"))' <<<"$scc_json" >/dev/null; then
    fail "SCC $scc does not match the non-privileged Buildah task (UID 0 in a user namespace, SETFCAP, no privileged containers). Select an approved compatible SCC; do not broaden the pipeline SA."; exit 1
fi
builder_sa=auto-apps-container-builder
printf 'Buildspace: %s\nBuildah SA: %s\nAIB pull SA: %s/%s\nBuildah SCC: %s\n' "$NAMESPACE" "$builder_sa" "$aib_ns" "$aib_sa" "$scc"
if [[ "$check_only" != --check ]]; then
    # Keep every RoleBinding namespaced in the buildspace. Use the existing
    # standard registry roles. Only the dedicated builder can push; only the
    # named AIB SA is explicitly granted cross-project image pull access here.
    cat <<YAML | oc apply -f -
apiVersion: v1
kind: ServiceAccount
metadata:
  name: $builder_sa
  namespace: $NAMESPACE
---
apiVersion: image.openshift.io/v1
kind: ImageStream
metadata:
  name: auto-apps
  namespace: $NAMESPACE
---
apiVersion: v1
kind: ConfigMap
metadata:
  name: auto-apps-registry-ca
  namespace: $NAMESPACE
  annotations:
    service.beta.openshift.io/inject-cabundle: 'true'
---
apiVersion: rbac.authorization.k8s.io/v1
kind: Role
metadata:
  name: auto-apps-container-build-scc
  namespace: $NAMESPACE
rules:
- apiGroups: [security.openshift.io]
  resources: [securitycontextconstraints]
  resourceNames: ['$scc']
  verbs: [use]
---
apiVersion: rbac.authorization.k8s.io/v1
kind: RoleBinding
metadata:
  name: auto-apps-container-build-scc
  namespace: $NAMESPACE
roleRef:
  apiGroup: rbac.authorization.k8s.io
  kind: Role
  name: auto-apps-container-build-scc
subjects:
- kind: ServiceAccount
  name: $builder_sa
  namespace: $NAMESPACE
---
apiVersion: rbac.authorization.k8s.io/v1
kind: RoleBinding
metadata:
  name: auto-apps-container-image-builder
  namespace: $NAMESPACE
roleRef:
  apiGroup: rbac.authorization.k8s.io
  kind: ClusterRole
  name: system:image-builder
subjects:
- kind: ServiceAccount
  name: $builder_sa
  namespace: $NAMESPACE
---
apiVersion: rbac.authorization.k8s.io/v1
kind: RoleBinding
metadata:
  name: auto-apps-container-image-puller
  namespace: $NAMESPACE
roleRef:
  apiGroup: rbac.authorization.k8s.io
  kind: ClusterRole
  name: system:image-puller
subjects:
- kind: ServiceAccount
  name: $aib_sa
  namespace: $aib_ns
YAML
fi
oc -n "$NAMESPACE" get sa "$builder_sa" -o name >/dev/null || { fail 'Missing container builder ServiceAccount; run the grant script without --check'; exit 1; }
oc -n "$NAMESPACE" get imagestream auto-apps -o name >/dev/null || { fail 'Missing auto-apps ImageStream'; exit 1; }
# The service CA operator populates the ConfigMap asynchronously. A read-only
# check must not wait or change anything; bootstrap waits for at most 60s.
tries=1
[[ "$check_only" == --check ]] || tries=30
for ((i=1; i<=tries; i++)); do
    if bundle=$(oc -n "$NAMESPACE" get configmap auto-apps-registry-ca -o jsonpath='{.data.service-ca\.crt}') && [[ "$bundle" == *'-----BEGIN CERTIFICATE-----'* ]]; then break; fi
    if (( i == tries )); then fail 'Registry service CA not injected; inspect auto-apps-registry-ca and the OpenShift service-ca operator'; exit 1; fi
    sleep 2
done
# Impersonate with the standard service account groups to verify the effective
# permissions; never grant a broad role just to make the check succeed.
sa="system:serviceaccount:$NAMESPACE:$builder_sa"
builder=(--as="$sa" --as-group=system:serviceaccounts --as-group="system:serviceaccounts:$NAMESPACE" --as-group=system:authenticated)
sa="system:serviceaccount:$aib_ns:$aib_sa"
puller=(--as="$sa" --as-group=system:serviceaccounts --as-group="system:serviceaccounts:$aib_ns" --as-group=system:authenticated)
failed=0
require_access use "scc/$scc" -n "$NAMESPACE" "${builder[@]}" || failed=1
for verb in get update; do
    require_access "$verb" imagestreams.image.openshift.io/auto-apps --subresource=layers -n "$NAMESPACE" "${builder[@]}" || failed=1
done
require_access get imagestreams.image.openshift.io/auto-apps --subresource=layers -n "$NAMESPACE" "${puller[@]}" || failed=1
if (( failed )); then
    fail 'Buildah/AIB registry authorization check failed. Review the reported ServiceAccount permission and administrator impersonation rights.'; exit 1
fi
printf 'Buildah authorization and registry CA verified. Actual user-namespace admission, image pull/push and AIB registry access require the next PipelineRun.\n'
