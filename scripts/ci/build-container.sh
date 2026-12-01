#!/usr/bin/env bash
# Build and push exactly the per-run RPM context using the dedicated Tekton SA.
# Credentials are never stored in the shared PVC or Tekton results.
set +x
set -euo pipefail
umask 077
: "${RUN_NAME:?Missing PipelineRun name}"
: "${SOURCE_DIR:?Missing source workspace}"
: "${IMAGE_URL_RESULT:?Missing image-url result path}"
: "${IMAGE_DIGEST_RESULT:?Missing image-digest result path}"
: "${IMAGE_REF_RESULT:?Missing image-ref result path}"
registry=image-registry.openshift-image-registry.svc:5000
sa=/var/run/secrets/kubernetes.io/serviceaccount
cert_dir=/var/run/auto-apps/registry-ca
# Check the actual isolation, not merely the requested pod annotation. Never
# silently fall back to running as host UID 0 or a privileged build pod.
[[ $(id -u) == 0 ]] && awk '$1 == 0 && $2 != 0 && $3 > 0 { ok=1 } END { exit !ok }' /proc/self/uid_map || {
    echo 'Buildah requires UID 0 mapped to a nonzero host UID (CRI-O user namespace). Check build-container TaskRun annotations and SCC.' >&2; exit 1;
}
[[ $(uname -m) == aarch64 ]] || { echo 'Native aarch64 builder required' >&2; exit 1; }
command -v buildah >/dev/null
namespace=$(cat "$sa/namespace")
[[ "$namespace" =~ ^[a-z0-9]([a-z0-9-]*[a-z0-9])?$ ]] || { echo 'Invalid service account namespace' >&2; exit 1; }
[[ -s "$sa/token" && -s "$cert_dir/service-ca.crt" ]] || { echo 'Missing mounted service account token or injected registry service CA; run scripts/grant-container-build-access.sh' >&2; exit 1; }
context="$SOURCE_DIR/.ci-artifacts/app-context"
for f in Containerfile auto-apps.rpm controller-probe; do
    [[ -s "$context/$f" ]] || { echo "Missing build artifact: $context/$f" >&2; exit 1; }
done
[[ -s "$SOURCE_DIR/.ci-artifacts/metadata.json" ]] || { echo 'Missing RPM build metadata' >&2; exit 1; }
# Use a unique tag for the PipelineRun, never the shared latest tag.
run_hash=$(printf '%s/%s' "$namespace" "$RUN_NAME" | sha256sum | cut -c1-24)
repository="$registry/$namespace/auto-apps"
image="$repository:run-$run_hash"
# Storage is pod-local emptyDir, not the shared PVC. Use vfs to avoid nested
# overlayfs dependencies; chroot isolation is inside the CRI-O user namespace.
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export HOME="$tmp/home" XDG_RUNTIME_DIR="$tmp/runtime"
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"
export REGISTRY_AUTH_FILE="$tmp/auth.json"
build=(buildah --storage-driver=vfs --root /var/lib/containers/storage --runroot /var/lib/containers/run)
echo "Building ARM64 application container: $image"
"${build[@]}" version
# Use the mounted, short-lived token; do not pass it in an argument or log it.
"${build[@]}" login --authfile "$REGISTRY_AUTH_FILE" --cert-dir "$cert_dir" \
    --tls-verify=true --username serviceaccount --password-stdin "$registry" < "$sa/token"
"${build[@]}" bud --arch arm64 --isolation=chroot --format oci --no-cache \
    --tls-verify=true --authfile "$REGISTRY_AUTH_FILE" \
    --file "$context/Containerfile" --tag "$image" "$context"
echo "Pushing $image to the internal OpenShift registry"
"${build[@]}" push --authfile "$REGISTRY_AUTH_FILE" --cert-dir "$cert_dir" \
    --tls-verify=true --digestfile "$tmp/digest" "$image" "docker://$image"
digest=$(cat "$tmp/digest")
[[ "$digest" =~ ^sha256:[a-f0-9]{64}$ ]] || { echo 'Registry push did not return a valid image digest' >&2; exit 1; }
ref="$repository@$digest"
printf '%s' "$image" > "$IMAGE_URL_RESULT"
printf '%s' "$digest" > "$IMAGE_DIGEST_RESULT"
printf '%s' "$ref" > "$IMAGE_REF_RESULT"
echo "Published application image: $ref"
