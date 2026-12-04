#!/bin/sh
# Build the voip_ranger image from the local source tree.
# Usage: docker/build_image.sh [tag]
# Uses docker if installed, else podman; set DOCKER=docker or DOCKER=podman to choose.
set -e
if [ -z "${DOCKER}" ]; then
    if command -v docker >/dev/null 2>&1; then DOCKER=docker
    elif command -v podman >/dev/null 2>&1; then DOCKER=podman
    else echo "Neither docker nor podman found in PATH" >&2; exit 1
    fi
fi
TAG=${1:-voip_ranger:latest}
cd "$(dirname "$0")/.."
echo "Building ${TAG} with ${DOCKER}"
${DOCKER} build --no-cache -f docker/Dockerfile -t "${TAG}" .
