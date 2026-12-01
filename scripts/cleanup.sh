#!/usr/bin/env bash
# Only prune completed runs in this repository's own buildspace. Never remove
# all ImageBuilds in the shared automotive-dev-operator-system namespace.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/ci/buildspace-common.sh"
if (( $# > 1 )) || [[ ${1:-} != '' && ${1:-} != --delete ]]; then echo 'Usage: scripts/cleanup.sh [--delete]' >&2; exit 2; fi
require_tools oc git jq sha256sum
check_oc_login
resolve_buildspace
if [[ ${1:-} == --delete ]]; then
    check_operator_access cleanup-delete
else
    check_operator_access cleanup
    echo "Completed PipelineRuns in $NAMESPACE (dry-run; use --delete to remove):"
fi
runs=$(oc -n "$NAMESPACE" get pipelineruns.tekton.dev -o json | jq -r '.items[] | select(.status.completionTime != null) | .metadata.name')
while IFS= read -r run; do
    [[ -n "$run" ]] || continue
    if [[ ${1:-} == --delete ]]; then oc -n "$NAMESPACE" delete pipelineruns.tekton.dev "$run"; else printf '%s\n' "$run"; fi
done <<<"$runs"
echo 'ImageBuilds remain available for inspection; use caib image delete <exact-build-name> when no longer needed.'
