#!/usr/bin/env bash
# Replays the Linux job from .github/workflows/build.yml inside the CI image.
#
# The repository is bind-mounted read-only at /repo. It is staged into a
# writable workspace, with JUCE and deps/ replaced by the checkouts baked into
# the image, so the CI run never touches the working copy.
#
# Mount points (all overridable):
#   /repo      repository under test (read-only)
#   /workspace writable staging area; mount build/ as a volume to cache builds
#   /out       artefacts to keep (dist/ and ui-snapshots/ are copied here)
#
# Exit status is 0 only when every CI step and every built-in assertion passes.

set -euo pipefail

# Never let git refresh its index: the repository is mounted read-only.
export GIT_OPTIONAL_LOCKS=0

readonly REPO_MOUNT="${REPO_MOUNT:-/repo}"
readonly DEPS_ROOT="${NAMERRY_DEPS:-/opt/namberry-deps}"
readonly WORKSPACE="${NAMERRY_WORKSPACE:-/workspace}"
readonly SOURCE_DIR="${WORKSPACE}/source"
readonly BUILD_DIR="${WORKSPACE}/build"
readonly OUT_DIR="${NAMERRY_OUT:-/out}"
readonly CONFIG=Release

step() { printf '\n==> %s\n' "$*"; }
info() { printf '    %s\n' "$*"; }
die()  { printf '\nERROR: %s\n' "$*" >&2; exit 1; }

# Mode list is copied verbatim from the workflow. If CI changes, change it here.
readonly OFFLINE_MODES=(
    reference reverb-dry reverb-ir reverb-ir-state
    delay-feedback delay-reset delay-ping-pong delay-character
    room chorus-ensemble modulation fx-state preset compressor
    feedbacker impersonator acoustic-sim acoustic-auto-off tone-match
    ir-level ir-state post-eq post-eq-state spectrum dry-center
    detector detected-stage pitch pitch-low pitch-robust pitch-blocks pitch-chords
)
readonly STRETCH_MODES=(
    detected-stage pitch pitch-low pitch-robust pitch-blocks pitch-chords
)

[[ -f "${REPO_MOUNT}/CMakeLists.txt" ]] \
    || die "${REPO_MOUNT} does not look like the NAMBerry repository (no CMakeLists.txt)"
[[ -d "${DEPS_ROOT}/JUCE" ]] \
    || die "${DEPS_ROOT}/JUCE is missing; rebuild the image from the Dockerfile"

# ---------------------------------------------------------------------------
# Source fingerprint
# ---------------------------------------------------------------------------
step "Source fingerprint"
commit="unknown"
dirty="unknown"
if git -C "${REPO_MOUNT}" rev-parse --git-dir >/dev/null 2>&1; then
    commit="$(git -C "${REPO_MOUNT}" rev-parse HEAD)"
    dirty="$(git -C "${REPO_MOUNT}" status --porcelain | wc -l | tr -d ' ')"
    info "commit ${commit}"
    info "uncommitted files: ${dirty}"
    if [[ "${dirty}" != "0" ]]; then
        echo "WARNING: the working tree has uncommitted changes; CI would test" >&2
        echo "         the pushed commit instead. This run covers the local tree." >&2
    fi
else
    info "no git metadata in ${REPO_MOUNT}"
fi

# ---------------------------------------------------------------------------
# Stage sources (same tree layout CI checks out)
# ---------------------------------------------------------------------------
step "Stage sources into ${SOURCE_DIR}"
mkdir -p "${SOURCE_DIR}"
rsync -a --delete \
    --exclude='/.git/' \
    --exclude='/JUCE/' \
    --exclude='/deps/' \
    --exclude='/build/' \
    --exclude='/build-*/' \
    --exclude='/cmake-build-*/' \
    --exclude='/dist/' \
    --exclude='/ui-snapshots/' \
    --exclude='/NAMberry' \
    "${REPO_MOUNT}/" "${SOURCE_DIR}/"

