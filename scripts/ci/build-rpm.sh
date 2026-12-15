#!/usr/bin/env bash
# Build exactly the checked-out Git revision in the native ARM64 toolchain.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
repo=$PWD
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=safe.directory GIT_CONFIG_VALUE_0="$repo"
for cmd in git cmake ctest make g++ rpmbuild rpm checkmodule semodule_package python3 jq; do
    command -v "$cmd" >/dev/null || { echo "Missing build tool: $cmd" >&2; exit 1; }
done
[[ $(uname -m) == aarch64 ]] || { echo 'Native aarch64 builder required' >&2; exit 1; }
python3 -c 'import yaml' # configuration tests must not be silently skipped
python3 tests/ci/test_render_manifest.py
python3 tests/ci/test_boot_test.py
python3 tests/ci/test_validation_marker.py
python3 tests/ci/test_qmc_target_validation.py
python3 tests/ci/test_selinux_packaging.py
python3 tests/ci/test_buildah_pipeline.py
python3 tests/ci/test_release_promotion.py
[[ $(git rev-parse --is-shallow-repository) == false ]] || { echo 'Full Git history required for Makefile.rpm release calculation' >&2; exit 1; }
revision=$(git rev-parse HEAD)
[[ $revision == "${CI_REVISION:-$revision}" ]] || { echo 'Unexpected Git revision' >&2; exit 1; }
[[ -z $(git status --porcelain --untracked-files=no) ]] || { echo 'Tracked source is dirty' >&2; exit 1; }
# Do not reuse stale RPM/spec/source archives. Build in a private checkout from
# HEAD (the repository's Makefile uses git archive and git describe).
artifacts="$repo/.ci-artifacts"
rm -rf -- "$artifacts"
mkdir -p "$artifacts/repo" "$artifacts/app-context"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
export HOME="$work/home"
mkdir -p "$HOME"
git clone --quiet --no-hardlinks --no-checkout "$repo" "$work/source"
git -C "$work/source" checkout --quiet --detach "$revision"
cd "$work/source"
# Log the actual build inputs, not the caller's working-tree versions. The
# presentation preflight catches an incompletely committed source migration
# before CMake tries to generate targets for removed files.
printf 'CI: RPM source revision %s\n' "$(git rev-parse HEAD)"
sha256sum CMakeLists.txt auto-apps.spec.in
python3 tests/test-presentation-packaging.py
cmake -S . -B "$work/build" -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build "$work/build" --parallel "${CI_BUILD_JOBS:-2}"
ctest --test-dir "$work/build" --output-on-failure --no-tests=error
# The probe is CI-only; it is not added to the production RPM or public image.
g++ -std=c++17 -O2 -I. tests/ci/controller-probe.cpp -o "$artifacts/app-context/controller-probe" -lvsomeip3 -pthread
g++ -std=c++17 -O2 -I. tests/ci/video-probe.cpp -o "$artifacts/app-context/video-probe" -lvsomeip3 -pthread
make -f Makefile.rpm -B rpm
python3 "$repo/scripts/ci/collect-rpms.py" "$PWD" "$artifacts" "$revision"
cp "$repo/scripts/ci/Containerfile" "$artifacts/app-context/Containerfile"
