#!/usr/bin/env bash
# Run the GitHub Actions Linux CI job locally, in a container, before pushing.
#
#   ./scripts/ci-docker.sh            # build image if needed, run CI, verify, clean up
#   ./scripts/ci-docker.sh --keep     # keep the container, log and artefacts
#   ./scripts/ci-docker.sh --shell    # open a shell in the CI image (for debugging)
#   ./scripts/ci-docker.sh --fresh    # discard the build cache and rebuild the image
#   ./scripts/ci-docker.sh --purge    # remove image, cache volume, containers and artefacts
#
# What runs inside the container is scripts/ci-docker-run.sh, which replays
# .github/workflows/build.yml step by step: configure, build all four targets,
# run every offline mode, rerun the pitch modes with the Stretch fallback, check
# the SVGs, render the UI snapshots and package the release archives. A run only
# reports success when the workflow's own assertions plus the extra artefact
# checks pass.
#
# Requires docker (or podman) and network access the first time the image is
# built. After that the image and its cached dependencies work offline.

set -euo pipefail
export GIT_OPTIONAL_LOCKS=0

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
RUN_SCRIPT="${ROOT}/scripts/ci-docker-run.sh"
DOCKERFILE="${ROOT}/Dockerfile"
WORKFLOW="${ROOT}/.github/workflows/build.yml"

IMAGE="${NAMERRY_CI_IMAGE:-namberry-ci}"
TAG="${NAMERRY_CI_TAG:-ubuntu24.04-juce8.0.6}"
IMAGE_REF="${IMAGE}:${TAG}"
BUILD_VOLUME="${NAMERRY_CI_CACHE_VOLUME:-namberry-ci-build-cache}"
TMP_ROOT="${NAMERRY_CI_TMP:-/tmp/opencode/namberry-ci}"

KEEP=0
FRESH=0
PURGE=0
SHELL_MODE=0
CONTAINER=""
RUN_DIR=""
PRE_HEAD=""

usage() {
    awk 'NR == 1 { next }
         /^#/ { sub(/^# ?/, ""); print; next }
         { exit }' "${BASH_SOURCE[0]}"
}

info() { printf '%s\n' "$*"; }
step() { printf '\n==> %s\n' "$*"; }
warn() { printf 'WARNING: %s\n' "$*" >&2; }
die()  { printf '\nERROR: %s\n' "$*" >&2; exit 1; }

for arg in "$@"; do
    case "${arg}" in
        --keep)   KEEP=1 ;;
        --fresh)  FRESH=1 ;;
        --purge)  PURGE=1 ;;
        --shell)  SHELL_MODE=1; KEEP=1 ;;
        -h|--help) usage; exit 0 ;;
        *) die "unknown option: ${arg} (try --help)" ;;
    esac
done

# ---------------------------------------------------------------------------
# Container engine
# ---------------------------------------------------------------------------
if [[ -n "${CONTAINER_ENGINE:-}" ]]; then
    ENGINE="${CONTAINER_ENGINE}"
elif command -v docker >/dev/null 2>&1; then
    ENGINE="docker"
elif command -v podman >/dev/null 2>&1; then
    ENGINE="podman"
else
    die "neither docker nor podman found; install one or set CONTAINER_ENGINE"
fi

if ! "${ENGINE}" info >/dev/null 2>&1; then
    die "${ENGINE} is not usable by ${USER:-this user}; start the daemon or fix permissions"
fi

image_exists() {
    "${ENGINE}" image inspect "${IMAGE_REF}" >/dev/null 2>&1
}

volume_exists() {
    "${ENGINE}" volume inspect "${BUILD_VOLUME}" >/dev/null 2>&1
}

container_exists() {
    [[ -n "${CONTAINER}" ]] && "${ENGINE}" container inspect "${CONTAINER}" >/dev/null 2>&1
}

# The container runs as root, so files under a bind mount are root-owned on the
# host. Delete the tree from inside the image before touching it from the host.
remove_tree() {
    local target="$1"
    [[ -e "${target}" ]] || return 0
    if image_exists; then
        # label=disable matters on SELinux hosts, where an unlabelled bind
        # mount is inaccessible to the container.
        "${ENGINE}" run --rm --security-opt label=disable \
            -v "${target}:/cleanup" \
            --entrypoint /bin/sh "${IMAGE_REF}" \
            -c 'find /cleanup -mindepth 1 -delete' >/dev/null 2>&1 || true
    fi
    rm -rf "${target}" 2>/dev/null || true
}

remove_run_containers() {
    local id
    while read -r id; do
        [[ -n "${id}" ]] || continue
        "${ENGINE}" rm -f "${id}" >/dev/null 2>&1 || true
    done < <("${ENGINE}" ps -aq --filter "label=namberry-ci-run=1" 2>/dev/null)
}

