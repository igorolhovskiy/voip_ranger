#!/bin/bash

BIN=/git/voip_ranger/voip_ranger

# Arguments given to "docker run IMAGE ..." are passed to the binary as is,
# e.g. "docker run --rm voip_ranger --help"
if [ $# -gt 0 ]; then
    exec ${BIN} "$@"
fi

if [ -z "${XML_CONF}" ]; then
    echo "XML_CONF is not set: give the scenario file name in /xml, without the .xml extension (e.g. -e XML_CONF=my_scenario)" >&2
    exit 1
fi

if [ ! -f "/xml/${XML_CONF}.xml" ]; then
    echo "Scenario file /xml/${XML_CONF}.xml not found: mount your scenario folder at /xml (e.g. -v \$(pwd)/xml:/xml)" >&2
    exit 1
fi

RESULT_FILE=${RESULT_FILE:-"result.json"}
PORT=${PORT:-"5060"}
LOG_LEVEL=${LOG_LEVEL:-"2"}
LOG_LEVEL_FILE=${LOG_LEVEL_FILE:-"2"}

echo " >--- Running scenario ${XML_CONF}"

# Run in the background and forward stop signals, so "docker stop" ends the scenario promptly
${BIN} --port ${PORT} --conf /xml/${XML_CONF}.xml --output /output/${RESULT_FILE} --log-level-file ${LOG_LEVEL_FILE} --log-level-console ${LOG_LEVEL} &
PID=$!
trap 'kill -TERM ${PID} 2>/dev/null' TERM INT
wait ${PID}
EXIT_CODE=$?
# wait returns early when a signal arrives: wait again for the real exit code
if kill -0 ${PID} 2>/dev/null; then
    wait ${PID}
    EXIT_CODE=$?
fi

echo " ---> Scenario ${XML_CONF} done (exit code ${EXIT_CODE})"

chmod 777 /output 2>/dev/null
[ -f /output/${RESULT_FILE} ] && chmod 666 /output/${RESULT_FILE}

exit ${EXIT_CODE}
