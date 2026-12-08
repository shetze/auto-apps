#!/usr/bin/env bash
# Read-only verification as the actual delegated user, without a GitHub PAT.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/ci/buildspace-common.sh"
if (( $# > 1 )) || [[ ${1:-} != '' && ${1:-} != --cleanup ]]; then
    echo 'Usage: scripts/check-buildspace-access.sh [--cleanup]' >&2; exit 2
fi
require_tools oc git jq sha256sum
check_oc_login
resolve_buildspace
check_operator_access all
# The Project API has its own visibility filter. A successful PipelineRun
# query or a cluster-scoped authorization check cannot establish visibility.
# Test the actual project list as the delegated user, without impersonation.
if ! visible_projects=$(oc get projects.project.openshift.io -o json) ||
    ! jq -e --arg ns "$NAMESPACE" 'any(.items[]; .metadata.name == $ns)' <<<"$visible_projects" >/dev/null; then
    fail "Buildspace $NAMESPACE is not visible through the OpenShift Project API. Ask an administrator to rerun scripts/grant-buildspace-access.sh $OC_USER and retry after the project authorization cache has refreshed."
    exit 1
fi
if ! oc get "projects.project.openshift.io/$NAMESPACE" -o name >/dev/null; then
    fail "Buildspace $NAMESPACE is listed but its project details are inaccessible. Ask an administrator to check the project reader permissions."
    exit 1
fi
read_buildspace_config
if [[ ${1:-} == --cleanup ]]; then check_operator_access cleanup-delete; fi
printf 'Buildspace access verified for %s in %s (project visible; PaC: %s).\n' "$OC_USER" "$NAMESPACE" "$PAC_ENDPOINT"
# Do not request impersonation or extra registry/RBAC privileges for the human.
printf 'Runtime identities are NOT checked here. Run these read-only checks using an administrator context:\n'
printf '  scripts/grant-jumpstarter-access.sh --check\n  scripts/grant-container-build-access.sh --check\n  scripts/grant-release-access.sh --check\n'