# ---------------------------------------------------------------------------
# Purge (no run)
# ---------------------------------------------------------------------------
if (( PURGE )); then
    step "Purging NAMBerry CI image, cache, containers and artefacts"
    remove_run_containers
    info "removed run containers"
    if volume_exists; then
        "${ENGINE}" volume rm -f "${BUILD_VOLUME}" >/dev/null && info "removed cache volume ${BUILD_VOLUME}"
    fi
    if image_exists; then
        "${ENGINE}" rmi "${IMAGE_REF}" >/dev/null && info "removed image ${IMAGE_REF}"
    fi
    if [[ -d "${TMP_ROOT}" ]]; then
        remove_tree "${TMP_ROOT}"
        info "removed ${TMP_ROOT}"
    fi
    exit 0
fi

# ---------------------------------------------------------------------------
# Preflight
# ---------------------------------------------------------------------------
step "Preflight"
info "engine:      ${ENGINE}"
info "image:       ${IMAGE_REF}"
info "cache:       ${BUILD_VOLUME}:/workspace/build"

[[ -f "${DOCKERFILE}" ]]    || die "missing ${DOCKERFILE}"
[[ -f "${RUN_SCRIPT}" ]]    || die "missing ${RUN_SCRIPT}"
[[ -f "${WORKFLOW}" ]]      || die "missing ${WORKFLOW}"
for required in CMakeLists.txt tests/offline_render.cpp tests/ui_snapshot.cpp \
                src/PluginProcessor.cpp src/PluginEditor.cpp; do
    [[ -f "${ROOT}/${required}" ]] || die "not a NAMBerry checkout: ${required} missing"
done
info "repository:  ${ROOT}"

# The mode lists in this script must match the workflow, otherwise the local
# run silently stops being equivalent to CI.
mode_list_from_script() {
    awk '
        /^readonly (OFFLINE|STRETCH)_MODES=\(/ { inlist = 1; next }
        inlist && /^\)/ { inlist = 0; next }
        inlist { for (i = 1; i <= NF; ++i) print $i }
    ' "${RUN_SCRIPT}" | sort -u
}

mode_list_from_workflow() {
    awk '
        /for mode in \\$/ { inlist = 1; next }
        inlist {
            line = $0
            gsub(/\\/, "", line)
            stop = (line ~ /; do/)
            sub(/; do.*/, "", line)
            count = split(line, parts, /[[:space:]]+/)
            for (i = 1; i <= count; ++i)
                if (parts[i] != "")
                    print parts[i]
            if (stop)
                inlist = 0
        }
    ' "${WORKFLOW}" | sort -u
}

if diff -q <(mode_list_from_script) <(mode_list_from_workflow) >/dev/null; then
    info "test modes:  in sync with the workflow"
else
    warn "test mode lists differ between the workflow and scripts/ci-docker-run.sh:"
    diff -u <(mode_list_from_workflow) <(mode_list_from_script) \
        | sed -e '1,2d' -e 's/^/    /' >&2 || true
    die "update OFFLINE_MODES/STRETCH_MODES in scripts/ci-docker-run.sh to match CI"
fi

if git -C "${ROOT}" rev-parse --git-dir >/dev/null 2>&1; then
    PRE_HEAD="$(git -C "${ROOT}" rev-parse HEAD)"
    local_dirty="$(git -C "${ROOT}" status --porcelain | wc -l | tr -d ' ')"
    info "commit:      $(git -C "${ROOT}" rev-parse --short HEAD) (${local_dirty} uncommitted file(s))"
    if [[ "${local_dirty}" != "0" ]]; then
        warn "the run tests the working tree, not the pushed commit"
    fi
fi

# ---------------------------------------------------------------------------
# Image
# ---------------------------------------------------------------------------
if (( FRESH )); then
    step "Discarding cached build tree"
    remove_run_containers
    if volume_exists; then
        "${ENGINE}" volume rm -f "${BUILD_VOLUME}" >/dev/null
        info "removed ${BUILD_VOLUME}"
    fi
fi

if (( FRESH )) || ! image_exists; then
    step "Building CI image ${IMAGE_REF}"
    "${ENGINE}" build --pull -t "${IMAGE_REF}" -f "${DOCKERFILE}" "${ROOT}"
else
    info "using existing image ${IMAGE_REF} (--fresh rebuilds it)"
fi

if ! volume_exists; then
    "${ENGINE}" volume create "${BUILD_VOLUME}" >/dev/null
fi

# ---------------------------------------------------------------------------
# Run
# ---------------------------------------------------------------------------
mkdir -p "${TMP_ROOT}"
RUN_DIR="${TMP_ROOT}/run-$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "${RUN_DIR}/out"
LOG="${RUN_DIR}/ci.log"
CONTAINER="namberry-ci-$(date -u +%Y%m%dT%H%M%SZ)-$$"

# Same mounts for a debugging shell and for the real run.
MOUNTS=(
    -v "${ROOT}:/repo:ro"
    -v "${BUILD_VOLUME}:/workspace/build"
    -v "${RUN_DIR}/out:/out"
    --security-opt label=disable
)

