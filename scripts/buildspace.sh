#!/usr/bin/env bash
# Configure the GitHub webhook as a delegated buildspace operator.
set +x
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/ci/buildspace-common.sh"
if (( $# > 1 )); then echo 'Usage: scripts/buildspace.sh (or GITHUB_PAT=... scripts/buildspace.sh)' >&2; exit 2; fi
require_tools oc git jq curl openssl sha256sum python3 base64
check_oc_login
resolve_buildspace
check_operator_access setup
read_buildspace_config
printf 'Configuring %s for %s\n' "$NAMESPACE" "$GIT_REPO"
if [[ ${GRANT_PLATFORM_USERS_EDIT:-0} == 1 ]]; then
    fail 'GRANT_PLATFORM_USERS_EDIT is no longer supported; use the explicit per-user grant script.'; exit 1
fi
GIT_PAT=${1:-${GITHUB_PAT:-}}
if [[ -z "$GIT_PAT" ]]; then read -r -s -p 'GitHub PAT: ' GIT_PAT; echo >&2; fi
[[ -n "$GIT_PAT" ]] || { fail 'GitHub PAT must not be empty'; exit 1; }
# Preserve webhook secret on rerun. Merge-patch only the two data keys of the
# existing Secret (no create permission or last-applied secret annotation).
WEBHOOK_SECRET=$(oc -n "$NAMESPACE" get secret github-webhook-config -o jsonpath='{.data.webhook\.secret}' | base64 -d)
[[ -n "$WEBHOOK_SECRET" ]] || WEBHOOK_SECRET=$(openssl rand -hex 32)
export GIT_PAT WEBHOOK_SECRET
# Check the GitHub credentials before changing the OpenShift Secret.
# Create or update only this repository's hook for the PaC endpoint. Leave
# unrelated webhooks intact. API errors fail the setup instead of being ignored.
api="https://api.github.com/repos/$GIT_REPO/hooks"
headers=(-H 'Accept: application/vnd.github+json' -H 'X-GitHub-Api-Version: 2022-11-28' -H "Authorization: Bearer $GIT_PAT")
# A repository cannot have multiple active hooks with the same target URL;
# scan paginated results rather than accidentally create a duplicate.
page=1
hook=''
while :; do
    hooks=$(curl --fail-with-body -sS "${headers[@]}" "$api?per_page=100&page=$page")
    found=$(jq -r --arg url "$PAC_ENDPOINT" '.[] | select(.config.url == $url) | .id' <<<"$hooks")
    if [[ -n "$found" ]]; then hook=$found; break; fi
    [[ $(jq length <<<"$hooks") == 100 ]] || break
    ((page+=1))
done
[[ "$hook" != *$'\n'* ]] || { echo 'Multiple matching webhooks; resolve manually' >&2; exit 1; }
python3 - <<'PY_PATCH' | oc -n "$NAMESPACE" patch secret github-webhook-config --type=merge --patch-file=/dev/stdin >/dev/null
import base64, json, os
print(json.dumps({'data': {key:base64.b64encode(os.environ[var].encode()).decode() for key,var in [('provider.token','GIT_PAT'),('webhook.secret','WEBHOOK_SECRET')]}}))
PY_PATCH
method=POST
[[ -z "$hook" ]] || { method=PATCH; api="$api/$hook"; }
# jq reads the secret from its environment, not process arguments.
jq -n --arg url "$PAC_ENDPOINT" '{name:"web",active:true,events:["push","pull_request","issue_comment","commit_comment"],config:{url:$url,content_type:"json",insecure_ssl:"0",secret:env.WEBHOOK_SECRET}}' \
  | curl --fail-with-body -sS "${headers[@]}" -X "$method" -H 'Content-Type: application/json' --data-binary @- "$api" >/dev/null
unset GIT_PAT WEBHOOK_SECRET GITHUB_PAT
printf 'Buildspace ready: %s\nPaC endpoint: %s\n' "$NAMESPACE" "$PAC_ENDPOINT"
