# Docker Usage

## Building the image

From the root of the voip_ranger repository (the build uses the local source tree, so uncommitted changes are included):

```bash
docker/build_image.sh                    # -> voip_ranger:latest
docker/build_image.sh voip_ranger:dev    # custom tag
DOCKER=podman docker/build_image.sh      # force podman
```

The scripts in `docker/` work with Docker and Podman: they use `docker` if it is installed, otherwise `podman` (set `DOCKER=docker` or `DOCKER=podman` to choose). Every `docker` command in this file works unchanged with `podman`; with Podman the image is listed as `localhost/voip_ranger`, and `voip_ranger` still refers to it.

This produces a local image tagged `voip_ranger`. If the `pjproject` submodule is not checked out, the build clones pjsip itself. The build compiles PJSIP and voip_ranger from source inside Docker — it takes several minutes on a cold build.

Verify the build:
```bash
docker run --rm voip_ranger --help
```

The output should show the list of CLI flags. `docker run --rm voip_ranger --version` prints the version.

## Running a scenario via entry.sh (standard method)

The container entrypoint is `entry.sh`, which reads environment variables and calls the binary. This is the method CI/CD pipelines should use.

```bash
docker run --rm \
  --net=host \
  -v $(pwd)/xml:/xml \
  -v $(pwd)/output:/output \
  -v $(pwd)/voice_ref_files:/voice_ref_files \
  -e XML_CONF=my_scenario \
  -e RESULT_FILE=result.json \
  -e PORT=5060 \
  -e LOG_LEVEL=2 \
  -e LOG_LEVEL_FILE=10 \
  voip_ranger
```

### entry.sh environment variables

| Variable | Default | Description |
| -------- | ------- | ----------- |
| `XML_CONF` | _(required)_ | Scenario filename **without** `.xml` extension. Loaded from `/xml/${XML_CONF}.xml`. If unset or the file is missing, the container exits with code `1` |
| `RESULT_FILE` | `result.json` | Output filename. Written to `/output/${RESULT_FILE}` |
| `PORT` | `5060` | SIP listening port. TLS uses `PORT+1` |
| `LOG_LEVEL` | `2` | Console log verbosity: `0`=errors only, `2`=info, `10`=debug |
| `LOG_LEVEL_FILE` | `2` | File log verbosity (same scale) |

`VR_ENV_*` variables are also passed through to the binary and substituted into scenario XML values (the legacy `VP_ENV_` prefix is still recognized for backward compatibility):

```bash
-e VR_ENV_SIP_USER=alice \
-e VR_ENV_SIP_PASS=secret \
```

## Volume mounts

| Host path | Container path | Purpose |
| --------- | -------------- | ------- |
| `./xml` | `/xml` | XML scenario files (read-only) |
| `./output` | `/output` | JSON result + voip_ranger log (write) |
| `./voice_ref_files` | `/voice_ref_files` | WAV files for playback (read-only) |

The output directory must be writable by the process inside the container. With Podman on hosts with SELinux enforcing (Fedora, RHEL, CentOS), add `:z` to every mount (the scripts in `docker/` do it automatically when the engine is Podman), otherwise the container cannot read the scenarios or write the results (`Permission denied`, exit code `1`):

```bash
-v $(pwd)/xml:/xml:z -v $(pwd)/output:/output:z
```

## Running the binary directly (bypassing entry.sh)

Arguments given after the image name are passed to the binary as is, and the `entry.sh` environment variables are ignored. Useful for quick local tests and for options `entry.sh` does not handle:

```bash
docker run --rm \
  --net=host \
  -v $(pwd)/xml:/xml \
  -v $(pwd)/output:/output \
  voip_ranger \
  --conf /xml/my_scenario.xml \
  --output /output/result.json \
  --log-level-console 2
```

### Binary CLI flags

| Flag | Description |
| ---- | ----------- |
| `-c` / `--conf` | Path to XML scenario file |
| `-o` / `--output` | Path to JSON output file |
| `-l` / `--log` | Path to voip_ranger log file (separate from pjsua log) |
| `-p` / `--port` | SIP port (default 5070 in binary; entry.sh default is 5060) |
| `--log-level-console` | Console log level 0–10 |
| `--log-level-file` | File log level 0–10 |
| `--ip-addr` | Public SIP/RTP IP to advertise |
| `--bound-addr` | IP interface to bind transports to |
| `--rtp-port` | Starting port of RTP range (default 4000) |
| `--rtp-port-end` | End of RTP port range (default 14000) |
| `--tls-calist` | TLS CA list file (PEM) |
| `--tls-cert` | TLS certificate file (PEM) |
| `--tls-privkey` | TLS private key file (PEM) |
| `--tls-verify-server` | Verify server TLS certificate |
| `--tls-verify-client` | Verify client TLS certificate |
| `--tcp` | Use TCP only (no UDP) |
| `--udp` | Use UDP only (no TCP) |
| `--graceful-shutdown` | Wait a few seconds before shutting down |

## Output files

After a run, the output directory contains:

| File | Description |
| ---- | ----------- |
| `result.json` (or `RESULT_FILE`) | JSON Lines — one object per test + scenario summary |
| `result.json.pjsua` | Low-level PJSIP logs (useful for SIP trace debugging) |

### Reading result.json

Each line is a standalone JSON object. The last line is always the scenario summary:

```json
{"scenario": {"state":"end", "result":"PASS", "name":"my_scenario.xml", "time":"...", "total tasks":"2", "completed tasks":"2"}}
```

Intermediate lines are per-test results:

```json
{"1/2": {"label": "call to bob", "result": "PASS", "result_text": "Main test passed", "cause_code": 200, "expected_cause_code": 200, ...}}
{"2/2": {"label": "call to charlie", "result": "FAIL", "result_text": "No info", "cause_code": 486, "expected_cause_code": 200, ...}}
```

The `result_text` field explains why a test failed. `cause_code` is the actual SIP response code; `expected_cause_code` is what was configured.

## Exit code handling

The `docker run` exit code is the voip_ranger exit code. Check it with `$?` immediately after the run:

```bash
docker run ... voip_ranger
EXIT=$?
if [ $EXIT -ne 0 ]; then
  echo "Tests failed with exit code $EXIT"
  cat output/result.json
  exit $EXIT
fi
```

| Code | Meaning |
| ---- | ------- |
| `0` | All tests passed |
| `1` | Fatal error (transport/PJSIP) |
| `2` | ≥1 test FAILED |
| `3` | Task count mismatch |

## Networking

`--net=host` is needed when voip_ranger talks to a real SIP server on the local network or when the container acts as a SIP server. Without it:

- The container's SIP port is unreachable from outside
- NAT in the container breaks RTP media negotiation
- SIP registrations may succeed but calls fail silently

In GitHub Actions and GitLab CI, `--net=host` works on Linux runners. For macOS runners or Docker Desktop, network bridging is needed instead — see platform-specific CI files.

## TLS setup

TLS flags are not exposed through `entry.sh`. For TLS scenarios, pass the arguments to the binary after the image name (`VR_ENV_*` variables still work this way):

```bash
docker run --rm \
  --net=host \
  -v $(pwd)/xml:/xml \
  -v $(pwd)/output:/output \
  -v $(pwd)/tls:/tls \
  -e VR_ENV_SIP_PASS=secret \
  voip_ranger \
  --conf /xml/tls_scenario.xml \
  --output /output/result.json \
  --tls-calist /tls/ca_list.pem \
  --tls-cert /tls/certificate.pem \
  --tls-privkey /tls/key.pem \
  --tls-verify-server \
  --port 5060 \
  --log-level-console 2
```