cleanup() {
    local rc=$?
    if (( SHELL_MODE )); then
        return
    fi
    if (( rc != 0 )) || (( KEEP )); then
        if container_exists; then
            info ""
            info "Container kept for inspection: ${CONTAINER}"
            info "  ${ENGINE} logs ${CONTAINER}"
            info "  ${ENGINE} cp ${CONTAINER}:/workspace/build ./build-debug   # optional"
        fi
        if [[ -n "${RUN_DIR}" && -d "${RUN_DIR}" ]]; then
            info "Log:        ${LOG}"
            info "Artefacts:  ${RUN_DIR}/out"
        fi
        return
    fi
    if container_exists; then
        "${ENGINE}" rm -f "${CONTAINER}" >/dev/null 2>&1 || true
    fi
    if [[ -n "${RUN_DIR}" ]]; then
        remove_tree "${RUN_DIR}"
    fi
    rmdir "${TMP_ROOT}" 2>/dev/null || true
    info ""
    info "Cleaned up container and artefacts."
    info "Build cache volume ${BUILD_VOLUME} kept for the next run (--purge removes it)."
}
trap cleanup EXIT

if (( SHELL_MODE )); then
    step "Shell in ${IMAGE_REF}"
    info "Repository: /repo (read-only), build cache: /workspace/build, artefacts: /out"
    info "Run the CI pipeline with: /usr/local/bin/namberry-ci-run"
    info "Exit the shell when done; the cache volume is kept."
    set +e
    "${ENGINE}" run --rm -it --name "${CONTAINER}" \
        --label namberry-ci-run=1 \
        "${MOUNTS[@]}" \
        --entrypoint /bin/bash "${IMAGE_REF}"
    exit 0
fi

step "Running the Linux CI job"
info "log: ${LOG}"
set +e
"${ENGINE}" run --name "${CONTAINER}" \
    --label namberry-ci-run=1 \
    --init \
    "${MOUNTS[@]}" \
    "${IMAGE_REF}" 2>&1 | tee "${LOG}"
status=${PIPESTATUS[0]}
set -e

# ---------------------------------------------------------------------------
# Verify
# ---------------------------------------------------------------------------
verify_run() {
    local out="${RUN_DIR}/out"
    local manifest="${out}/manifest.txt"

    (( status == 0 )) || die "CI command exited with status ${status}"

    [[ -f "${manifest}" ]] || die "no run manifest at ${manifest}"
    grep -qx 'CI_RESULT=PASS' "${manifest}" \
        || die "run manifest does not report PASS"

    local name
    for name in NAMberry-linux-standalone.zip NAMberry-linux-vst3.zip SHA256SUMS.txt; do
        [[ -s "${out}/dist/${name}" ]] || die "missing artefact: dist/${name}"
    done
    [[ -s "${out}/dist/NAMberry-linux-standalone.zip" ]] || die "empty standalone zip"
    [[ -s "${out}/dist/NAMberry-linux-vst3.zip" ]] || die "empty VST3 zip"

    local expected=(pre-fx envelope-phase boost amp ir post-eq post-fx browser browser-ir)
    for name in "${expected[@]}"; do
        [[ -s "${out}/ui-snapshots/${name}.png" ]] \
            || die "missing UI snapshot: ${name}.png"
    done

    if command -v sha256sum >/dev/null 2>&1; then
        ( cd "${out}/dist" && sha256sum -c SHA256SUMS.txt >/dev/null ) \
            || die "release checksums do not verify"
    else
        warn "sha256sum not available; skipped host-side checksum verification"
    fi

    if [[ -n "${PRE_HEAD}" ]]; then
        local checked
        checked="$(sed -n 's/^commit=//p' "${manifest}")"
        [[ "${checked}" == "${PRE_HEAD}" ]] \
            || die "container tested ${checked}, but the run started at ${PRE_HEAD}"
    fi

    local modes snapshots
    modes="$(sed -n 's/^offline_modes=//p' "${manifest}")"
    snapshots="$(sed -n 's/^ui_snapshots=//p' "${manifest}")"
    [[ "${modes}" =~ ^[0-9]+$ ]] || die "manifest is missing offline_modes"
    [[ "${snapshots}" =~ ^[0-9]+$ ]] || die "manifest is missing ui_snapshots"
    info "offline modes: ${modes}, stretch modes: $(sed -n 's/^stretch_modes=//p' "${manifest}"), snapshots: ${snapshots}"
    info "checksums verified"
}

step "Verifying artefacts"
verify_run

step "Result"
info "PASS — the Linux CI job succeeds with this working tree."
sed -n '1,10p' "${RUN_DIR}/out/manifest.txt" | sed 's/^/    /'
if [[ -n "${PRE_HEAD}" ]]; then
    POST_HEAD="$(git -C "${ROOT}" rev-parse HEAD)"
    if [[ "${POST_HEAD}" != "${PRE_HEAD}" ]]; then
        warn "HEAD moved during the run (${PRE_HEAD:0:8} -> ${POST_HEAD:0:8})."
        warn "These results describe the tree as it was when the run started; rerun to validate the new commit."
    fi
fi
info "Artefacts: ${RUN_DIR}/out"
if (( KEEP )); then
    info "Kept for inspection (--keep)."
fi
