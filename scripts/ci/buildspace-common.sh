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
resolve_endpoints() {
    local console base
    console=$(oc whoami --show-console)
    base=${console#https://console-openshift-console.}
    base=${base%/}
    [[ "$base" != "$console" || -n ${PAC_ENDPOINT:-} ]] || { echo 'Set PAC_ENDPOINT for a nonstandard console route' >&2; return 1; }
    BUILDER_NAMESPACE=${BUILDER_NAMESPACE:-automotive-dev-operator-system}
    JUMPSTARTER_NAMESPACE=${JUMPSTARTER_NAMESPACE:-auto-jumpstarter}
    PAC_ENDPOINT=${PAC_ENDPOINT:-https://pipelines-as-code-controller-openshift-pipelines.$base}
    CAIB_SERVER=${CAIB_SERVER:-https://ado-build-api-$BUILDER_NAMESPACE.$base}
    JMP_GRPC_ENDPOINT=${JMP_GRPC_ENDPOINT:-grpc.$JUMPSTARTER_NAMESPACE.$base}
    JMP_LOGIN_ENDPOINT=${JMP_LOGIN_ENDPOINT:-login.$JUMPSTARTER_NAMESPACE.$base}
}
