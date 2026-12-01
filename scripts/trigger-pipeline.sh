#!/usr/bin/env bash
# Re-deliver a signed push-style event for an already-pushed branch/commit.
# Like the example, this is intended for a trusted buildspace administrator.
set +x
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/ci/buildspace-common.sh"
(( $# <= 2 )) || { echo 'Usage: scripts/trigger-pipeline.sh [branch] [commit]' >&2; exit 2; }
branch=${1:-main}
git check-ref-format "refs/heads/$branch" >/dev/null
require_tools oc git jq curl python3 base64 sha256sum
check_oc_login
resolve_buildspace
check_operator_access trigger
read_buildspace_config
WEBHOOK_SECRET=$(oc -n "$NAMESPACE" get secret github-webhook-config -o jsonpath='{.data.webhook\.secret}' | base64 -d)
[[ -n "$WEBHOOK_SECRET" ]]
# Always resolve the remote, not a local unpushed commit.
git fetch --quiet origin "refs/heads/$branch"
remote_tip=$(git rev-parse FETCH_HEAD)
revision=$(git rev-parse --verify "${2:-$remote_tip}^{commit}")
git merge-base --is-ancestor "$revision" "$remote_tip" || { echo 'Commit is not reachable on the remote branch' >&2; exit 1; }
# Read the actual GitHub repository and actor data instead of inventing IDs.
provider=$(oc -n "$NAMESPACE" get secret github-webhook-config -o jsonpath='{.data.provider\.token}' | base64 -d)
headers=(-H "Authorization: Bearer $provider" -H 'Accept: application/vnd.github+json' -H 'X-GitHub-Api-Version: 2022-11-28')
repo=$(curl --fail-with-body -sS "${headers[@]}" "https://api.github.com/repos/$GIT_REPO")
actor=$(curl --fail-with-body -sS "${headers[@]}" https://api.github.com/user)
unset provider headers
payload=$(mktemp); response=$(mktemp)
trap 'rm -f -- "$payload" "$response"' EXIT
jq -n --arg ref "refs/heads/$branch" --arg sha "$revision" --arg ts "$(date -u +%FT%TZ)" --argjson repo "$repo" --argjson actor "$actor" '
 {ref:$ref,before:"0000000000000000000000000000000000000000",after:$sha,created:false,deleted:false,forced:false,repository:$repo,sender:$actor,
  pusher:{name:$actor.login,email:($actor.login+"@users.noreply.github.com")},
  head_commit:{id:$sha,distinct:true,message:"manual auto-apps CI trigger",timestamp:$ts,url:($repo.html_url+"/commit/"+$sha),author:{name:$actor.login,username:$actor.login},added:[],removed:[],modified:[".tekton/pr-build-validate.yaml"]},
  commits:[{id:$sha,distinct:true,message:"manual auto-apps CI trigger",timestamp:$ts,added:[],removed:[],modified:[".tekton/pr-build-validate.yaml"]}]}' > "$payload"
# Python HMAC avoids passing the webhook secret to openssl in argv.
export WEBHOOK_SECRET
signature=$(python3 - "$payload" <<'PY'
import hashlib,hmac,os,sys
print(hmac.new(os.environ['WEBHOOK_SECRET'].encode(),open(sys.argv[1],'rb').read(),hashlib.sha256).hexdigest())
PY
)
unset WEBHOOK_SECRET
code=$(curl -sS -o "$response" -w '%{http_code}' -X POST "$PAC_ENDPOINT" \
    -H 'Content-Type: application/json' -H 'User-Agent: auto-apps-trigger/1.0' \
    -H 'X-GitHub-Event: push' -H "X-GitHub-Delivery: $(cat /proc/sys/kernel/random/uuid)" \
    -H "X-Hub-Signature-256: sha256=$signature" --data-binary "@$payload")
cat "$response"; echo
[[ "$code" == 200 || "$code" == 201 || "$code" == 202 ]] || { echo "PaC returned HTTP $code" >&2; exit 1; }
echo "PaC accepted $GIT_REPO $branch @ $revision (HTTP $code)."
echo "oc get pipelineruns -n $NAMESPACE -w"
