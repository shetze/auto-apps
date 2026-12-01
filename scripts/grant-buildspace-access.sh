#!/usr/bin/env bash
# Administrative bootstrap and strictly namespaced delegation for a named user.
# Run from the repository with an authorized administrator's oc context.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/ci/buildspace-common.sh"
if (( $# < 1 || $# > 2 )) || [[ ${2:-} != '' && ${2:-} != --allow-cleanup ]] || [[ -z $1 || $1 == -* || $1 == system:* ]]; then
    echo 'Usage: scripts/grant-buildspace-access.sh <OpenShift-username> [--allow-cleanup]' >&2; exit 2
fi
user=$1
require_tools oc git jq sha256sum
check_oc_login
resolve_buildspace
resolve_endpoints
printf 'Administrator: %s\nRepository: %s\nBuildspace: %s\nDelegated user: %s\n' "$OC_USER" "$GIT_REPO" "$NAMESPACE" "$user"
# The pipeline's namespace parameter currently defaults to auto-jumpstarter.
# Do not silently provision a namespace different from the one used by the tasks.
if [[ "$JUMPSTARTER_NAMESPACE" != auto-jumpstarter ]]; then
    fail 'This bootstrap requires JUMPSTARTER_NAMESPACE=auto-jumpstarter, matching the existing PipelineRun parameter default. A different namespace requires adapting both the bootstrap and PipelineRun configuration.'; exit 1
fi
# Check platform roles before mutating anything. These are installed by the
# platform, not defined by this project. A local binding never grants rights
# in the shared builder or Jumpstarter namespace.
for role in pipelines-access-role jumpstarter-access-role; do
    if ! oc get clusterrole "$role" -o name >/dev/null; then
        fail "Required platform ClusterRole unavailable: $role. Ask the platform administrator to install/verify it."; exit 1
    fi
done
# Protect unrelated namespaces and repositories. Existing buildspaces from the
# previous auto-apps script have the same part-of label and Repository URL.
existing=$(oc get namespace "$NAMESPACE" --ignore-not-found -o json)
if [[ -z "$existing" ]]; then
    oc create namespace "$NAMESPACE"
    oc label namespace "$NAMESPACE" app.kubernetes.io/part-of=auto-apps --overwrite
else
    [[ $(jq -r '.metadata.labels["app.kubernetes.io/part-of"] // ""' <<<"$existing") == auto-apps ]] || {
        fail "Refusing to use existing namespace $NAMESPACE without app.kubernetes.io/part-of=auto-apps; verify ownership first."; exit 1;
    }
fi
old_config=$(oc -n "$NAMESPACE" get configmap auto-apps-buildspace --ignore-not-found -o jsonpath='{.data.GIT_REPO}')
[[ -z "$old_config" || "$old_config" == "$GIT_REPO" ]] || { fail "Namespace already configured for $old_config"; exit 1; }
old_repo=$(oc -n "$NAMESPACE" get "repositories.pipelinesascode.tekton.dev/$REPOSITORY_NAME" --ignore-not-found -o jsonpath='{.spec.url}')
[[ -z "$old_repo" || "$old_repo" == "https://github.com/$GIT_REPO" ]] || { fail "PaC Repository already configured for $old_repo"; exit 1; }
# Wait for the OpenShift Pipelines operator to provision its service account.
for attempt in $(seq 1 60); do
    if oc -n "$NAMESPACE" get sa pipeline >/dev/null 2>&1; then break; fi
    sleep 5
done
if ! oc -n "$NAMESPACE" get sa pipeline >/dev/null; then
    fail 'Pipeline service account was not provisioned or is inaccessible. Check the OpenShift Pipelines operator and administrator permissions.'; exit 1
fi
# Preserve the platform role contract from the original setup. Bind to the
# pipeline service account in the buildspace ONLY, never to the human user.
for role in pipelines-access-role jumpstarter-access-role; do
    cat <<YAML | oc apply -f -
apiVersion: rbac.authorization.k8s.io/v1
kind: RoleBinding
metadata:
  name: auto-apps-$role
  namespace: $NAMESPACE
roleRef:
  apiGroup: rbac.authorization.k8s.io
  kind: ClusterRole
  name: $role
subjects:
- kind: ServiceAccount
  name: pipeline
  namespace: $NAMESPACE
YAML
done
# Dynamic per-run client Secret names cannot be expressed as RBAC name prefixes.
# This local role covers only the explicit Secret CRUD required by the tasks.
cat <<YAML | oc apply -f -
apiVersion: rbac.authorization.k8s.io/v1
kind: Role
metadata:
  name: auto-apps-pipeline-secrets
  namespace: $NAMESPACE
rules:
- apiGroups: [""]
  resources: ["secrets"]
  verbs: ["create", "get", "delete"]
---
apiVersion: rbac.authorization.k8s.io/v1
kind: RoleBinding
metadata:
  name: auto-apps-pipeline-secrets
  namespace: $NAMESPACE
roleRef:
  apiGroup: rbac.authorization.k8s.io
  kind: Role
  name: auto-apps-pipeline-secrets
subjects:
- kind: ServiceAccount
  name: pipeline
  namespace: $NAMESPACE
YAML
# Endpoint discovery/configuration is the administrator's responsibility.
oc -n "$NAMESPACE" create configmap auto-apps-buildspace \
    --from-literal=GIT_REPO="$GIT_REPO" --from-literal=PAC_ENDPOINT="$PAC_ENDPOINT" --dry-run=client -o yaml | oc apply -f -
oc -n "$NAMESPACE" create configmap jumpstarter-devspaces-config \
    --from-literal=JUMPSTARTER_GRPC_ENDPOINT="$JMP_GRPC_ENDPOINT" \
    --from-literal=JUMPSTARTER_LOGIN_ENDPOINT="$JMP_LOGIN_ENDPOINT" \
    --from-literal=JUMPSTARTER_NAMESPACE="$JUMPSTARTER_NAMESPACE" --dry-run=client -o yaml | oc apply -f -
oc -n "$NAMESPACE" create configmap builder-devspaces-config \
    --from-literal=CAIB_SERVER="$CAIB_SERVER" --from-literal=BUILDER_NAMESPACE="$BUILDER_NAMESPACE" --dry-run=client -o yaml | oc apply -f -
# Precreate a placeholder without credentials, only if missing. Never replace
# an existing webhook Secret or expose its values in administrative output.
if [[ -z $(oc -n "$NAMESPACE" get secret github-webhook-config --ignore-not-found -o name) ]]; then
    oc -n "$NAMESPACE" create secret generic github-webhook-config
fi
# A PaC Repository already configured for this repo is safe to reconcile.
cat <<YAML | oc apply -f -
apiVersion: pipelinesascode.tekton.dev/v1alpha1
kind: Repository
metadata:
  name: $REPOSITORY_NAME
  namespace: $NAMESPACE
spec:
  url: https://github.com/$GIT_REPO
  git_provider:
    secret:
      name: github-webhook-config
      key: provider.token
    webhook_secret:
      name: github-webhook-config
      key: webhook.secret
YAML
# One shared Role per buildspace, one independently revocable binding per user.
# The delegated operator can neither create arbitrary Secrets nor grant access.
cat <<YAML | oc apply -f -
apiVersion: rbac.authorization.k8s.io/v1
kind: Role
metadata:
  name: auto-apps-buildspace-operator
  namespace: $NAMESPACE
rules:
- apiGroups: [""]
  resources: ["configmaps"]
  resourceNames: ["auto-apps-buildspace"]
  verbs: ["get"]
- apiGroups: ["pipelinesascode.tekton.dev"]
  resources: ["repositories"]
  resourceNames: ["$REPOSITORY_NAME"]
  verbs: ["get"]
- apiGroups: [""]
  resources: ["secrets"]
  resourceNames: ["github-webhook-config"]
  verbs: ["get", "patch"]
- apiGroups: ["tekton.dev"]
  resources: ["pipelineruns", "taskruns"]
  verbs: ["get", "list", "watch"]
- apiGroups: [""]
  resources: ["pods"]
  verbs: ["get", "list", "watch"]
- apiGroups: [""]
  resources: ["pods/log"]
  verbs: ["get"]
---
apiVersion: rbac.authorization.k8s.io/v1
kind: Role
metadata:
  name: auto-apps-buildspace-cleanup
  namespace: $NAMESPACE
rules:
- apiGroups: ["tekton.dev"]
  resources: ["pipelineruns"]
  verbs: ["delete"]
YAML
hash=$(printf '%s' "$user" | sha256sum | cut -c1-24)
operator_binding="auto-apps-operator-$hash"
cleanup_binding="auto-apps-cleanup-$hash"
bind_user() {
    local binding=$1 role=$2
    jq -n --arg ns "$NAMESPACE" --arg name "$binding" --arg user "$user" --arg role "$role" '
      {apiVersion:"rbac.authorization.k8s.io/v1",kind:"RoleBinding",metadata:{name:$name,namespace:$ns},roleRef:{apiGroup:"rbac.authorization.k8s.io",kind:"Role",name:$role},subjects:[{kind:"User",apiGroup:"rbac.authorization.k8s.io",name:$user}]}' | oc apply -f -
}
bind_user "$operator_binding" auto-apps-buildspace-operator
if [[ ${2:-} == --allow-cleanup ]]; then
    bind_user "$cleanup_binding" auto-apps-buildspace-cleanup
else
    # Rerunning without the optional flag does not implicitly revoke access.
    echo 'Cleanup deletion not granted by this invocation (existing bindings are unchanged).'
fi
printf 'User grant installed: %s\nRevoke with: oc -n %q delete rolebinding %q %q --ignore-not-found\n' "$operator_binding" "$NAMESPACE" "$operator_binding" "$cleanup_binding"
# Verify the explicit Kubernetes operations of the existing tasks using the
# pipeline identity (including its usual authenticated groups). The CAIB API,
# Jumpstarter token issuance, SCCs and other operator behavior are installation
# specific; do not invent broader grants in shared namespaces to pass a check.
sa="system:serviceaccount:$NAMESPACE:pipeline"
impersonate=(--as="$sa" --as-group=system:serviceaccounts --as-group="system:serviceaccounts:$NAMESPACE" --as-group=system:authenticated)
failed=0
for verb in create get delete; do
    require_access "$verb" secrets -n "$NAMESPACE" "${impersonate[@]}" || failed=1
    require_access "$verb" clients.jumpstarter.dev -n "$JUMPSTARTER_NAMESPACE" "${impersonate[@]}" || failed=1
done
if (( failed )); then
    fail "Human-user grant installed, but pipeline service-account authorization could not be verified. Check the reported permissions and impersonation rights. The platform administrator must authorize the actual Jumpstarter/CAIB service access; no shared-namespace or cluster-wide grants were added automatically."
    exit 1
fi
# Provision the dedicated Buildah identity and registry access. This migration
# also runs independently on an already configured buildspace, without a PAT.
"$(dirname "${BASH_SOURCE[0]}")/grant-container-build-access.sh"
printf 'Buildspace provisioned; user %s can now log in and run scripts/check-buildspace-access.sh and scripts/buildspace.sh.\n' "$user"
