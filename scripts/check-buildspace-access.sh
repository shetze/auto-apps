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
read_buildspace_config
if [[ ${1:-} == --cleanup ]]; then check_operator_access cleanup-delete; fi
printf 'Buildspace access verified for %s in %s (PaC: %s).\n' "$OC_USER" "$NAMESPACE" "$PAC_ENDPOINT"
# Do not request impersonation or extra registry/RBAC privileges for the human.
printf 'Buildah runtime identities are checked separately by the administrator: scripts/grant-container-build-access.sh --check\n'
