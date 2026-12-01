#!/usr/bin/env bash
# Shared identity calculation for the setup, trigger and cleanup commands.
resolve_buildspace() {
    local remote slug hash
    remote=$(git remote get-url origin)
    case "$remote" in
        https://github.com/*) GIT_REPO=${remote#https://github.com/} ;;
        git@github.com:*) GIT_REPO=${remote#git@github.com:} ;;
        ssh://git@github.com/*) GIT_REPO=${remote#ssh://git@github.com/} ;;
        *) echo "Unsupported origin: expected a GitHub repository" >&2; return 1 ;;
    esac
    GIT_REPO=${GIT_REPO%.git}
    [[ "$GIT_REPO" =~ ^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$ ]] || { echo 'Invalid GitHub repository' >&2; return 1; }
    slug=$(printf '%s' "$GIT_REPO" | tr '[:upper:]' '[:lower:]' | sed -E 's/[^a-z0-9-]+/-/g; s/-+/-/g; s/^-//; s/-$//')
    # Retain example naming for typical repository names. Long ones get a
    # hash to avoid truncation collisions. Leave room for the -pac suffix.
    if (( ${#slug} > 48 )); then
        hash=$(printf '%s' "$GIT_REPO" | sha256sum | cut -c1-8)
        slug="${slug:0:39}-$hash"
    fi
    NAMESPACE=${BUILDSPACE_NAMESPACE:-buildspace-$slug}
    [[ "$NAMESPACE" =~ ^[a-z0-9]([a-z0-9-]{0,57}[a-z0-9])?$ ]] || { echo 'Invalid buildspace namespace' >&2; return 1; }
    REPOSITORY_NAME="$NAMESPACE-pac"
}
# Used only by the administrator. Fully specified endpoints require no access
# to openshift-config-managed/console-public.
resolve_endpoints() {
    local console base
    BUILDER_NAMESPACE=${BUILDER_NAMESPACE:-automotive-dev-operator-system}
    JUMPSTARTER_NAMESPACE=${JUMPSTARTER_NAMESPACE:-auto-jumpstarter}
    if [[ -z ${PAC_ENDPOINT:-} || -z ${CAIB_SERVER:-} || -z ${JMP_GRPC_ENDPOINT:-} || -z ${JMP_LOGIN_ENDPOINT:-} ]]; then
        if ! console=$(oc whoami --show-console); then
            fail 'Cannot discover OpenShift console route. Check cluster authentication and get access to configmap console-public in openshift-config-managed, or set PAC_ENDPOINT, CAIB_SERVER, JMP_GRPC_ENDPOINT and JMP_LOGIN_ENDPOINT explicitly.'
            return 1
        fi
        if [[ ! "$console" =~ ^https://console-openshift-console\.([^/[:space:]]+)/?$ ]]; then
            fail 'Nonstandard OpenShift console route; specify all four endpoint variables explicitly.'; return 1
        fi
        base=${BASH_REMATCH[1]}
        PAC_ENDPOINT=${PAC_ENDPOINT:-https://pipelines-as-code-controller-openshift-pipelines.$base}
        CAIB_SERVER=${CAIB_SERVER:-https://ado-build-api-$BUILDER_NAMESPACE.$base}
        JMP_GRPC_ENDPOINT=${JMP_GRPC_ENDPOINT:-grpc.$JUMPSTARTER_NAMESPACE.$base}
        JMP_LOGIN_ENDPOINT=${JMP_LOGIN_ENDPOINT:-login.$JUMPSTARTER_NAMESPACE.$base}
    fi
    [[ "$PAC_ENDPOINT" =~ ^https://[^[:space:]]+$ && "$CAIB_SERVER" =~ ^https://[^[:space:]]+$ ]] || { fail 'PAC_ENDPOINT and CAIB_SERVER must be HTTPS URLs'; return 1; }
    [[ -n "$JMP_GRPC_ENDPOINT" && -n "$JMP_LOGIN_ENDPOINT" ]] || { fail 'Jumpstarter endpoints must be nonempty'; return 1; }
}

# Authentication and authorization are distinct. Never request a GitHub PAT
# until these checks and the required OpenShift resource reads succeed.
fail() { printf 'ERROR: %s\n' "$*" >&2; return 1; }
require_tools() {
    local cmd
    for cmd in "$@"; do
        command -v "$cmd" >/dev/null || { fail "Required executable not found: $cmd"; return 1; }
    done
}
check_oc_login() {
    local result
    if ! result=$(oc whoami) || [[ -z "$result" ]]; then
        printf 'ERROR: OpenShift authentication failed for context %s.\n%s\nRun oc login against the intended cluster and retry. No GitHub token is needed yet.\n' \
            "$(oc config current-context 2>/dev/null || printf unknown)" "${result:-See oc error above.}" >&2
        return 1
    fi
    OC_USER=$result
    printf 'OpenShift: %s (%s)\n' "$OC_USER" "$(oc whoami --show-server 2>/dev/null || printf 'server unknown')" >&2
}
require_access() {
    local verb=$1 resource=$2; shift 2
    local result
    if ! result=$(oc auth can-i "$verb" "$resource" "$@" 2>&1); then
        printf 'ERROR: OpenShift access check failed: oc auth can-i %s %s %s\n%s\n' "$verb" "$resource" "$*" "$result" >&2
        return 1
    fi
    # Some oc releases may report 'no' without a nonzero exit code.
    if [[ ${result##*$'\n'} != yes ]]; then
        printf 'ERROR: OpenShift access denied: %s %s %s\n%s\n' "$verb" "$resource" "$*" "$result" >&2
        return 1
    fi
}
check_operator_access() {
    local mode=${1:-setup} failed=0 verb resource
    if [[ "$mode" == setup || "$mode" == trigger || "$mode" == all ]]; then
        require_access get configmaps/auto-apps-buildspace -n "$NAMESPACE" || failed=1
        require_access get "repositories.pipelinesascode.tekton.dev/$REPOSITORY_NAME" -n "$NAMESPACE" || failed=1
        require_access get secrets/github-webhook-config -n "$NAMESPACE" || failed=1
    fi
    if [[ "$mode" == setup || "$mode" == all ]]; then
        require_access patch secrets/github-webhook-config -n "$NAMESPACE" || failed=1
    fi
    if [[ "$mode" == all ]]; then
        for resource in pipelineruns.tekton.dev taskruns.tekton.dev pods; do
            for verb in get list watch; do
                require_access "$verb" "$resource" -n "$NAMESPACE" || failed=1
            done
        done
        require_access get pods --subresource=log -n "$NAMESPACE" || failed=1
    fi
    if [[ "$mode" == cleanup || "$mode" == cleanup-delete ]]; then
        require_access list pipelineruns.tekton.dev -n "$NAMESPACE" || failed=1
    fi
    if [[ "$mode" == cleanup-delete ]]; then
        require_access delete pipelineruns.tekton.dev -n "$NAMESPACE" || failed=1
    fi
    if (( failed )); then
        printf 'Ask an authorized cluster administrator to run scripts/grant-buildspace-access.sh %q in this repository. For cleanup deletion add --allow-cleanup.\nNamespace: %s\n' "$OC_USER" "$NAMESPACE" >&2
        return 1
    fi
}
read_buildspace_config() {
    local config repo endpoint actual
    if ! config=$(oc -n "$NAMESPACE" get configmap auto-apps-buildspace -o json); then
        fail "Buildspace configuration missing or inaccessible in $NAMESPACE; ask the administrator to run scripts/grant-buildspace-access.sh."
        return 1
    fi
    repo=$(jq -er '.data.GIT_REPO' <<<"$config") || return 1
    endpoint=$(jq -er '.data.PAC_ENDPOINT' <<<"$config") || return 1
    [[ "$repo" == "$GIT_REPO" ]] || { fail "Buildspace belongs to $repo, not $GIT_REPO"; return 1; }
    if [[ -n ${PAC_ENDPOINT:-} && "$PAC_ENDPOINT" != "$endpoint" ]]; then
        fail 'PAC_ENDPOINT differs from the administrator-provisioned endpoint. Ask the administrator to update the configuration.'; return 1
    fi
    PAC_ENDPOINT=$endpoint
    [[ "$PAC_ENDPOINT" =~ ^https://[^[:space:]]+$ ]] || { fail 'Invalid PaC HTTPS endpoint in buildspace configuration'; return 1; }
    actual=$(oc -n "$NAMESPACE" get "repositories.pipelinesascode.tekton.dev/$REPOSITORY_NAME" -o jsonpath='{.spec.url}') || return 1
    [[ "$actual" == "https://github.com/$GIT_REPO" ]] || { fail "PaC Repository URL mismatch: $actual"; return 1; }
    # The administrator creates this exact object; operators cannot create arbitrary secrets.
    if ! oc -n "$NAMESPACE" get secret github-webhook-config -o name >/dev/null; then
        fail 'Webhook Secret is missing or inaccessible; ask the administrator to provision the buildspace.'; return 1
    fi
}
