# syntax=docker/dockerfile:1
#
# CI-parity build environment for NAMBerry.
#
# This image reproduces the Linux job from .github/workflows/build.yml: the
# same base distribution, the same apt packages and the same pinned third-party
# checkouts. The build/test/packaging steps themselves live in
# scripts/ci-docker-run.sh, which is this image's entry point and runs offline.
#
# Driver: ./scripts/ci-docker.sh (builds the image, runs it and verifies the
# artefacts). The driver overrides the entry point to run the working-tree copy
# at /repo/scripts/ci-docker-run.sh, so editing that script never depends on
# rebuilding the image. Building the image by hand also works:
#
#   docker build -t namberry-ci .
#   docker run --rm -v "$PWD:/repo:ro" namberry-ci

ARG UBUNTU_VERSION=24.04
FROM ubuntu:${UBUNTU_VERSION}

LABEL org.opencontainers.image.title="NAMBerry CI" \
      org.opencontainers.image.description="Linux build/test environment for NAMBerry, mirroring .github/workflows/build.yml" \
      org.opencontainers.image.source="https://github.com/EliPoli64/namberry" \
      org.opencontainers.image.licenses="AGPL-3.0-or-later"

# Keep this list identical to the "Install Linux build dependencies" step in
# .github/workflows/build.yml. `rsync` (source staging) and `unzip` (packaging
# assertions) are the only additions, and they do not affect the build.
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential cmake git pkg-config zip unzip rsync ca-certificates \
        xvfb \
        libasound2-dev libfreetype6-dev libfontconfig1-dev \
        libx11-dev libxext-dev libxrandr-dev libxinerama-dev \
        libxcursor-dev libxcomposite-dev libxrender-dev \
        libxfixes-dev libxau-dev libxdmcp-dev libxcb1-dev \
    && rm -rf /var/lib/apt/lists/*

# Pinned third-party checkouts, matching the "Clone JUCE and DSP dependencies"
# step. They are baked into the image so CI runs do not need network access.
ARG JUCE_VERSION=8.0.6
ENV NAMBERRY_DEPS=/opt/namberry-deps
RUN set -eux; \
    mkdir -p "${NAMBERRY_DEPS}/deps"; \
    git clone --depth 1 --branch "${JUCE_VERSION}" \
        https://github.com/juce-framework/JUCE.git "${NAMBERRY_DEPS}/JUCE"; \
    git clone --depth 1 --recurse-submodules --shallow-submodules \
        https://github.com/mikeoliphant/NeuralAudio.git "${NAMBERRY_DEPS}/deps/NeuralAudio"; \
    git clone --depth 1 \
        https://github.com/signalsmith-audio/signalsmith-stretch.git \
        "${NAMBERRY_DEPS}/deps/signalsmith-stretch"; \
    git clone --depth 1 \
        https://github.com/signalsmith-audio/linear.git \
        "${NAMBERRY_DEPS}/deps/signalsmith-linear"

# The repository is bind-mounted read-only and may be owned by a different uid,
# so let git inspect it to report the commit under test.
RUN git config --system --add safe.directory /repo

# Baked entry point for manual `docker run` use. scripts/ci-docker.sh runs the
# working-tree copy instead and records a Dockerfile fingerprint label at build
# time, so a cached image built from an older Dockerfile is detected and rebuilt.
COPY scripts/ci-docker-run.sh /usr/local/bin/namberry-ci-run
RUN chmod 0755 /usr/local/bin/namberry-ci-run

WORKDIR /workspace
ENTRYPOINT ["/usr/local/bin/namberry-ci-run"]
