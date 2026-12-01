#!/usr/bin/env bash
# Promote ImageStream references within one OpenShift integrated registry.
# A versioned tag is retained; release and stable point at the same digest.
set +x
set -euo pipefail
fail() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }
: "${SOURCE_DIR:?}" "${BUILDSPACE:?}" "${RUN_NAME:?}" "${RUN_UID:?}" "${REVISION:?}" "${VALIDATED_REVISION:?}" "${APP_IMAGE:?}" "${DISK_IMAGE:?}" "${EVENT_TYPE:?}" "${TARGET_BRANCH:?}" "${RELEASE_IMAGE_RESULT:?}" "${RELEASE_TAG_RESULT:?}"
release_ns=auto-apps-release
registry=image-registry.openshift-image-registry.svc:5000
[[ "$EVENT_TYPE" == push && ( "$TARGET_BRANCH" == main || "$TARGET_BRANCH" == refs/heads/main ) ]] || fail 'Release publication requires a main push'
[[ "$REVISION" =~ ^[0-9a-f]{40,64}$ && "$VALIDATED_REVISION" == "$REVISION" ]] || fail 'Missing or mismatched runtime validation result'
[[ "$BUILDSPACE" =~ ^[a-z0-9]([a-z0-9-]*[a-z0-9])?$ && "$BUILDSPACE" != "$release_ns" ]] || fail 'Invalid source buildspace'
[[ "$RUN_UID" =~ ^[0-9a-f-]{36}$ && "$RUN_NAME" =~ ^[a-z0-9-]+$ ]] || fail 'Invalid PipelineRun identity'
repo="$registry/$BUILDSPACE/auto-apps"
digest=${APP_IMAGE#"$repo@"}
[[ "$APP_IMAGE" == "$repo@$digest" && "$digest" =~ ^sha256:[0-9a-f]{64}$ ]] || fail 'Expected the validated immutable buildspace image reference'
[[ "$DISK_IMAGE" =~ ^[a-zA-Z0-9._:/@+-]+$ ]] || fail 'Invalid validated disk image reference'
metadata="$SOURCE_DIR/.ci-artifacts/metadata.json"
[[ $(jq -er '.revision' "$metadata") == "$REVISION" ]] || fail 'RPM metadata does not match the validated revision'
version=$(jq -er '.version_release' "$metadata")
[[ "$version" =~ ^[0-9][A-Za-z0-9._-]{0,80}$ ]] || fail 'Invalid RPM release version'
jq -e --arg v "$version" '.packages["auto-apps"] == ("auto-apps-"+$v+".aarch64") and .packages["auto-apps-selinux"] == ("auto-apps-selinux-"+$v+".noarch")' "$metadata" >/dev/null || fail 'RPM version mismatch'
# Check the actual run-specific pushed tag, not a mutable shared latest tag.
source=$(oc -n "$BUILDSPACE" get imagestream auto-apps -o json)
actual=$(jq -er --arg t "run-$RUN_UID" '.status.tags[]? | select(.tag==$t) | .items[0].image' <<<"$source") || fail 'Run-specific source image tag missing'
[[ "$actual" == "$digest" ]] || fail 'Run-specific source tag no longer matches validated digest'
# A digest suffix distinguishes reruns with different dependency content.
tag="release-$version-${digest:7:16}"
release_ref="$registry/$release_ns/auto-apps@$digest"
echo "Promoting $APP_IMAGE to $release_ref ($tag, release, stable)"
# Update only the pre-created release ImageStream. All three desired tags are
# written in one optimistic-concurrency update; no create/delete permission.
# Local reference policy serves the digest through the destination repository.
# Retain a unique release tag even when the rolling aliases advance.
for attempt in 1 2 3 4 5; do
    current=$(oc -n "$release_ns" get imagestream auto-apps -o json)
    [[ $(jq -r '.metadata.annotations["auto-apps.dev/buildspace"] // ""' <<<"$current") == "$BUILDSPACE" ]] || fail 'Release ImageStream is not bound to this buildspace'
    # Never overwrite a release tag bound to different content (including an
    # unresolved spec entry). A 16-digit suffix collision fails closed.
    jq -e --arg t "$tag" --arg d "$digest" '
        all(.spec.tags[]? | select(.name==$t); .from.kind=="ImageStreamImage" and .from.name==("auto-apps@"+$d)) and
        all(.status.tags[]? | select(.tag==$t); .items[0].image==$d)
    ' <<<"$current" >/dev/null || fail "Release tag collision: $tag"
    updated=$(jq --arg t "$tag" --arg d "$digest" --arg ns "$BUILDSPACE" --arg rev "$REVISION" --arg version "$version" --arg run "$RUN_NAME" --arg disk "$DISK_IMAGE" '
      def ref($name): {name:$name, from:{kind:"ImageStreamImage",namespace:$ns,name:("auto-apps@"+$d)},referencePolicy:{type:"Local"},annotations:{"auto-apps.dev/revision":$rev,"auto-apps.dev/rpm-version":$version,"auto-apps.dev/pipeline-run":$run,"auto-apps.dev/validated-disk":$disk}};
      del(.status,.metadata.managedFields) |
      .spec.tags = ([.spec.tags[]? | select(.name!="release" and .name!="stable")] | if any(.[]; .name==$t) then . else .+[ref($t)] end) + [ref("release"),ref("stable")]
    ' <<<"$current")
    if output=$(printf '%s\n' "$updated" | oc -n "$release_ns" replace -f - 2>&1); then
        echo "$output"
        break
    fi
    printf '%s\n' "$output" >&2
    # A conflict is possible if another validated run promotes concurrently.
    [[ "$output" == *'Conflict'* || "$output" == *'the object has been modified'* ]] || fail 'Release ImageStream update failed'
    (( attempt < 5 )) || fail 'Release ImageStream update conflicted repeatedly'
    sleep 2
done
# Status is populated asynchronously by the image controller. Verify the
# destination tag and aliases, not just the successful spec update.
for attempt in {1..30}; do
    current=$(oc -n "$release_ns" get imagestream auto-apps -o json)
    if jq -e --arg t "$tag" --arg d "$digest" '
        . as $s | all([$t,"release","stable"][]; . as $name |
            any($s.spec.tags[]?; .name==$name and .from.name==("auto-apps@"+$d)) and
            any($s.status.tags[]?; .tag==$name and .items[0].image==$d))
    ' <<<"$current" >/dev/null; then
        printf '%s' "$release_ref" > "$RELEASE_IMAGE_RESULT"
        printf '%s' "$tag" > "$RELEASE_TAG_RESULT"
        echo "Published validated image: $release_ref"
        exit 0
    fi
    # An overlapping validated promotion may already have moved the rolling
    # aliases. Do not retry the write and roll them back. Report the conflict.
    if ! jq -e --arg d "$digest" 'all(.spec.tags[]? | select(.name=="release" or .name=="stable"); .from.name==("auto-apps@"+$d))' <<<"$current" >/dev/null; then
        fail 'Another promotion changed the rolling aliases; inspect the retained versioned release tag'
    fi
    sleep 2
done
fail 'Release ImageStream status did not resolve all expected tags to the validated digest'