step "Link pinned third-party dependencies"
rm -rf "${SOURCE_DIR}/JUCE" "${SOURCE_DIR}/deps"
ln -s "${DEPS_ROOT}/JUCE" "${SOURCE_DIR}/JUCE"
mkdir -p "${SOURCE_DIR}/deps"
for dep in NeuralAudio signalsmith-stretch signalsmith-linear; do
    ln -s "${DEPS_ROOT}/deps/${dep}" "${SOURCE_DIR}/deps/${dep}"
done
for dep in JUCE deps/NeuralAudio deps/signalsmith-stretch deps/signalsmith-linear; do
    [[ -e "${SOURCE_DIR}/${dep}/.git" ]] \
        || die "staged dependency ${dep} is not a git checkout"
done

step "Toolchain"
cmake --version | head -n 1
c++ --version | head -n 1
git --version
info "jobserver slots: $(nproc)"

# ---------------------------------------------------------------------------
# Configure and build (workflow steps "Configure" + "Build ...")
# ---------------------------------------------------------------------------
step "Configure"
cmake -S "${SOURCE_DIR}" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE="${CONFIG}"

step "Build Standalone, VST3 and test tools"
cmake --build "${BUILD_DIR}" --config "${CONFIG}" --target \
    NAMBerry_Standalone NAMBerry_VST3 NAMBerryOfflineTest NAMBerryUiSnapshot \
    -j"$(nproc)"

info "Asserting build artefacts"
STANDALONE="${BUILD_DIR}/NAMBerry_artefacts/${CONFIG}/Standalone/NAMberry"
VST3_DIR="${BUILD_DIR}/NAMBerry_artefacts/${CONFIG}/VST3/NAMberry.vst3"
VST3_SO="${VST3_DIR}/Contents/x86_64-linux/NAMberry.so"
TEST="${BUILD_DIR}/NAMBerryOfflineTest_artefacts/${CONFIG}/NAMBerryOfflineTest"
SNAPSHOT_TOOL="${BUILD_DIR}/NAMBerryUiSnapshot_artefacts/${CONFIG}/NAMBerryUiSnapshot"

[[ -x "${STANDALONE}" ]] || die "standalone binary missing: ${STANDALONE}"
[[ -f "${VST3_SO}" ]]    || die "VST3 bundle missing: ${VST3_SO}"
[[ -x "${TEST}" ]]       || die "offline test binary missing: ${TEST}"
[[ -x "${SNAPSHOT_TOOL}" ]] || die "UI snapshot tool missing: ${SNAPSHOT_TOOL}"
info "standalone, VST3, offline test and snapshot tool are present"

# ---------------------------------------------------------------------------
# Offline DSP tests (workflow step "Run offline DSP tests")
# ---------------------------------------------------------------------------
step "Run offline DSP tests"
info "smoke (no arguments)"
"${TEST}"
executed_offline=0
for mode in "${OFFLINE_MODES[@]}"; do
    info "${mode}"
    "${TEST}" "--${mode}"
    executed_offline=$(( executed_offline + 1 ))
done
info "all ${executed_offline} offline modes passed"

# ---------------------------------------------------------------------------
# Stretch fallback pass (workflow step "Run pitch tests with the Stretch ...")
# ---------------------------------------------------------------------------
step "Run pitch tests with the Stretch fallback engine"
export NAMBERRY_PITCH_ENGINE=stretch
executed_stretch=0
for mode in "${STRETCH_MODES[@]}"; do
    info "${mode} (stretch)"
    "${TEST}" "--${mode}"
    executed_stretch=$(( executed_stretch + 1 ))
done
unset NAMBERRY_PITCH_ENGINE
info "all ${executed_stretch} stretch pitch modes passed"

