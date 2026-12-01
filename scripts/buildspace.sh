#!/usr/bin/env bash
# Provision an auto-apps Pipelines-as-Code buildspace. Requires cluster admin
# and a GitHub token with repository webhook administration permissions.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/ci/buildspace-common.sh"
if (( $# > 1 )); then echo 'Usage: GITHUB_PAT=... scripts/buildspace.sh (or pass the PAT as one argument)' >&2; exit 2; fi
GIT_PAT=${1:-${GITHUB_PAT:-}}
if [[ -z "$GIT_PAT" ]]; then read -r -s -p 'GitHub PAT: ' GIT_PAT; echo >&2; fi
[[ -n "$GIT_PAT" ]]
for cmd in oc git jq curl openssl sha256sum python3; do command -v "$cmd" >/dev/null; done
resolve_buildspace
resolve_endpoints
oc whoami >/dev/null
echo "Configuring $NAMESPACE for $GIT_REPO"
oc create namespace "$NAMESPACE" --dry-run=client -o yaml | oc apply -f -
oc label namespace "$NAMESPACE" app.kubernetes.io/part-of=auto-apps --overwrite
# Wait for the OpenShift Pipelines operator to provision its service account.
for attempt in $(seq 1 60); do
    if oc -n "$NAMESPACE" get sa pipeline >/dev/null 2>&1; then break; fi
    sleep 5
done
oc -n "$NAMESPACE" get sa pipeline >/dev/null
for role in pipelines-access-role jumpstarter-access-role; do
    oc adm policy add-cluster-role-to-user "$role" "system:serviceaccount:$NAMESPACE:pipeline" -n "$NAMESPACE"
done
# No blanket platform-users edit grant by default. Opt in if your deployment
# actually requires it and every group member is trusted to run CI code.
if [[ ${GRANT_PLATFORM_USERS_EDIT:-0} == 1 ]]; then
    oc adm policy add-role-to-group edit platform-users -n "$NAMESPACE"
fi
oc -n "$NAMESPACE" create configmap jumpstarter-devspaces-config \
    --from-literal=JUMPSTARTER_GRPC_ENDPOINT="$JMP_GRPC_ENDPOINT" \
    --from-literal=JUMPSTARTER_LOGIN_ENDPOINT="$JMP_LOGIN_ENDPOINT" \
    --from-literal=JUMPSTARTER_NAMESPACE="$JUMPSTARTER_NAMESPACE" --dry-run=client -o yaml | oc apply -f -
oc -n "$NAMESPACE" create configmap builder-devspaces-config \
    --from-literal=CAIB_SERVER="$CAIB_SERVER" --from-literal=BUILDER_NAMESPACE="$BUILDER_NAMESPACE" --dry-run=client -o yaml | oc apply -f -
# Preserve webhook secret on re-run; use server-side apply to avoid storing
# secret content in a last-applied-configuration annotation.
WEBHOOK_SECRET=$(oc -n "$NAMESPACE" get secret github-webhook-config --ignore-not-found -o jsonpath='{.data.webhook\.secret}' | base64 -d)
[[ -n "$WEBHOOK_SECRET" ]] || WEBHOOK_SECRET=$(openssl rand -hex 32)
# Feed secret data through stdin, not command line arguments.
export GIT_PAT WEBHOOK_SECRET NAMESPACE
python3 - <<'PY' | oc apply --server-side --field-manager=auto-apps-buildspace -f -
import base64, json, os
print(json.dumps({'apiVersion':'v1','kind':'Secret','metadata':{'name':'github-webhook-config','namespace':os.environ['NAMESPACE']},'type':'Opaque','data':{key:base64.b64encode(os.environ[var].encode()).decode() for key,var in [('provider.token','GIT_PAT'),('webhook.secret','WEBHOOK_SECRET')]}}))
PY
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
method=POST
[[ -z "$hook" ]] || { method=PATCH; api="$api/$hook"; }
# jq reads the secret from its environment, not process arguments.
jq -n --arg url "$PAC_ENDPOINT" '{name:"web",active:true,events:["push","pull_request","issue_comment","commit_comment"],config:{url:$url,content_type:"json",insecure_ssl:"0",secret:env.WEBHOOK_SECRET}}' \
  | curl --fail-with-body -sS "${headers[@]}" -X "$method" -H 'Content-Type: application/json' --data-binary @- "$api" >/dev/null
unset GIT_PAT WEBHOOK_SECRET GITHUB_PAT
printf 'Buildspace ready: %s\nPaC endpoint: %s\n' "$NAMESPACE" "$PAC_ENDPOINT"
