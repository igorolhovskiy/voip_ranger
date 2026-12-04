#!/bin/sh
# Example: start the basic SIP server scenario from docker/xml/basic_server.xml
# in the background. Results go to docker/output/.
# Usage: docker/run.sh
# Uses docker if installed, else podman; set DOCKER=docker or DOCKER=podman to choose.
if [ -z "${DOCKER}" ]; then
	if command -v docker >/dev/null 2>&1; then DOCKER=docker
	elif command -v podman >/dev/null 2>&1; then DOCKER=podman
	else echo "Neither docker nor podman found in PATH" >&2; exit 1
	fi
fi
DIR=$(cd "$(dirname "$0")" && pwd)
# Podman needs ":z" on the mounts to relabel them for SELinux (Fedora, RHEL).
# The "docker" command may be Podman's compatibility wrapper, so ask the engine itself.
Z=""
if ${DOCKER} --version 2>/dev/null | grep -qi podman; then Z=":z"; fi
IMAGE=voip_ranger:latest
CONTAINER_NAME=voip_ranger

mkdir -p ${DIR}/output
${DOCKER} rm -f ${CONTAINER_NAME} 2>/dev/null
${DOCKER} run -d --net=host --name=${CONTAINER_NAME} \
	--volume ${DIR}/xml:/xml${Z} \
	--volume ${DIR}/output:/output${Z} \
	--env XML_CONF=basic_server \
	--env PORT=5060 \
	--env RESULT_FILE=result.json \
	${IMAGE}

# Follow the logs:      docker logs -f voip_ranger
# Stop the scenario:    docker stop voip_ranger
