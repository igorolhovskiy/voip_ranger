#!/bin/sh
# Example: start a TLS server scenario from xml/tls_server.xml (repository root)
# with the certificates from tls/ (ca_list.pem, certificate.pem, key.pem).
# Results go to output/. SIP listens on PORT, TLS on PORT + 1.
# Usage: docker/voip_ranger.sh
# Uses docker if installed, else podman; set DOCKER=docker or DOCKER=podman to choose.
if [ -z "${DOCKER}" ]; then
	if command -v docker >/dev/null 2>&1; then DOCKER=docker
	elif command -v podman >/dev/null 2>&1; then DOCKER=podman
	else echo "Neither docker nor podman found in PATH" >&2; exit 1
	fi
fi
ROOT=$(cd "$(dirname "$0")/.." && pwd)
# Podman needs ":z" on the mounts to relabel them for SELinux (Fedora, RHEL).
# The "docker" command may be Podman's compatibility wrapper, so ask the engine itself.
Z=""
if ${DOCKER} --version 2>/dev/null | grep -qi podman; then Z=":z"; fi
IMAGE=voip_ranger:latest
CONTAINER_NAME=voip_ranger
PORT=5555

mkdir -p ${ROOT}/output
${DOCKER} rm -f ${CONTAINER_NAME} 2>/dev/null
# TLS options are not handled by entry.sh: arguments after the image name go to the binary
${DOCKER} run -d --net=host --name=${CONTAINER_NAME} \
	--volume ${ROOT}/xml:/xml${Z} \
	--volume ${ROOT}/output:/output${Z} \
	--volume ${ROOT}/tls:/tls${Z} \
	${IMAGE} \
	--port ${PORT} \
	--conf /xml/tls_server.xml \
	--output /output/result.json \
	--tls-calist /tls/ca_list.pem \
	--tls-cert /tls/certificate.pem \
	--tls-privkey /tls/key.pem
