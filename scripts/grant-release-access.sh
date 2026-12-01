#!/usr/bin/env bash
# Administrative opt-in: create a dedicated release stream and grant promotion.
# No registry push rights or cluster-wide grants for the publisher.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/ci/buildspace-common.sh"
if (( $# > 1 )) || [[ ${1:-} != '' && ${1:-} != --check ]]; then
    echo 'Usage: scripts/grant-release-access.sh [--check]' >&2; exit 2
fi
check_only=${1:-}
require_tools oc git jq sha256sum
check_oc_login
resolve_buildspace
release_ns=auto-apps-release
publisher=auto-apps-release-publisher
[[ "$NAMESPACE" != "$release_ns" ]] || { fail 'Buildspace and release namespace must be distinct'; exit 1; }
ns=$(oc get namespace "$NAMESPACE" -o json)
[[ $(jq -r '.metadata.labels["app.kubernetes.io/part-of"] // ""' <<<"$ns") == auto-apps ]] || { fail 'Not an auto-apps buildspace'; exit 1; }
repo=$(oc -n "$NAMESPACE" get "repositories.pipelinesascode.tekton.dev/$REPOSITORY_NAME" -o jsonpath='{.spec.url}')
[[ "$repo" == "https://github.com/$GIT_REPO" ]] || { fail 'PaC Repository URL mismatch'; exit 1; }
oc -n "$NAMESPACE" get imagestream auto-apps -o name >/dev/null
configured_builder=$(oc -n "$NAMESPACE" get configmap builder-devspaces-config -o jsonpath='{.data.BUILDER_NAMESPACE}')
aib_ns=${AIB_NAMESPACE:-${configured_builder:-automotive-dev-operator-system}}
aib_sa=${AIB_SERVICE_ACCOUNT:-ado-build}
[[ -z "$configured_builder" || "$aib_ns" == "$configured_builder" ]] || { fail 'AIB namespace differs from buildspace configuration'; exit 1; }
for name in "$aib_ns" "$aib_sa"; do
    [[ "$name" =~ ^[a-z0-9]([a-z0-9.-]*[a-z0-9])?$ ]] || { fail "Invalid Kubernetes name: $name"; exit 1; }
done
oc -n "$aib_ns" get sa "$aib_sa" -o name >/dev/null
oc get clusterrole system:image-puller -o name >/dev/null
# A release namespace is not adopted automatically. Bind it to exactly one
# originating buildspace; otherwise different projects could overwrite stable.
release=$(oc get namespace "$release_ns" --ignore-not-found -o json)
if [[ -z "$release" ]]; then
    [[ "$check_only" != --check ]] || { fail 'Release namespace missing; run without --check'; exit 1; }
    cat <<YAML | oc create -f -
apiVersion: v1
kind: Namespace
metadata:
  name: $release_ns
  labels:
    app.kubernetes.io/part-of: auto-apps
  annotations:
    auto-apps.dev/buildspace: $NAMESPACE
    auto-apps.dev/repository: $GIT_REPO
YAML
else
    jq -e --arg ns "$NAMESPACE" --arg repo "$GIT_REPO" '.metadata.labels["app.kubernetes.io/part-of"]=="auto-apps" and .metadata.annotations["auto-apps.dev/buildspace"]==$ns and .metadata.annotations["auto-apps.dev/repository"]==$repo' <<<"$release" >/dev/null || { fail "Refusing to adopt unrelated release namespace $release_ns"; exit 1; }
fi
stream=$(oc -n "$release_ns" get imagestream auto-apps --ignore-not-found -o json)
if [[ -z "$stream" ]]; then
    [[ "$check_only" != --check ]] || { fail 'Release ImageStream missing; run without --check'; exit 1; }
    cat <<YAML | oc create -f -
apiVersion: image.openshift.io/v1
kind: ImageStream
metadata:
  name: auto-apps
  namespace: $release_ns
  annotations:
    auto-apps.dev/buildspace: $NAMESPACE
YAML
else
    [[ $(jq -r '.metadata.annotations["auto-apps.dev/buildspace"] // ""' <<<"$stream") == "$NAMESPACE" ]] || { fail 'Refusing to adopt unrelated release ImageStream'; exit 1; }
fi
if [[ "$check_only" != --check ]]; then
    # Do not apply a fresh empty ImageStream over existing release tags.
    cat <<YAML | oc apply -f -
apiVersion: v1
kind: ServiceAccount
metadata:
  name: $publisher
  namespace: $NAMESPACE
---
apiVersion: rbac.authorization.k8s.io/v1
kind: Role
metadata:
  name: auto-apps-release-source
  namespace: $NAMESPACE
rules:
- apiGroups: [image.openshift.io]
  resources: [imagestreams, imagestreams/layers]
  resourceNames: [auto-apps]
  verbs: [get]
---
apiVersion: rbac.authorization.k8s.io/v1
kind: RoleBinding
metadata:
  name: auto-apps-release-source
  namespace: $NAMESPACE
roleRef:
  apiGroup: rbac.authorization.k8s.io
  kind: Role
  name: auto-apps-release-source
subjects:
- kind: ServiceAccount
  name: $publisher
  namespace: $NAMESPACE
---
apiVersion: rbac.authorization.k8s.io/v1
kind: Role
metadata:
  name: auto-apps-release-promote
  namespace: $release_ns
rules:
- apiGroups: [image.openshift.io]
  resources: [imagestreams]
  resourceNames: [auto-apps]
  verbs: [get, update]
---
apiVersion: rbac.authorization.k8s.io/v1
kind: RoleBinding
metadata:
  name: auto-apps-release-promote
  namespace: $release_ns
roleRef:
  apiGroup: rbac.authorization.k8s.io
  kind: Role
  name: auto-apps-release-promote
subjects:
- kind: ServiceAccount
  name: $publisher
  namespace: $NAMESPACE
---
apiVersion: rbac.authorization.k8s.io/v1
kind: RoleBinding
metadata:
  name: auto-apps-release-aib-puller
  namespace: $release_ns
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
oc -n "$NAMESPACE" get sa "$publisher" -o name >/dev/null
as_publisher=(--as="system:serviceaccount:$NAMESPACE:$publisher" --as-group=system:serviceaccounts --as-group="system:serviceaccounts:$NAMESPACE" --as-group=system:authenticated)
as_aib=(--as="system:serviceaccount:$aib_ns:$aib_sa" --as-group=system:serviceaccounts --as-group="system:serviceaccounts:$aib_ns" --as-group=system:authenticated)
require_access get imagestreams.image.openshift.io/auto-apps -n "$NAMESPACE" "${as_publisher[@]}"
require_access get imagestreams.image.openshift.io/auto-apps --subresource=layers -n "$NAMESPACE" "${as_publisher[@]}"
for verb in get update; do
    require_access "$verb" imagestreams.image.openshift.io/auto-apps -n "$release_ns" "${as_publisher[@]}"
done
require_access get imagestreams.image.openshift.io/auto-apps --subresource=layers -n "$release_ns" "${as_aib[@]}"
printf 'Release access verified: %s/auto-apps; publisher %s/%s; AIB puller %s/%s\n' "$release_ns" "$NAMESPACE" "$publisher" "$aib_ns" "$aib_sa"
echo 'Only grant this setup for trusted CI code. PaC when expressions are workflow gates, not an authorization boundary.'
