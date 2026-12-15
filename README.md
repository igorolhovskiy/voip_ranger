# VoIP Ranger
![GitHub Logo](vr_logo.png)

VoIP signaling and media test automation, designed for end-to-end and integration tests.

VoIP Ranger follows a scenario written in XML and writes the results in JSON. It makes it possible to test scenarios that are hard to test manually, like a re-invite with a new codec or a mix of IPv4/IPv6 calls.

- [Fork notice](#fork-notice)
- [Quick start](#quick-start)
- [Running](#running): command line options, exit codes, environment variables
- [Scenario file](#scenario-file): structure, execution flow, `x-header`, `check-header`, `check-message`
- [Actions](#actions): [call](#call), [accept](#accept), [register](#register), [wait](#wait), [message](#message), [accept_message](#accept_message), [bxfer](#bxfer), [hold / unhold](#hold--unhold), [subscribe](#subscribe), [codec](#codec), [turn](#turn)
- [Results](#results)
- [Docker](#docker)
- [CI/CD integration](#cicd-integration)
- [Dependencies and external tools](#dependencies-and-external-tools)

## Fork notice

This is a fork of the [original project](https://github.com/jchavanton/voip_patrol) with some breaking changes:
* Changed format of JSON reports to support [VOLTS](https://github.com/igorolhovskiy/volts)
* Added possibility to record calls to have the possibility to test media after
* Reworked STUN options to support `DTLS` media more accurate
* Extended `expected_XXX` parameters for accept/call tests
* Reworked match mechanism on `accept` test to rely on Contact URI parameters (see `match_account` in [accept](#accept) and `account` in [register](#register))
* Added `fail_on_accept` parameter to control calls, that should not happen
* Blind transfer via REFER
* Call hold/unhold support via [rfc3264](https://datatracker.ietf.org/doc/html/rfc3264)
* SUBSCRIBE support (presence, dialog/BLF, message-summary/MWI) with a recorded NOTIFY timeline for later analysis
* Many other things

In general, I'm trying to follow the original project features and changes, but don't expect, that your existing advanced scenarios from the original project will work with this fork, but the simple ones will work without any modifications.

## Quick start

1. Build the Docker image from the repository root (see [Docker](#docker) for details):
   ```bash
   docker/build_image.sh            # -> voip_ranger:latest
   ```
   To build from sources on Debian/Ubuntu instead, follow the commands in the [Dockerfile](docker/Dockerfile).
2. Write a scenario, e.g. `xml/my_scenario.xml`:
   ```xml
   <config>
     <actions>
       <action type="call" label="first call"
               transport="udp"
               expected_cause_code="200"
               caller="1000@pbx.example.com"
               callee="2000@pbx.example.com"
               auth_username="VR_ENV_USERNAME"
               password="VR_ENV_PASSWORD"
               hangup="5"
       />
       <action type="wait" complete="true" ms="30000"/>
     </actions>
   </config>
   ```
3. Run it and read the results:
   ```bash
   mkdir -p output
   docker run --rm --net=host \
     -v $(pwd)/xml:/xml -v $(pwd)/output:/output \
     -e XML_CONF=my_scenario \
     -e VR_ENV_USERNAME=1000 -e VR_ENV_PASSWORD=secret \
     voip_ranger
   echo "exit code: $?"
   cat output/result.json
   ```

AI assistant instructions (scenario writing, Docker usage, CI/CD integration guides for Claude Code / Codex) are in [ai/SKILLS.md](ai/SKILLS.md).

## Running

```
./voip_ranger --conf scenario.xml --output result.json
./voip_ranger --help
```

### Command line options

| Option | Description |
| ------ | ----------- |
| `-h`, `--help` | print the help and exit |
| `-v`, `--version` | print the version and exit |
| `-c`, `--conf <file>` | XML scenario file, default `conf.xml` |
| `-o`, `--output <file>` | JSON result file, default `results.json`. Another file suffixed with `.pjsua` is also created with all the logs from PJSIP |
| `-l`, `--log <file>` | log file name |
| `--log-level-file <0-10>` | file log level, default `10` |
| `--log-level-console <0-10>` | console log level, default `2` |
| `-p`, `--port <port>` | local SIP port, default `5070`. TLS listens on `port + 1` |
| `-t`, `--timer_ms <ms>` | pjsua transaction timer D, default 32s |
| `--tcp` / `--udp` | only listen to TCP / UDP |
| `--ip-addr <IP>` | use this address as SIP and RTP address |
| `--bound-addr <IP>` | bind transports to this IP interface |
| `--rtp-port <1-65535>` | first port of the RTP range, default `4000` |
| `--rtp-port-end <1-65535>` | last port of the RTP range |
| `--nameserver <IP\|host>` | DNS nameserver for SIP SRV/NAPTR resolution, repeat for several |
| `--max-calls <N>` | maximum number of concurrent calls (default and maximum 512) |
| `--tls-calist <file>` | TLS CA list (pem) |
| `--tls-privkey <file>` | TLS private key (pem) |
| `--tls-cert <file>` | TLS certificate (pem) |
| `--tls-verify-server` | verify the server certificate |
| `--tls-verify-client` | verify the client certificate |
| `--tls-ciphers <list>` | cipher list, `:` or `,` separated (OpenSSL names) |
| `--tls-version <spec>` | allowed versions: `tlsv1_2`, `tlsv1_3`, `tlsv1_2,tlsv1_3`, `tlsv1_2+`, `tlsv1_3+` |
| `--tls-list-ciphers` | print the cipher names this build supports, one per line, and exit |
| `--graceful-shutdown` | wait a few seconds when shutting down |
| `--rewrite-ack-transport` | WIP: rewrite the ACK transport before it is sent |

#### Example: starting a TLS server

TLS listens on `--port` + 1, here `5061`. The `tls/` folder with the certificates is not part of the repository: provide your own.
```bash
./voip_ranger \
   --port 5060 \
   --conf "xml/tls_server.xml" \
   --tls-calist "tls/ca_list.pem" \
   --tls-privkey "tls/key.pem" \
   --tls-cert "tls/certificate.pem" \
   --tls-verify-server
```
```xml
<config>
  <actions>
     <!-- note: default is the "catch all" account,
          else account as to match called number -->
    <action type="accept"
            match_account="default"
            hangup="5"
            play_dtmf="012W34w56WW789#*"
            play="voice_ref_files/f.wav"
            code="200" reason="YES"
            ring_duration="5"
    />
    <!-- DTMF will be sent using RFC2833 -->
    <!-- note: wait for new incoming calls
               forever and generate test results -->
    <action type="wait" ms="-1"/>
  </actions>
</config>
```

### Exit codes

| Code | Meaning |
| ---- | ------- |
| `0` | All tasks completed and all tests passed |
| `1` | Fatal error — transport initialization failed or unhandled PJSIP exception |
| `2` | All tasks ran, but at least one test returned `FAIL` |
| `3` | Task count mismatch — tasks registered ≠ tasks completed (e.g. an `accept` that received no call, or an `accept` with `fail_on_accept="true"` that did receive a call) |

Exit codes `2` and `3` are both test failures but carry different signals: **2** means something happened but the result was wrong; **3** means something expected to happen did not happen at all, or something that should not have happened did.

### Environment variables in scenarios

Any action parameter or `x-header` value starting with `VR_ENV_` is replaced by the environment variable of the same name. Use them for credentials.
The legacy `VP_ENV_` prefix (from `voip_patrol`) is still recognized for backward compatibility.

```bash
export VR_ENV_USERNAME=username
export VR_ENV_PASSWORD=????????
```
```xml
<action type="register" username="VR_ENV_USERNAME" password="VR_ENV_PASSWORD" ... />
```

## Scenario file

### Structure

A scenario is a `<config>` element with an `<actions>` list. Each `<action>` has a `type` and parameters as attributes; some actions accept nested `x-header`, `check-header` and `check-message` elements.

```xml
<config>
  <actions>
    <action type="call" label="us-east-va"
            transport="tls"
            expected_cause_code="200"
            caller="15147371787@noreply.com"
            callee="12012665228@target.com"
            to_uri="+12012665228@target.com"
            max_duration="20" hangup="16"
            auth_username="VR_ENV_USERNAME"
            password="VR_ENV_PASSWORD"
            realm="target.com"
            rtp_stats="true"
    >
        <x-header name="X-Foo" value="Bar"/>
    </action>
    <!-- note: param value starting with VR_ENV_ will be replaced by environment variables -->
    <!-- note: rtp_stats will include RTP transmission statistics -->
    <!-- note: x-header tag inside an action will append an header. You can add any header like User-Agent with this method -->
    <action type="wait" complete="true" ms="30000"/>
  </actions>
</config>
```

### Execution flow

Actions are executed in order and are non-blocking: a `call` or `accept` starts a test and the scenario immediately moves on to the next action. Use [wait](#wait) to let tests run before the next action, and finish every scenario with a `wait`:

- `<action type="wait" ms="5000"/>` pauses the scenario for 5 seconds.
- `<action type="wait" complete="true" ms="30000"/>` waits until all running tests are completed, at most 30 seconds.
- `<action type="wait" ms="-1"/>` waits forever, e.g. for a server scenario accepting calls.

Each `call` / `accept` test goes through these call states:
```
NULL         : Before INVITE is sent or received
CALLING      : After INVITE is sent
INCOMING     : After INVITE is received
EARLY        : After response with To tag
CONNECTING   : After 2xx is sent/received
CONFIRMED    : After ACK is sent/received
DISCONNECTED
```

The `wait_until` parameter of `call` and `accept` takes one of these states.

*Known issue: `wait` does not currently stop at a `wait_until` state. With `complete="true"` it waits until the tests are completely finished, without `complete` it only counts down `ms`. Also, `complete="true"` without `ms` does not wait at all in the middle of a scenario; at the end of a scenario this is harmless, because voip_ranger waits for running tests before exiting.*

#### Example: two calls one after the other
```xml
<config>
  <actions>
    <action type="call" label="call#1"
            transport="udp"
            expected_cause_code="200"
            caller="15148888888@noreply.com"
            callee="12011111111@target.com"
            hangup="10"
    />
    <!-- note: wait until call#1 is finished, at most 30 seconds -->
    <action type="wait" complete="true" ms="30000"/>
    <action type="call" label="call#2"
            transport="udp"
            expected_cause_code="200"
            caller="15147777777@noreply.com"
            callee="12012222222@target.com"
            hangup="10"
    />
    <action type="wait" complete="true" ms="30000"/>
  </actions>
</config>
```

### x-header

`x-header` elements nested in an action add a header to the SIP messages the action sends.

| Name | Type | Description |
| ---- | ---- | ----------- |
| name | string | header name. Mandatory |
| value | string | header value, `VR_ENV_` substitution applies. Mandatory |

| Action | Where the header is added |
| ------ | ------------------------- |
| `call` | the outgoing INVITE |
| `accept` | the responses to the incoming INVITE |
| `register` | the REGISTER |
| `message` | the outgoing MESSAGE |

`x-header` under any other action is ignored.

*Note: in `x-header` values, an unset `VR_ENV_` variable is not substituted: the header is sent with the literal `VR_ENV_...` text. Action parameters get an empty value instead.*

#### Example: adding headers to a REGISTER, a call and the answer to a call
```xml
<config>
  <actions>
    <action type="register" label="register 1000"
            transport="udp"
            username="1000"
            password="VR_ENV_PASSWORD"
            registrar="pbx.example.com"
    >
        <x-header name="X-Test-Run" value="nightly"/>
        <!-- added to the REGISTER -->
    </action>
    <action type="wait" complete="true" ms="10000"/>

    <action type="accept" label="answer 2000"
            match_account="2000"
            hangup="10"
    >
        <x-header name="X-Answered-By" value="voip_ranger"/>
        <!-- added to the responses sent to the incoming INVITE -->
    </action>

    <action type="call" label="call 1000 -> 2000"
            transport="udp"
            caller="1000@pbx.example.com"
            callee="2000@pbx.example.com"
            auth_username="1000"
            password="VR_ENV_PASSWORD"
            hangup="5"
    >
        <x-header name="X-Test-Id" value="VR_ENV_TEST_ID"/>
        <!-- value taken from the environment variable VR_ENV_TEST_ID -->
        <x-header name="P-Asserted-Identity" value="&lt;sip:+15145550100@pbx.example.com&gt;"/>
        <!-- < and > must be written as &lt; and &gt; inside an attribute -->
    </action>
    <action type="wait" complete="true" ms="30000"/>
  </actions>
</config>
```

### check-header

`check-header` elements nested in an action check a header of the SIP messages the action receives. A failed check makes the test `FAIL`.

| Name | Type | Description |
| ---- | ---- | ----------- |
| name | string | header name to look for. `RURI` is not a header but allows to check the Request URI of an incoming request. Mandatory |
| value | string | exact value the header must have. Takes precedence over `regex` when both are given. When omitted, the check only asserts the presence of the header |
| regex | string | regular expression the header value must match |
| method | string | SIP method this check applies to. Defaults to the method exercised by the action (see below), e.g. `method="REFER"` on an `accept` action |
| count | string | for headers present more than once: the exact number of instances that must match, or `all` when every instance must match. When omitted the check passes as soon as one instance matches |
| fail_on_match | bool | default `false`, invert the result: the check fails when the header matches |

### check-message

`check-message` elements nested in an action search the whole SIP message (headers and body, e.g. the SDP) with a regular expression.

| Name | Type | Description |
| ---- | ---- | ----------- |
| regex | string | regular expression to search in the message. Mandatory, the check is ignored without it |
| method | string | SIP method this check applies to, same default as for `check-header` |
| fail_on_match | bool | default `false`, invert the result: the check fails when the regex matches |

*Notes on checks:*
- *The `method` default depends on the action: `REGISTER` for `register`, `MESSAGE` for `message` and `accept_message`, `NOTIFY` for `subscribe`, `INVITE` for everything else. Set `method` explicitly to check another request, e.g. `method="REFER"` on an `accept` action.*
- *Checks are evaluated against responses too, not only requests. A response is matched on the method of its `CSeq` header, so `method="REGISTER"` also covers the `200 OK` answering the REGISTER.*
- *Checks declared under a `call` action are evaluated against incoming requests on the caller leg.*
- *Checks are supported on `call`, `accept`, `register`, `message`, `accept_message` and `subscribe`. They are ignored on other actions.*

#### Example: checking headers with exact match, regular expression and no match
```xml
<config>
  <actions>
    <action type="accept"
            match_account="default"
            hangup="5"
            code="200" reason="OK"
    >
        <check-header name="Min-SE"/>
        <!-- Check that a header exists -->
        <check-header name="X-Foo" value="Bar"/>
        <!-- Check that a header exists and have a specific value -->
        <check-header name="From" regex="^.*sip:\+1234@example\.com"/>
        <!-- Check that a header exists and matches a specific regex -->
        <check-header name="To" regex="^.*sip:\+5678@example\.com" fail_on_match="true"/>
        <!-- Check that a header exists and NOT matches a specific regex -->
        <check-header name="RURI" regex="^INVITE\ sip:\d{5}@(\d{1,3}\.){3}\d{1,3}:\d{1,5};.*transport=[a-zA-Z]{3};.*"/>
        <!-- Not really a header, but allows to check the Request URI on an incoming INVITE-->
        <check-header name="Refer-To" method="REFER" regex="sip:\+19995550100@"/>
        <!-- Check Refer-To header in a case of incoming REFER -->
        <check-header name="Via" count="2"/>
        <!-- Check that the header is present exactly 2 times -->
        <check-header name="Contact" regex="^.*;transport=tls.*" count="all"/>
        <!-- Check that every instance of a repeated header matches -->
    </action>
    <action type="wait" ms="-1"/>
  </actions>
</config>
```

#### Example: searching the message with a regular expression
```xml
<config>
  <actions>
    <action type="accept"
            match_account="default"
            hangup="5"
            code="200" reason="OK"
    >
        <check-message regex="m=audio(.*)RTP/AVP 0 8.*"/>
        <!-- searching for pcmu pcma in the SDP -->
        <check-message method="INVITE" regex="a=crypto:.*" fail_on_match="true"/>
        <!-- fail_on_match: the INVITE must NOT offer SDES-SRTP -->
    </action>
    <action type="wait" ms="-1"/>
  </actions>
</config>
```

## Actions

Each action below has a parameter table followed by examples. `label` is the test name shown in the results.

### call

Places an outgoing call. One test result per call.

| Name | Type | Description |
| ---- | ---- | ----------- |
| caller | string | `user@host`, mandatory parameter (also used in the From header unless `from` is specified) |
| callee | string | request URI `user@host` (also used in the To header unless `to_uri` is specified) |
| from | string | From header: `user@host`, or a complete `"Display Name" <sip:test@127.0.0.1>` written as `&quot;Display Name&quot; &lt;sip:test@127.0.0.1&gt;` |
| to_uri | string | `user@host` part of the URI in the To header |
| label | string | test description or label |
| transport | string | force a specific transport `tcp`, `udp`, `tls`, `sips`, `tcp6`, `udp6`, `tls6`, `sips6`. Default `udp` |
| proxy | string | ip/hostname of a proxy where to send the call |
| username | string | authentication username on INVITE. If not specified, `auth_username` is used |
| auth_username | string | authentication username on INVITE |
| password | string | password used on INVITE |
| realm | string | realm used for authentication on INVITE. If empty - any auth realm is allowed |
| contact_uri_params | string | string, that will be added to Contact URI as params |
| force_contact | string | local contact header will be overwritten by the given string |
| expected_cause_code | int | SIP cause code expected as the call result (e.g. `200`, `486`, `603`). Default `200` |
| expected_duration | int/range | expected duration of the call in seconds. Test considered failed if actual duration is different or not within `min-max` range |
| expected_setup_duration | int/range | expected duration of the call setup (INVITE - 200 OK) in seconds. Test considered failed if actual duration is different or not within `min-max` range |
| expected_codec | string | expected last seen codec to be used on this call |
| hangup | int | call duration in seconds before hangup. Default `0`: the call is not hung up by the caller |
| max_duration | int | maximum call duration in seconds; the call is considered failed if it lasts longer |
| max_ring_duration | int | max ringing duration in seconds before cancel. Default `60` |
| early_cancel | int | if `1`, the caller hangs up the call as soon as it reaches early/ringing (18x) state, and also immediately if it reaches connected (200 OK) state. Useful to test CANCEL handling and race conditions |
| wait_until | string | call state to wait for: `CALLING`, `EARLY`, `CONNECTING`, `CONFIRMED` or `DISCONNECTED`. See [Execution flow](#execution-flow) |
| call_count | int | do this call `N` times. Default `1` |
| call_interval_ms | int | delay in milliseconds between consecutive calls when `call_count` > 1. Default `0` (no delay) |
| play | string | path to file to play upon answer or `echo` to loop back received audio, or `silence` (no audio, default option). Note, in a case of `echo` option, `record` is ignored |
| record | string | path to file to record audio upon answer. Can be `auto`, in this case filename would be `/srv/<call_id>_<remote_contact>_rec.wav` |
| record_early | bool | if `true` early media will be also recorded |
| play_dtmf | string | list of DTMF symbols to be sent upon answer. Supports [Asterisk](https://docs.asterisk.org/Latest_API/API_Documentation/Dialplan_Applications/SendDTMF/#arguments)-like syntax, namely `w` for a half second pause, `W` for a one second pause |
| expected_dtmf | string | list of DTMF symbols expected to be received |
| re_invite_interval | int | interval in seconds at which a re-invite with SDP will be sent |
| rtp_stats | bool | if `true` the JSON result will include a report on RTP transmission, see [Results](#results) |
| min_mos | float | minimal [MOS](https://en.wikipedia.org/wiki/Mean_opinion_score) value for this call |
| late_start | bool | if `true` no SDP will be included in the INVITE and will result in a late offer in 200 OK/ACK |
| srtp | string | comma-separated values of the following: `sdes` - add SDES support, `dtls` - add DTLS-SRTP support, `force` - make SRTP mandatory. Note, if you don't specify `force`, call would be made with plain RTP |
| srtp_crypto | string | Ordered list of SRTP crypto suites to accept, `:` or `,` separated, e.g. `AEAD_AES_256_GCM,AES_CM_128_HMAC_SHA1_80`. Needs `sdes` or `dtls` in `srtp`. Default: every suite compiled in |
| tls_ciphers | string | TLS cipher list for this action's TLS transport, `:` or `,` separated, in preference order (OpenSSL names, see `--tls-list-ciphers`). Only with `transport` `tls`, `tls6`, `sips` or `sips6`; ignored with a warning otherwise |
| tls_version | string | Allowed TLS versions for this action's TLS transport: `tlsv1_2`, `tlsv1_3`, `tlsv1_2,tlsv1_3`, `tlsv1_2+` (1.2 and newer), `tlsv1_3+`. TLS 1.0/1.1 are not supported. Default: PJSIP default (**no TLS 1.3**) |
| expected_tls_version | string | Expected TLS version if applicable |
| expected_tls_cipher | string | Expected TLS chiper if applicable |
| expected_srtp_crypto | string | Expected SRTP crypto chiper if applicable |
| timer | string | control SIP session timers, possible values are: `inactive`, `optional`, `required` or `always` |
| require_100rel | string | [RFC3262](https://www.ietf.org/rfc/rfc3262.txt) support. `force` - will place 100rel in Require header. `optional` - will cause 100rel to be used if the UAS indicates that it supports it. `none` by default |
| disable_turn | bool | if `true` - global TURN configuration is ignored for this account |
| process_transfers | bool | handling of an incoming REFER (blind transfer) on this call. `true` (default): the transfer is executed. `false`: it is answered according to `refer_reply_code` / `refer_notify_status`. See [Incoming REFER handling](#incoming-refer-handling) |
| refer_reply_code | int | only with `process_transfers="false"`: SIP response code sent to an incoming REFER, `200`..`699`. `0` or negative: drop the REFER silently. Default `202` |
| refer_notify_status | int | only with `process_transfers="false"` and a 2xx `refer_reply_code`: final sipfrag status sent in the NOTIFY sequence. `0` disables the NOTIFY sequence. Default `200` |

Nested elements: [x-header](#x-header), [check-header](#check-header), [check-message](#check-message).

*Note: when `call_count` > 1 and `record` is set to an explicit filename (not `auto`), each call records to a separate file.
A `_<n>` suffix is appended before the extension, where `n` is the 1-based call index (e.g. `rec_1.wav`, `rec_2.wav`).*

#### Example: re-invite with new codec
```xml
<config>
    <actions>
        <action type="codec" disable="all"/>
        <action type="codec" enable="pcma" priority="250"/>
        <action type="codec" enable="pcmu" priority="248"/>

        <!-- call that will last 12 seconds and re-invite every 2 seconds -->
        <action type="call"
            expected_cause_code="200"
            caller="16364990640@125.22.198.115"
            callee="12349099229@sip.mydomain.com"
            max_duration="55" hangup="12"
            auth_username="65454659288" password="adaadzWidD7T"
            realm="sip.mydomain.com"
            re_invite_interval="2"
            rtp_stats="true"
        />
        <action type="wait" ms="3000"/> <!-- let the call get established -->
        <action type="codec" disable="pcma"/>
        <!-- re-invite will now use pcmu forcing a new session -->
        <action type="wait" ms="3000"/> <!-- this will wait 3 seconds -->
        <action type="codec" enable="pcma" priority="250"/>
        <!-- re-invite will now use pcma forcing a new session -->

        <action type="wait" complete="true" ms="60000"/> <!-- Wait until the calls are disconnected -->
    </actions>
</config>
```

#### Example: overwriting local contact header
```xml
<config><actions>
    <action type="codec" disable="all"/>
    <action type="codec" enable="pcma" priority="250"/>
    <action type="codec" enable="gsm" priority="249"/>
    <action type="codec" enable="pcmu" priority="248"/>

    <action type="call"
        transport="udp"
        caller="+15147371787@fakecustomer.xyz"
        callee="+911@edgeproxy1"
        auth_username="20255655"
        password="qntzhpbl"
        realm="sip.flowroute.com"
        rtp_stats="true"
        late_start="false"
        force_contact="sip:+15147371787@10.10.2.5:5777"
        play="/git/voip_ranger/voice_ref_files/reference_8000_12s.wav"
        hangup="5">

    <x-header name="Foo" value="Bar"/>
    </action>
    <action type="wait" complete="true" ms="30000"/>
</actions></config>
```

### accept

Answers incoming calls. One test result per received call.

| Name | Type | Description |
| ---- | ---- | ----------- |
| match_account | string | account that will receive this call: an `account` made via `register`, falling back to match the user part of an incoming call RURI, or `default` to catch all.</br>*Note, in this case account parameters specified at `register` will override account-specific parameters that are defined here, for ex. `transport` or `srtp`* |
| match_from | string | additional filter, that allows filter multiple calls on a same account based on a From header in a regex-way |
| label | string | test description or label |
| transport | string | force a specific transport for all messages on accepted calls. Default: all available transports |
| force_contact | string | optional URI to be put as Contact for accept account. Helps bypass NAT-related issues during inbound call testing |
| call_count | int | the amount of calls to receive to consider the action completed. Default `-1` (completed without receiving any call) |
| code | int | SIP response code to answer with, must be > `100` and < `700`. Default `200` |
| reason | string | SIP reason phrase returned alongside `code` (e.g. `Busy Here` with `code="486"`) |
| response_delay | int | delay in seconds before `100 Trying` response is sent. Useful to test timeouts and race conditions |
| ring_duration | int | ringing duration in seconds |
| early_media | bool | if `true` 183 with SDP and early media is used |
| hangup | int | call duration in seconds before hangup |
| max_duration | int | maximum call duration in seconds; the call is considered failed if it lasts longer |
| cancel | string | `optional` - mark the test passed, if the call was canceled by the caller before answer, `force` - mark test passed ONLY if the call was canceled by the caller. Make sure that you set `ring_duration` > 0 |
| fail_on_accept | bool | if `true` - receiving this call counts as a failed test |
| expected_cause_code | int | SIP cause code expected as the call result. Default `200`. Value `487` could be combined with `fail_on_accept` parameter |
| expected_duration | int/range | expected duration of the call in seconds. Test considered failed if actual duration is different or not within `min-max` range |
| expected_setup_duration | int/range | expected duration of the call setup (INVITE - 200 OK) in seconds. Test considered failed if actual duration is different or not within `min-max` range |
| expected_codec | string | expected last seen codec to be used on this call |
| wait_until | string | call state to wait for: `INCOMING`, `EARLY`, `CONNECTING`, `CONFIRMED` or `DISCONNECTED`. See [Execution flow](#execution-flow) |
| play | string | path to file to play upon answer or `echo` to loop back received audio, or `silence` (no audio, default option). Note, in a case of `echo` option, `record` is ignored |
| record | string | path to file to record audio upon answer. Can be `auto`, in this case filename would be `/srv/<call_id>_<remote_contact>_rec.wav` |
| record_early | bool | if `true` early media will be also recorded |
| play_dtmf | string | list of DTMF symbols to be sent upon answer. Supports [Asterisk](https://docs.asterisk.org/Latest_API/API_Documentation/Dialplan_Applications/SendDTMF/#arguments)-like syntax, namely `w` for a half second pause, `W` for a one second pause |
| expected_dtmf | string | list of DTMF symbols expected to be received |
| re_invite_interval | int | interval in seconds at which a re-invite with SDP will be sent |
| rtp_stats | bool | if `true` the JSON result will include a report on RTP transmission, see [Results](#results) |
| min_mos | float | minimal [MOS](https://en.wikipedia.org/wiki/Mean_opinion_score) value for this call |
| late_start | bool | if `true` answer with no SDP in the 200 OK, expecting a late offer in the ACK |
| srtp | string | comma-separated values of the following: `sdes` - add SDES support, `dtls` - add DTLS-SRTP support, `force` - make SRTP mandatory |
| srtp_crypto | string | Ordered list of SRTP crypto suites to accept, `:` or `,` separated, e.g. `AEAD_AES_256_GCM,AES_CM_128_HMAC_SHA1_80`. Needs `sdes` or `dtls` in `srtp`. Default: every suite compiled in |
| tls_ciphers | string | TLS cipher list for this action's TLS transport, `:` or `,` separated, in preference order (OpenSSL names, see `--tls-list-ciphers`). Only with `transport` `tls`, `tls6`, `sips` or `sips6`; ignored with a warning otherwise |
| tls_version | string | Allowed TLS versions for this action's TLS transport: `tlsv1_2`, `tlsv1_3`, `tlsv1_2,tlsv1_3`, `tlsv1_2+` (1.2 and newer), `tlsv1_3+`. TLS 1.0/1.1 are not supported. Default: PJSIP default (**no TLS 1.3**) |
| expected_tls_version | string | Expected TLS version if applicable |
| expected_tls_cipher | string | Expected TLS chiper if applicable |
| expected_srtp_crypto | string | Expected SRTP crypto chiper if applicable |
| timer | string | control SIP session timers, possible values are: `inactive`, `optional`, `required` or `always` |
| require_100rel | string | [RFC3262](https://www.ietf.org/rfc/rfc3262.txt) support. `force` - will reject incoming calls unless it has 100rel in Supported header, `optional` - will cause 100rel to be used if UAC indicates that it supports it. `none` by default |
| disable_turn | bool | if `true` - global TURN configuration is ignored for this account |
| process_transfers | bool | handling of an incoming REFER (blind transfer) on accepted calls. `true` (default): the transfer is executed. `false`: it is answered according to `refer_reply_code` / `refer_notify_status`. See [Incoming REFER handling](#incoming-refer-handling) |
| refer_reply_code | int | only with `process_transfers="false"`: SIP response code sent to an incoming REFER, `200`..`699`. `0` or negative: drop the REFER silently. Default `202` |
| refer_notify_status | int | only with `process_transfers="false"` and a 2xx `refer_reply_code`: final sipfrag status sent in the NOTIFY sequence. `0` disables the NOTIFY sequence. Default `200` |

Nested elements: [x-header](#x-header), [check-header](#check-header), [check-message](#check-message).

#### Example: wait until a certain amount of calls is received
```xml
<config>
  <actions>
    <action type="accept" match_account="default" call_count="3" hangup="5"/>
    <!-- waits until 3 calls are received and finished, at most 60 seconds.
         If fewer calls arrive, the accept is reported as FAIL -->
    <action type="wait" complete="true" ms="60000"/>
  </actions>
</config>
```

See also [Example: starting a TLS server](#example-starting-a-tls-server) and the examples under [check-header](#check-header).

### register

Registers an account. The account can then receive calls (`accept` with `match_account`) and be used by `call`, `bxfer`, `hold`, `unhold` and `subscribe`.

| Name | Type | Description |
| ---- | ---- | ----------- |
| username | string | AOR username - From/To/Contact header user part. Mandatory |
| password | string | account password. Mandatory |
| registrar | string | SIP UAS handling registration where the messages will be sent. Mandatory |
| auth_username | string | authentication username. If not specified, `username` is used |
| account | string | internal identifier, also used in `match_account` in `accept` action. If not specified, `username` is used |
| aor | string | account Address Of Record. If not specified - `<username@registrar>` |
| label | string | test description or label |
| transport | string | force a specific transport `tcp`, `udp`, `tls`, `sips`, `tcp6`, `udp6`, `tls6`, `sips6`. Default `udp` |
| proxy | string | ip/hostname of a proxy where to send the register |
| realm | string | realm used for authentication. If empty - any auth realm is allowed |
| expected_cause_code | int | SIP cause code expected as the registration result. Default `200` |
| contact_uri_params | string | string, that will be added to Contact URI as params |
| unregister | bool | unregister the account `<username@registrar;transport=x>` |
| reg_id | string | if present outbound and other related parameters will be added (see [RFC5626](https://datatracker.ietf.org/doc/html/rfc5626)) |
| instance_id | string | same as `reg_id`, if not present, it will be generated automatically |
| rewrite_contact | bool | default `false`, if `true` detect public IP when registering and rewrite the contact header |
| srtp | string | comma-separated values of the following: `sdes` - add SDES support, `dtls` - add DTLS-SRTP support, `force` - make SRTP mandatory. Used for incoming calls to this account |
| srtp_crypto | string | Ordered list of SRTP crypto suites to accept, `:` or `,` separated, e.g. `AEAD_AES_256_GCM,AES_CM_128_HMAC_SHA1_80`. Needs `sdes` or `dtls` in `srtp`. Default: every suite compiled in |
| tls_ciphers | string | TLS cipher list for this action's TLS transport, `:` or `,` separated, in preference order (OpenSSL names, see `--tls-list-ciphers`). Only with `transport` `tls`, `tls6`, `sips` or `sips6`; ignored with a warning otherwise |
| tls_version | string | Allowed TLS versions for this action's TLS transport: `tlsv1_2`, `tlsv1_3`, `tlsv1_2,tlsv1_3`, `tlsv1_2+` (1.2 and newer), `tlsv1_3+`. TLS 1.0/1.1 are not supported. Default: PJSIP default (**no TLS 1.3**) |
| expected_tls_version | string | Expected TLS version if applicable. Also the default for an `accept` on this account |
| expected_tls_cipher | string | Expected TLS chiper if applicable. Also the default for an `accept` on this account |
| expected_srtp_crypto | string | Not checked on the registration (no media); the default for an `accept` on this account |
| require_100rel | string | [RFC3262](https://www.ietf.org/rfc/rfc3262.txt) support. Depends on use of this account as UAC or UAS later. If used as UAC - see [call](#call), in a case of UAS - [accept](#accept) respectively |
| disable_turn | bool | if `true` - global TURN configuration is ignored for this account. Used for incoming calls to this account |

Nested elements: [x-header](#x-header), [check-header](#check-header), [check-message](#check-message). Checks are evaluated against the responses to the REGISTER, so there is no need to spell out `method="REGISTER"`.

#### Example: testing registration
```xml
<config>
  <actions>
    <!-- note: proxy param to send to a proxy -->
    <action type="register" label="register target.com"
            transport="udp"
            account="VR_ENV_USERNAME"
            username="VR_ENV_USERNAME"
            auth_username="VR_ENV_USERNAME"
            password="VR_ENV_PASSWORD"
            proxy="172.16.7.1"
            realm="target.com"
            registrar="target.com"
            expected_cause_code="200"
    />
    <action type="wait" complete="true" ms="10000"/>
  </actions>
</config>
```

#### Example: testing registration and checking the REGISTER response
```xml
<config>
  <actions>
    <action type="register" label="register target.com"
            transport="udp"
            username="VR_ENV_USERNAME"
            auth_username="VR_ENV_USERNAME"
            password="VR_ENV_PASSWORD"
            realm="target.com"
            registrar="target.com"
            expected_cause_code="200"
    >
        <check-header name="Expires" value="3600"/>
        <!-- Check the registration expiry granted by the registrar -->
        <check-header name="Contact" regex="^.*;expires=.*" count="all"/>
        <!-- The registrar may return several Contact headers, all of them must carry an expires param -->
        <check-header name="P-Associated-URI" count="2"/>
        <!-- Check that exactly 2 associated URIs were returned -->
        <check-message regex="^Server:.*" fail_on_match="true"/>
        <!-- The registrar should not leak its Server header -->
    </action>
    <action type="wait" complete="true" ms="10000"/>
  </actions>
</config>
```

### wait

Pauses the scenario. See [Execution flow](#execution-flow).

| Name | Type | Description |
| ---- | ---- | ----------- |
| ms | int | the amount of milliseconds to wait before executing the next action, or before disconnecting calls and exiting at the end of the scenario. `-1`: wait forever |
| complete | bool | if `true` stop waiting as soon as all running tests are completed, at most `ms` milliseconds. When the deadline is reached, every `accept` still expecting calls (`call_count`) is reported as `FAIL` |

```xml
<!-- wait forever, e.g. a server accepting calls -->
<action type="wait" ms="-1"/>
<!-- wait 5 seconds -->
<action type="wait" ms="5000"/>
<!-- wait until all tests are completed, at most 30 seconds -->
<action type="wait" complete="true" ms="30000"/>
<!-- wait until all tests are completed, without time limit -->
<action type="wait" complete="true" ms="-1"/>
```

### message

Sends a SIP MESSAGE. One test result per message.

| Name | Type | Description |
| ---- | ---- | ----------- |
| from | string | `user@host` of the sender, used as the account URI (`sip:` is added). An existing account with this name or URI is reused |
| to_uri | string | `user@host` part of the URI in the To header |
| text | string | the MESSAGE body to send. Mandatory |
| username | string | authentication username |
| password | string | authentication password |
| realm | string | realm used for authentication. If empty - any auth realm is allowed |
| transport | string | force a specific transport `tcp`, `udp`, `tls`, `sips`, `tcp6`, `udp6`, `tls6`, `sips6`. Default `udp` |
| label | string | test description or label |
| expected_cause_code | int | SIP cause code expected as the MESSAGE result. Default `200`. Set it to `202` when the server answers `202 Accepted` |

Nested elements: [x-header](#x-header) (appended to the outgoing MESSAGE), [check-header](#check-header) and [check-message](#check-message) (evaluated against the response to the MESSAGE, `method` defaults to `MESSAGE`).

#### Example: sending a message
```xml
<?xml version="1.0"?>
<config>
  <actions>
    <action type="message" label="testing SIP message" transport="udp"
      expected_cause_code="202"
      text="Message in a bottle."
      from="123456@in.the.ocean"
      to_uri="15876580542@in.the.ocean"
      username="123456"
      password="pass"
     />
    <action type="wait" complete="true" ms="10000"/>
  </actions>
</config>
```

#### Example: sending a message with custom headers and checking the response
```xml
<?xml version="1.0"?>
<config>
  <actions>
    <action type="message" label="testing SIP message" transport="udp"
      expected_cause_code="202"
      text="Message in a bottle."
      from="123456@in.the.ocean"
      to_uri="15876580542@in.the.ocean"
      username="123456"
      password="pass"
    >
        <x-header name="X-Foo" value="Bar"/>
        <!-- Appended to the outgoing MESSAGE -->
        <x-header name="User-Agent" value="voip_ranger"/>
        <check-header name="Server" regex="^kamailio.*"/>
        <!-- Checked on the response to the MESSAGE -->
    </action>
    <action type="wait" complete="true" ms="10000"/>
  </actions>
</config>
```

### accept_message

Receives SIP MESSAGEs. One test result per received message.

| Name | Type | Description |
| ---- | ---- | ----------- |
| account | string | account used if it matches the user part of an incoming message RURI, or `default` to catch all |
| message_count | int | the amount of messages to receive to consider the action completed. Default `-1` (completed without receiving any message) |
| transport | string | force a specific transport for all messages on accepted messages. Default: all available transports |
| label | string | test description or label |

Nested elements: [check-header](#check-header) and [check-message](#check-message), evaluated against the incoming MESSAGE, `method` defaults to `MESSAGE`.

#### Example: receiving a message
```xml
<?xml version="1.0"?>
<config>
  <actions>
    <action type="register" label="register" transport="udp"
      expected_cause_code="200"
      username="123456"
      password="password"
      registrar="pbx.somewhere.time"
     />
    <action type="wait" complete="true" ms="10000"/>
    <action type="accept_message"
      account="123456"
      message_count="1"
     />
    <action type="wait" complete="true" ms="30000"/>
  </actions>
</config>
```

#### Example: receiving a message and checking it
```xml
<?xml version="1.0"?>
<config>
  <actions>
    <action type="accept_message"
      account="123456"
      message_count="1"
    >
        <check-header name="X-Foo" value="Bar"/>
        <!-- Check a custom header on the incoming MESSAGE -->
        <check-header name="From" regex="^.*sip:15876580542@.*"/>
        <check-message regex="^Content-Type: text/plain.*"/>
    </action>
    <action type="wait" complete="true" ms="30000"/>
  </actions>
</config>
```

### bxfer

Blind transfer: sends a REFER inside an established call. One test result per transfer.

| Name | Type | Description |
| ---- | ---- | ----------- |
| caller | string | `user@host` of the account who is doing the transfer. Mandatory |
| to_uri | string | transfer destination URI `user@host`. Mandatory. Normalised to name-addr format. Supports optional URI escaped parameters e.g: `to_uri="+19995550100@pbx.example.com?X-param=value1&amp;X-param2=value2"` |
| label | string | test description or label |
| expected_cause_code | int | expected SIP response code from the REFER transaction (end of NOTIFY sequence). Default `200` |

*Notes:*
- *`to_uri` is sent in the `Refer-To` header in name-addr form, e.g. `<sip:19995550100@pbx.example.com>`; the `sip:` scheme is added when omitted. A `to_uri` already wrapped in `<>` is passed verbatim and must include the scheme itself.*
- *When matching `caller` (also for `hold`/`unhold`) against account URIs, a leading `+` is ignored on both sides, so `caller="15147371787@..."` also matches an account registered as `sip:+15147371787@...`. Avoid accounts differing only by a leading `+` in one scenario.*
- *`bxfer` takes no nested elements: `x-header`, `check-header` and `check-message` under a `bxfer` action are ignored. To check an outgoing REFER, put a `check-header`/`check-message` with `method="REFER"` on the `accept` action of the receiving side.*

#### Example: blind transfer
```xml
<config>
  <actions>
    <action type="call" label="call-to-transfer"
            transport="udp"
            expected_cause_code="200"
            caller="15147371787@pbx.example.com"
            callee="12011111111@pbx.example.com"
            auth_username="15147371787"
            password="secret"
            realm="pbx.example.com"
            hangup="20"
    />
    <action type="wait" ms="5000"/>
    <!-- note: wait until the call is established before sending the REFER -->
    <action type="bxfer" label="blind-transfer"
            caller="15147371787@pbx.example.com"
            to_uri="19995550100@pbx.example.com"
            expected_cause_code="200"
    />
    <action type="wait" complete="true" ms="25000"/>
  </actions>
</config>
```

#### Incoming REFER handling

The `call` and `accept` actions accept three parameters controlling what happens when the remote side sends a REFER (blind transfer) inside an established call:

- `process_transfers="true"` (default): the transfer is executed - the REFER is accepted and a new call is placed toward the `Refer-To` target.
- `process_transfers="false"`: the transfer is NOT executed. The REFER is intercepted and answered with `refer_reply_code` (default `202`):
  - a 2xx reply is followed by the implicit-subscription NOTIFY sequence: sipfrag `100 Trying` (`Subscription-State: active`), then sipfrag `refer_notify_status` (default `200`, `Subscription-State: terminated`). Set `refer_notify_status="0"` to suppress the NOTIFY sequence. It is also suppressed when the REFER carries `Refer-Sub: false` ([RFC 4488](https://www.rfc-editor.org/rfc/rfc4488));
  - a non-2xx reply (e.g. `603`) creates no subscription ([RFC 3515](https://www.rfc-editor.org/rfc/rfc3515)), so no NOTIFY is sent;
  - `refer_reply_code="0"` drops the REFER silently - no reply, no NOTIFY.

`refer_notify_status` is the transfer outcome you report to the transferor: `200` (default) makes the transferor believe the transfer succeeded, while a failure code such as `486` or `603` simulates a transfer that was attempted but failed - useful to test how the PBX/B2BUA reacts to transfer failure (reconnecting the original parties, announcements, teardown).

Retransmitted REFERs are re-answered, but checks and the NOTIFY sequence are not applied twice. Out-of-range values fall back to the defaults with a WARNING in the log. `check-header`/`check-message` with `method="REFER"` are evaluated in both modes.

#### Example: receiving a call and declining a blind transfer with 603
```xml
<config>
  <actions>
    <action type="accept"
            match_account="default"
            hangup="30"
            code="200" reason="OK"
            process_transfers="false"
            refer_reply_code="603"
    >
        <check-header name="Refer-To" method="REFER" regex="^.*sip:19995550100@.*"/>
        <!-- validate the transfer target even though the transfer is declined -->
    </action>
    <action type="wait" complete="true" ms="60000"/>
  </actions>
</config>
```

### hold / unhold

`hold` puts the active call of an account on hold, `unhold` resumes it ([RFC 3264](https://datatracker.ietf.org/doc/html/rfc3264)). They do not produce a test result of their own.

| Action | Name | Type | Description |
| ------ | ---- | ---- | ----------- |
| hold | caller | string | `user@host` of the account whose active call should be put on hold. Or `account` from `register`, same logic as `match_account` from `accept`. Mandatory |
| unhold | caller | string | `user@host` of the account whose held call should be resumed. Or `account` from `register`, same logic as `match_account` from `accept`. Mandatory |

*Note: a call that goes through a hold/unhold sequence is recorded in separate files.
Each segment after an unhold gets a `_<n>` suffix appended to the file name, where `n` is the unhold sequence number (e.g. `rec_1.wav`, `rec_2.wav`).
The first part, before the call is put on hold, uses the name without a suffix. So, in the example below, you will have `rec.wav` + `rec_1.wav`.*

#### Example: hold / unhold
```xml
<config>
  <actions>
    <action type="call" label="call-to-hold"
            transport="udp"
            expected_cause_code="200"
            caller="15147371787@pbx.example.com"
            callee="12011111111@pbx.example.com"
            auth_username="15147371787"
            password="secret"
            realm="pbx.example.com"
            record="rec.wav"
    />
    <action type="wait" ms="3000"/>
    <!-- Put the call on hold after 3 sec and stop recording rec.wav -->
    <action type="hold" caller="15147371787@pbx.example.com"/>
    <action type="wait" ms="5000"/>
    <!-- Resume the call after 5 sec and start recording in rec_1.wav -->
    <action type="unhold" caller="15147371787@pbx.example.com"/>
    <action type="wait" complete="true" ms="20000"/>
  </actions>
</config>
```

### subscribe

Subscriber-side only: `subscribe` sends a SUBSCRIBE from an existing account (create it by `register` or `call`) and reports the result asynchronously. One test result per subscription.

| Name | Type | Description |
| ---- | ---- | ----------- |
| caller | string | `user@host` of the account sending the SUBSCRIBE, or the `account` name from `register`. Mandatory |
| to_uri | string | subscription target `user@host`. Mandatory for `event="presence"` and `event="dialog"`. Not used for `event="message-summary"` (see below) |
| event | string | `presence`, `dialog`, or `message-summary`. Default `presence` |
| label | string | test description or label. Default `subscribe` |
| expires | int | requested subscription expiration in seconds. Only adjustable for `event="message-summary"` (default `300`); ignored (with a warning) for `presence`/`dialog`, which pjsua2 fixes at `PJSUA_PRES_TIMER` (~300s) |
| expected_cause_code | int | expected SIP response code to the SUBSCRIBE request itself. Default `200` |
| expected_notify_events | string | assert the exact `notify_events` sequence (state and timing). Format: `"state1,tmin1-tmax1;state2,tmin2-tmax2;..."`, e.g. `expected_notify_events="trying,0-100;early,20-60;confirmed,60-200;terminated,9500-10500"`. See below |

Nested elements: [check-header](#check-header) and [check-message](#check-message), evaluated against every NOTIFY received on the subscription. `NOTIFY` is the default `method` for checks under a `subscribe` action, so it can be omitted. `x-header` is not supported on `subscribe`.

A subscription still active at the end of the scenario is reported with the NOTIFY events received so far.

#### Events

* **`presence`** - standard presence (RFC 3856). `to_uri` is the watched resource.
* **`dialog`** - dialog event / BLF (RFC 4235), e.g. watching whether a monitored line is in a call. `to_uri` is the watched resource.
* **`message-summary`** - MWI (RFC 3842). Account-scoped: it subscribes to the *caller's own* AOR, so `to_uri` is not used. It attaches to registration, so the account must already be registered - if the REGISTER fails, no SUBSCRIBE is ever sent and the test never completes.

#### notify_events: the recorded NOTIFY timeline

Every NOTIFY received on the subscription - not just the last one - is recorded into a `notify_events` array in the result, independently of whatever `check-message` checks pass or fail. Each entry is:

```json
{"t_ms": 5041, "state": "confirmed", "reason": ""}
```

| Field | Description |
| ---- | ----------- |
| t_ms | Milliseconds since the SUBSCRIBE was confirmed (first 2xx response), i.e. since the subscription started |
| state | The **monitored resource's own state**, read from the NOTIFY body. Package-specific - see table below |
| reason | Set only when the **subscription itself** is ending (not the resource) - the `Subscription-State` header's `reason` param, e.g. `noresource`. Empty otherwise |

`state` is deliberately *not* the SIP-level `Subscription-State` header (`active`/`pending`/`terminated`) - that header describes the SUBSCRIBE/NOTIFY relationship, not the thing you're watching, and both happen to reuse the word "terminated" for different reasons: a monitored call ending (`state`) vs. the subscription itself ending (`reason`). A `dialog`/BLF subscription commonly reports several `state` transitions - `early` → `confirmed` → `terminated` - while the *subscription* stays active the whole time watching for the next call, so `reason` stays empty across all of them.

`state` values, by `event`:

| event | state comes from | possible values |
| ---- | ----------- | ----------- |
| `dialog` | The `<dialog><state>` element of the `application/dialog-info+xml` body ([RFC 4235 §4.2](https://datatracker.ietf.org/doc/html/rfc4235#section-4.2)) - i.e. the watched line/call's own INVITE-dialog state | `trying`, `proceeding`, `early`, `confirmed`, `terminated` |
| `presence` | The `<tuple><status><basic>` element of the `application/pidf+xml` body ([RFC 3863](https://datatracker.ietf.org/doc/html/rfc3863)) | `open`, `closed`, or `unknown` if the body couldn't be read |
| `message-summary` | The `Messages-Waiting:` line of the `application/simple-message-summary` body ([RFC 3842 §5.1](https://datatracker.ietf.org/doc/html/rfc3842#section-5.1)) | `yes`, `no` |

#### expected_notify_events: asserting the NOTIFY sequence inline

Rather than analysing `notify_events` after the fact, `expected_notify_events` asserts it directly and turns a mismatch into a `FAIL`, the same way `check-message`/`check-header` do for a single NOTIFY - useful when you know the exact sequence a scenario should produce (e.g. a BLF watch through one call: `trying` → `early` → `confirmed` → `terminated`).

Format: `"state1,min1-max1;state2,min2-max2;..."` - semicolon-separated entries, each `state,min-max` where `min`/`max` are a millisecond range for that entry's `t_ms` (see `notify_events` above for what `t_ms` and `state` mean).

```xml
expected_notify_events="trying,0-100;early,20-60;confirmed,60-200;terminated,9500-10500"
```

Matching rules:
* Positional, not set-based. The 1st expected entry is checked against the 1st actual `notify_events` entry, the 2nd against the 2nd, and so on - not "does this state appear somewhere". Entries in `notify_events` whose `state` is empty are ignored.
* `state` is matched case-insensitively.
* `min`/`max` are inclusive, and compared against that entry's actual `t_ms`.
* Extra or missing events are both a FAIL.

#### Example: presence subscribe, analysing the NOTIFY sequence
```xml
<config>
  <actions>
    <action type="register" label="register watcher"
            transport="udp"
            account="watcher"
            username="watcher"
            auth_username="watcher"
            password="secret"
            realm="pbx.example.com"
            registrar="pbx.example.com"
            expected_cause_code="200"
    />
    <action type="wait" ms="500"/>
    <action type="subscribe" label="subscribe-presence"
            caller="watcher"
            to_uri="alice@pbx.example.com"
            event="presence"
            expected_cause_code="200"
    >
        <check-message method="NOTIFY" regex="open"/>
        <!-- evaluated against every NOTIFY received on the subscription -->
    </action>
    <action type="wait" complete="true" ms="30000"/>
  </actions>
</config>
```

#### Example: dialog/BLF subscribe, asserting the NOTIFY sequence with expected_notify_events
```xml
<config>
  <actions>
    <action type="register" label="register watcher"
            transport="udp"
            account="watcher"
            username="watcher"
            auth_username="watcher"
            password="secret"
            realm="pbx.example.com"
            registrar="pbx.example.com"
            expected_cause_code="200"
    />
    <action type="wait" ms="500"/>
    <action type="subscribe" label="subscribe-blf"
            caller="watcher"
            to_uri="alice@pbx.example.com"
            event="dialog"
            expected_cause_code="200"
            expected_notify_events="trying,0-100;early,20-60;confirmed,60-200;terminated,9500-10500"
    />
    <!-- alice receives and answers a call here, which runs for ~10s -->
    <action type="wait" complete="true" ms="15000"/>
  </actions>
</config>
```
If alice's call is answered later or hangs up earlier than expected, the corresponding entry's timing check fails and the `subscribe-blf` test result is `FAIL`, with the `expected_notify_events` block in the result showing exactly which position and value didn't match.

### codec

Enables, disables and orders codecs for the calls that follow. No test result.

| Name | Type | Description |
| ---- | ---- | ----------- |
| enable | string | codec name, ex. `g722`, `pcma`, `opus` or `all` |
| disable | string | codec name, ex. `g722`, `pcma`, `opus` or `all` |
| priority | int | 0-255, where zero means to disable the codec |

```xml
<config>
  <actions>
    <action type="codec" disable="all"/>
    <action type="codec" enable="pcmu" priority="250"/>
    <!-- more actions ... -->
    <action type="wait" complete="true" ms="30000"/>
  </actions>
</config>
```

### turn

Global STUN/TURN/ICE configuration for the accounts created after it. No test result. Each account can opt out with `disable_turn="true"`.

| Name | Type | Description |
| ---- | ---- | ----------- |
| enabled | bool | if `true` STUN/TURN/ICE server usage will be enabled |
| server | string | STUN/TURN server URI or IP:port |
| username | string | TURN server username |
| password | string | TURN server password |
| password_hashed | bool | if `true` use hashed password, default plain password |
| sip_stun_use | bool | if `true` SIP reflective IP is used with signaling |
| media_stun_use | bool | if `true` STUN reflective IP is used with media/SDP |
| stun_only | bool | if `true` TURN and ICE are disabled and only STUN is used |
| disable_ice | bool | if `true` ICE mechanism is disabled |
| ice_trickle | bool | if `true` Trickle ICE mechanism is used |

```xml
<config>
  <actions>
    <action type="turn" enabled="true" server="x.x.x.x:3478" username="foo" password="bar"/>
    <!-- more actions ... -->
    <action type="wait" complete="true" ms="30000"/>
  </actions>
</config>
```

## Results

The result file (`--output`) has one JSON object per line, written as results become available. The file as a whole is therefore not a valid JSON document: parse it line by line.

The first and last lines describe the scenario:
```json
{"scenario": {"state":"start", "name":"/xml/my_scenario.xml", "time":"..."}}
{"scenario": {"state":"end" ,"result":"PASS", "name":"/xml/my_scenario.xml", "time":"...", "total tasks":"2", "completed tasks":"2"}}
```
The `end` line's `result` is `PASS` when every task produced a result (task count matched), even if some tests failed: use the [exit code](#exit-codes) to know whether all tests passed.

Every other line is one test result, keyed by `<result number>/<total tasks>`:
```json
{"1/2": {"label": "first call", "action": "call", "result": "PASS", "result_text": "...",
         "expected_cause_code": 200, "cause_code": 200, "reason": "...", "callid": "...",
         "from": "...", "to": "...", "start": "...", "end": "...",
         "transport": "udp", "srtp": "none", "peer_socket": "...", "codec": "pcma",
         "duration": 5, "setup_duration": 0, "hangup_duration": 5, "max_duration": 0,
         "expected_duration": 0, "expected_setup_duration": 0, "expected_codec": "",
         "call_info": {"local_uri": "...", "remote_uri": "...", "local_contact": "...", "remote_contact": "..."},
         "sip_latency": {"invite100Ms": 12, "invite18xMs": 40, "invite200Ms": 1200}}}
```

| Field | Present | Description |
| ----- | ------- | ----------- |
| result / result_text | always | `PASS` or `FAIL`, and the reason of a failure |
| cause_code / expected_cause_code | always | the final SIP code and the expected one |
| dtmf_recv / expected_dtmf | when DTMF was received / expected | received and expected DTMF symbols |
| sip_latency | `call` | milliseconds from INVITE to the first 100, 18x and 200 responses |
| check | when the action has checks | one entry per `check-header`/`check-message` with its own `PASS`/`FAIL` |
| notify_events / expected_notify_events | `subscribe` | see [subscribe](#subscribe) |
| rtp_stats | `rtp_stats="true"` | RTP statistics, see below |

### RTP statistics

With `rtp_stats="true"`, one entry is added to the `rtp_stats` array every time a media session is created (e.g. after a re-invite with a new codec):
```json
{
  "rtp_stats": [
    {
      "rtt": 0,
      "remote_rtp_socket": "10.250.7.88:4028",
      "codec_name": "PCMA",
      "clock_rate": "8000",
      "Tx": {
        "jitter_avg": 0,
        "jitter_max": 0,
        "pkt": 105,
        "kbytes": 16,
        "loss": 0,
        "discard": 0,
        "mos_lq": 4.5,
        "mos_cq": 4.4
      },
      "Rx": {
        "jitter_avg": 0,
        "jitter_max": 0,
        "pkt": 105,
        "kbytes": 16,
        "loss": 0,
        "discard": 0,
        "mos_lq": 4.5,
        "mos_cq": 4.4
      }
    },
    {
      "rtt": 0,
      "remote_rtp_socket": "10.250.7.89:40230",
      "codec_name": "PCMU",
      "clock_rate": "8000",
      "Tx": {
        "jitter_avg": 0,
        "jitter_max": 0,
        "pkt": 501,
        "kbytes": 78,
        "loss": 0,
        "discard": 0,
        "mos_lq": 4.5,
        "mos_cq": 4.4
      },
      "Rx": {
        "jitter_avg": 0,
        "jitter_max": 0,
        "pkt": 501,
        "kbytes": 78,
        "loss": 0,
        "discard": 0,
        "mos_lq": 4.5,
        "mos_cq": 4.4
      }
    }
  ]
}
```

`mos_lq` is the listening quality MOS, `mos_cq` the conversational quality MOS (also accounting for delay).

## Docker

### Files

```
docker/
├── Dockerfile        # multi-stage build (Debian bookworm) of pjsip + voip_ranger from the local source tree
├── build_image.sh    # builds the local image (tag voip_ranger:latest by default)
├── entry.sh          # container entrypoint, configured with environment variables
├── run.sh            # docker run example starting the basic server scenario (xml/basic_server.xml)
├── voip_ranger.sh    # docker run example starting the TLS server scenario (../xml/tls_server.xml)
└── xml/              # example scenarios
```

### Building a local image

The image is built from your local checkout, so uncommitted changes are included. The build context is the repository root:

```bash
# from the repository root
docker build -f docker/Dockerfile -t voip_ranger .

# or with the helper script (no cache, optional tag argument)
docker/build_image.sh                    # -> voip_ranger:latest
docker/build_image.sh voip_ranger:dev    # custom tag
DOCKER=podman docker/build_image.sh      # force podman
```

The helper scripts in `docker/` (`build_image.sh`, `run.sh`, `voip_ranger.sh`) work with Docker and Podman: they use `docker` if it is installed, otherwise `podman`. Set `DOCKER=docker` or `DOCKER=podman` to choose. The `docker` commands in this README work unchanged with `podman`.

If the `pjproject` submodule is checked out (`git submodule update --init`), it is used as is. Otherwise the build clones pjsip `2.18`; pass `--build-arg PJSIP_VERSION=<tag>` to use another pjsip version.

### Running the local image

The container runs `/xml/${XML_CONF}.xml` and writes the JSON results to `/output/${RESULT_FILE}`. Mount your scenario folder at `/xml` and an output folder at `/output`:

```bash
mkdir -p output
docker run --rm \
  --net=host \
  -v $(pwd)/xml:/xml \
  -v $(pwd)/output:/output \
  -e XML_CONF=my_scenario \
  voip_ranger
echo "exit code: $?"
cat output/result.json
```

The exit code of `docker run` is the voip_ranger [exit code](#exit-codes).

With Podman on hosts with SELinux enforcing (Fedora, RHEL, CentOS), add `:z` to the volume options (`-v $(pwd)/xml:/xml:z -v $(pwd)/output:/output:z`), otherwise the container cannot read the scenario or write the results. The scripts in `docker/` add it automatically when the engine is Podman.

`docker/run.sh` starts the example server scenario `docker/xml/basic_server.xml` in the background.

| Variable | Default | Description |
| -------- | ------- | ----------- |
| `XML_CONF` | — (required) | scenario file name in `/xml`, without the `.xml` extension |
| `RESULT_FILE` | `result.json` | result file name in `/output` |
| `PORT` | `5060` | SIP listening port (TLS uses `PORT + 1`) |
| `LOG_LEVEL` | `2` | console log level |
| `LOG_LEVEL_FILE` | `2` | file log level |
| `VR_ENV_*` | | passed through to the scenario, see [Environment variables in scenarios](#environment-variables-in-scenarios) |

| Path | Description |
| ---- | ----------- |
| `/xml` | scenario files |
| `/output` | JSON results |
| `/voice_ref_files` | audio files for `play` (bundled reference files: `/voice_ref_files/reference_8000.wav`, `/voice_ref_files/reference_8000_12s.wav`) |

If `XML_CONF` is not set or `/xml/${XML_CONF}.xml` does not exist, the container exits with code `1`.

Arguments given after the image name are passed to the binary instead, and the environment variables above are then ignored. Use this to see the help, or for options `entry.sh` does not handle, such as TLS (see `docker/voip_ranger.sh`):

```bash
docker run --rm voip_ranger --help
docker run --rm --net=host -v $(pwd)/xml:/xml -v $(pwd)/output:/output -v $(pwd)/tls:/tls \
  voip_ranger --conf /xml/tls_server.xml --output /output/result.json --port 5060 \
  --tls-calist /tls/ca_list.pem --tls-cert /tls/certificate.pem --tls-privkey /tls/key.pem
```

## CI/CD integration

VoIP Ranger is designed to be used as a step in CI/CD pipelines: the [exit code](#exit-codes) of `docker run` fails the pipeline when tests do not pass, so no additional inspection of the JSON output is needed. Keep the result file as a build artifact for troubleshooting. More detailed guides are in [ai/](ai/SKILLS.md).

### GitHub Actions

```yaml
- name: Run VoIP tests
  run: |
    docker run --rm \
      --net=host \
      -v ${{ github.workspace }}/xml:/xml \
      -v ${{ github.workspace }}/output:/output \
      -e XML_CONF=my_scenario \
      -e RESULT_FILE=result.json \
      -e PORT=5060 \
      -e LOG_LEVEL=2 \
      -e LOG_LEVEL_FILE=10 \
      voip_ranger

- name: Upload test results
  if: always()
  uses: actions/upload-artifact@v4
  with:
    name: voip-ranger-results
    path: output/result.json
```

### GitLab CI

```yaml
voip_test:
  image: docker:latest
  services:
    - docker:dind
  script:
    - |
      docker run --rm \
        --net=host \
        -v $CI_PROJECT_DIR/xml:/xml \
        -v $CI_PROJECT_DIR/output:/output \
        -e XML_CONF=my_scenario \
        -e RESULT_FILE=result.json \
        -e PORT=5060 \
        -e LOG_LEVEL=2 \
        -e LOG_LEVEL_FILE=10 \
        voip_ranger
  artifacts:
    when: always
    paths:
      - output/result.json
```

### Shell / Makefile

```bash
docker run --rm \
  --net=host \
  -v $(pwd)/xml:/xml \
  -v $(pwd)/output:/output \
  -e XML_CONF=my_scenario \
  -e RESULT_FILE=result.json \
  voip_ranger
EXIT=$?

case $EXIT in
  0) echo "All tests passed" ;;
  2) echo "Tests failed — check output/result.json for details" ; exit 2 ;;
  3) echo "Task mismatch — an expected test did not run or an unexpected call arrived" ; exit 3 ;;
  *) echo "Fatal error (exit $EXIT)" ; exit $EXIT ;;
esac
```

## Dependencies and external tools

#### PJSUA2
PJSUA2 : A C++ High Level Softphone API : built on top of PJSIP and PJMEDIA
http://www.pjsip.org
http://www.pjsip.org/docs/book-latest/PJSUA2Doc.pdf