# ---------------------------------------------------------------------------
# SVG font independence (workflow step "Verify embedded SVGs ...")
# ---------------------------------------------------------------------------
step "Verify embedded SVGs are font-independent"
if grep -R "<text" "${SOURCE_DIR}"/src/*.svg; then
    die "SVG <text> requires a system font; convert text to paths instead."
fi
info "no SVG <text> elements"

# ---------------------------------------------------------------------------
# UI snapshots (workflow steps "Run UI snapshot" + "Upload UI snapshots")
# ---------------------------------------------------------------------------
step "Run UI snapshot"
SNAPSHOT_DIR="${SOURCE_DIR}/ui-snapshots"
mkdir -p "${SNAPSHOT_DIR}"
xvfb-run -a -s "-screen 0 1280x800x24" "${SNAPSHOT_TOOL}" "${SNAPSHOT_DIR}"

EXPECTED_SNAPSHOTS=(pre-fx envelope-phase boost amp ir post-eq post-fx browser browser-ir)
for name in "${EXPECTED_SNAPSHOTS[@]}"; do
    [[ -s "${SNAPSHOT_DIR}/${name}.png" ]] \
        || die "UI snapshot missing or empty: ${name}.png"
done
info "${#EXPECTED_SNAPSHOTS[@]} UI snapshots written"

# ---------------------------------------------------------------------------
# Packaging (workflow step "Package release assets")
# ---------------------------------------------------------------------------
step "Package release assets"
DIST_DIR="${SOURCE_DIR}/dist"
rm -rf "${DIST_DIR}"
mkdir -p "${DIST_DIR}/NAMberry-linux-standalone"
cp "${STANDALONE}" "${DIST_DIR}/NAMberry-linux-standalone/"
cp "${SOURCE_DIR}/README.md" "${SOURCE_DIR}/LICENSE" "${DIST_DIR}/NAMberry-linux-standalone/"
cp -r "${SOURCE_DIR}/docs" "${DIST_DIR}/NAMberry-linux-standalone/"

(
    cd "${BUILD_DIR}/NAMBerry_artefacts/${CONFIG}/VST3"
    zip -qr "${DIST_DIR}/NAMberry-linux-vst3.zip" NAMberry.vst3
)
(
    cd "${DIST_DIR}"
    zip -qr NAMberry-linux-standalone.zip NAMberry-linux-standalone
)
rm -rf "${DIST_DIR}/NAMberry-linux-standalone"
(
    cd "${DIST_DIR}"
    sha256sum ./*.zip > SHA256SUMS.txt
    sha256sum -c SHA256SUMS.txt
)

info "Asserting packaged layout"
unzip -Z1 "${DIST_DIR}/NAMberry-linux-vst3.zip" \
    | grep -qx 'NAMberry.vst3/Contents/x86_64-linux/NAMberry.so' \
    || die "VST3 zip does not contain the expected Linux binary"
unzip -Z1 "${DIST_DIR}/NAMberry-linux-standalone.zip" \
    | grep -qx 'NAMberry-linux-standalone/NAMberry' \
    || die "standalone zip does not contain the NAMberry binary"
info "both archives contain the expected binaries"

# ---------------------------------------------------------------------------
# Export artefacts and write the run manifest
# ---------------------------------------------------------------------------
step "Export artefacts to ${OUT_DIR}"
mkdir -p "${OUT_DIR}"
rm -rf "${OUT_DIR}/dist" "${OUT_DIR}/ui-snapshots"
cp -a "${DIST_DIR}" "${OUT_DIR}/dist"
cp -a "${SNAPSHOT_DIR}" "${OUT_DIR}/ui-snapshots"

MANIFEST="${OUT_DIR}/manifest.txt"
{
    echo "CI_RESULT=PASS"
    echo "commit=${commit}"
    echo "dirty_files=${dirty}"
    echo "juce_version=${JUCE_VERSION:-8.0.6}"
    # Counts are the modes this run actually executed, not the array lengths,
    # so the driver can prove the container ran the lists it expected.
    echo "offline_modes=${executed_offline}"
    echo "stretch_modes=${executed_stretch}"
    echo "ui_snapshots=${#EXPECTED_SNAPSHOTS[@]}"
    echo "standalone_sha256=$(sha256sum "${STANDALONE}" | cut -d' ' -f1)"
    echo "vst3_zip_sha256=$(sha256sum "${DIST_DIR}/NAMberry-linux-vst3.zip" | cut -d' ' -f1)"
    echo "standalone_zip_sha256=$(sha256sum "${DIST_DIR}/NAMberry-linux-standalone.zip" | cut -d' ' -f1)"
} > "${MANIFEST}"

step "Done"
cat "${MANIFEST}"
