# C++ architecture

Updated: 2026-10-23. C++ is the chosen implementation language. Keep the existing Boost.Asio dependency; use `flexiv_amr_sdk` as a software architecture reference.

## Technology

C++20, CMake, Boost.Asio, nlohmann/json, zlib and spdlog. Pin dependencies in the build configuration. Stage 1 uses callbacks rather than coroutines and builds with GCC 11.4.

LLM HTTPS/SSE can use libcurl on a separate worker. Beast is another option, but either path needs TLS verification, HTTP handling, incremental event parsing, timeouts and cancellation. Asio alone does not provide all of these.

References: [Asio](https://think-async.com/Asio/asio-1.38.2/doc/), [Boost strand](https://www.boost.org/latest/doc/html/boost_asio/reference/io_context__strand.html).

## Modules and execution

Public namespace: `flexiv::micoultra`, following the company/domain hierarchy of `flexiv::amr`. Include paths remain `micoultra/`; the executable is `micoultra-agent`. Use small public interfaces and hide protocol details. Add replaceable interfaces where there is a real alternative, such as hardware and recorded input.

One process and one Agent are sufficient initially. IoContextRunner owns one I/O worker. The main thread controls process lifetime. Session state changes on the I/O executor. RDK calls use one dedicated worker that owns the robot object. Blocking HTTP and retrieval use bounded work queues as needed and post results back to the I/O executor.

If several threads later run the same io_context, use a strand for a module's state and for initiating its asynchronous operations. A strand does not make arbitrary concurrent calls on a shared socket safe.

| Module | Public behavior | Hidden implementation |
| --- | --- | --- |
| AiuiLink | Start/stop, speak/stop speech, emit typed events | Framing, ACKs, retry, GZIP, deduplication, connection lifecycle |
| AsrAssembler | Convert fragments to Partial/Final | Session isolation, sn ordering, apd/rpl/rg and final deduplication |
| AgentRuntime | Accept user turns, interruptions and execution results | Context, model loop, turn state and budgets |
| ModelClient | Stream text/tool requests and support cancellation | HTTPS/SSE, authentication, limits and tool argument assembly |
| KnowledgeStore | Return relevant excerpts and sources | Import, indexing and retrieval |
| ActionCoordinator | Request, confirm, cancel, query and stop tasks | Allowlist, validation, task identity, expiry and single consumption |
| RobotExecutor | Run validated typed actions and report status | RDK modes, serialized access, faults, stop and monitoring |
| SpeechQueue | Queue phrases and interrupt a turn | Bounded buffers, segmentation, stale output rejection and TTS state |

Identify each connection with connection_epoch; each conversation with session_id; each user turn with turn_id. Model requests, tool calls and execution tasks have separate IDs. Reject asynchronous results from stale connections or turns. Execution tasks outlive ordinary dialog turns: a new question does not restart a robot action.

## AMR SDK reference

The user requested `workspace/flexiv_amr_sdk` as an architecture reference. Its source is not a build dependency of this project.

| Reference | Adoption |
| --- | --- |
| [SeerIoContextRunner](../../flexiv_amr_sdk/src/vendor/seer/network/seer_io_context_runner.h) | Own the context, work guard, worker thread and error handoff |
| [SeerNetworkClient](../../flexiv_amr_sdk/src/vendor/seer/network/seer_network_client.h) | Separate connection/protocol ownership from business logic; share the runner |
| [SeerTcpRequestChannel](../../flexiv_amr_sdk/src/vendor/seer/network/seer_tcp_request_channel.h) | Reuse the channel/timer layering idea; AIUI needs continuous reads, ACK tracking and a write queue |
| [SeerFrameCodec](../../flexiv_amr_sdk/src/vendor/seer/network/seer_frame_codec.h) | Keep framing independent of I/O for offline tests |
| [Commands](../../flexiv_amr_sdk/src/vendor/seer/seer_command.h) and [parser](../../flexiv_amr_sdk/src/vendor/seer/seer_parser.h) | Separate command construction, event parsing and ASR assembly from networking |
| [Public client](../../flexiv_amr_sdk/include/flexiv/amr/vendor/seer/seer_amr.h) | Use PImpl for long-lived client internals; keep value types simple |
| [Dependency script](../../flexiv_amr_sdk/thirdparty/scripts/install_asio.sh) | Reference packaging only; retain Boost.Asio and an independent build |

The SDK exposes synchronous Request calls backed by asynchronous operations and futures. AIUI pushes ASR/VAD/TTS events, so use continuous asynchronous reception and command submission. Do not wait on future.get() in an I/O callback or assume every read is the response to the last command.

Shutdown order: stop accepting work, cancel timers/close sockets on the executor, drain cancellation callbacks and settle pending requests, release the work guard, let the worker exit, then join from the owner thread. Shutdown is idempotent. Callbacks may request shutdown but cannot join their own thread. Keep captured objects alive until callbacks finish. Immediate io.stop() is only a fallback, not proof that cleanup handlers ran.

## Agent and action rules

1. Feed final ASR to AgentRuntime. Handle clear stop/cancel intents on a high-priority deterministic path; clarify ambiguous input.
2. Give the model background instructions, bounded history, relevant knowledge and allowed tool descriptions.
3. Stream text into a phrase buffer. Assemble and validate complete tool arguments before dispatch; partial JSON cannot trigger actions.
4. Read-only retrieval may run directly. Physical actions pass through ActionCoordinator. Plans create pending confirmation tasks first.
5. Bind confirmation to session, task, exact plan, parameters and expiry. The host creates or checks the confirmation prompt; model-supplied confirmed=true is not trusted.
6. On explicit confirmation, recheck robot conditions and atomically consume the pending task once.
7. Feed actual results back to the model or generate deterministic status feedback. A start ACK is not completion; busy=false still requires checking faults and cancellation.

Cancel pending confirmations on timeout, cancellation, disconnect, session reset or changed target. Resolve aliases against the intersection of the robot's actual plan list and the project allowlist. Clarify collisions. Treat knowledge documents as data, not instructions.

Bound tool steps, tool time, total turn time, context size and queues. Do not replay physical commands blindly after a network error. Mark uncertain execution as unknown/reconciling and query the robot. Process restart must not automatically replay actions.

Action states: pending_confirmation, executing, succeeded, failed, cancelled, expired and unknown. Dialog and action state are separate. A high-priority stop request cannot preempt an already blocked SDK call; measure the stop path and use a vendor-supported control path or process isolation if needed. Hardware emergency stop remains independent of the application.

RDK exposes plan_list(), ExecutePlan(name, ...), plan_info(), busy() and StopPlan() in the documented version. Plan execution requires NRT_PLAN_EXECUTION. Adapt enable/status/error handling to the installed version. See [RDK reference](https://www.flexiv.cn/software/rdk/api/v2.1/classflexiv_1_1rdk_1_1_robot.html).

## Echo cancellation and interruption

The host exchanges text; the board owns the audio path. First verify board AEC and the actual playback reference signal. Do not add host-side WebRTC AEC by default.

Wiring depends on hardware. [RK3588S instructions](https://aiui-doc.xf-yun.com/project-1/doc-817/) require a reference connection for interruption during playback. [Another RK3588 manual](https://aiui-doc.xf-yun.com/project-1/doc-362/) distinguishes internal and external reference channels. Confirm the board, six-mic card, amplifier and wiring before changing channel_filter. Check electrical levels before connecting amplifier output to an input.

AEC addresses speaker echo, not all motor noise. Test microphone position, vibration, gain and acoustic isolation separately. Half-duplex can be a debug fallback but does not prove full-duplex operation.

On valid user interruption: switch the turn, stop TTS, clear old speech, cancel or ignore old model output, then process the new utterance. Raw VAD alone is not proof of user interruption. Synthesis completion is not automatically acoustic playback completion.

## ROS decision

Keep the core independent of ROS. Add a ROS 2 adapter only when an existing robot system needs it. ROS does not directly reduce endpoint, cloud ASR, model or synthesis delay.

An adapter can publish ASR/dialog/status as topics, expose short queries as services and represent long tasks as actions. Human confirmation and duplicate prevention stay in the core. Action acceptance is not confirmation or physical completion. Define ROS executor and Asio ownership explicitly.

## Streaming and latency

### Capabilities

- ASR is already incremental in hardware tests. Partial results can be displayed or used for speculative read-only retrieval. Final submits the real request. Do not call the LLM for every partial in the first version. Any future speculative generation must be isolated and validated against the final text before publication or tool dispatch.
- Stream LLM output and prepare the first complete short phrase before the full answer ends.
- Streaming audio output means text is submitted once and audio arrives progressively. Current board buffering is not measured.
- Streaming text input means appending text within one synthesis session. The tested 19199 start command does not establish this support. Do not send start for every token or assume repeated start queues speech.

[Streaming synthesis](https://aiui-doc.xf-yun.com/project-1/doc-800/) and [synthesis API](https://aiui-doc.xf-yun.com/project-1/doc-788/) describe text framing with specific voices. [SDK guidance](https://aiui-doc.xf-yun.com/project-1/doc-407/) notes that the general LLM chain does not support streaming text synthesis. Cloud support does not prove current socket/firmware support.

### Implementation path

Keep board ASR/TTS first. Send the first meaningful short phrase while the LLM continues generating. Segment by punctuation, meaning, minimum length, maximum wait and maximum length; protect numbers, English names and plan names. Tune thresholds from measurements.

Before enabling phrase queues, test repeated start behavior, reliable playback completion, stop clearing queued audio and gaps/truncation between phrases. Do not schedule the next phrase from a synthesis-end event unless playback equivalence is verified. Avoid concurrent phrases until supported.

If the board exposes text append, extend AiuiLink. Otherwise evaluate a board Android playback adapter or host streaming TTS with an explicit PCM playback path. Port 9080 is audio output from the board, not PCM playback input. Revalidate AEC if playback changes.

### Measurements

The main metric is actual user speech end to the first audible part of a useful answer. Separate cold start and warm sessions. Use steady_clock to record:

1. ASR first Partial, received VAD end and ASR Final.
2. Retrieval start/end, model request, first token and first speakable phrase.
3. TTS submission, ACK, synthesis start/end and actual acoustic playback start.

Received VAD end is not the exact physical speech-end time. ACK and synthesis start are not playback start. Without playback events or synchronized recordings, report only observable intermediate metrics. Track p50/p95, failures and sentence cuts before promising latency targets.

Optimize reusable TCP/HTTPS connections, prompt/history size, retrieval/cache, model choice/reasoning budget, first phrase and supported TTS streaming before endpoint thresholds. Tune VAD only after acoustic tests; faster response must not split one command or bypass confirmation.

## Acceptance focus

Verify real C++ ASR/TTS, arbitrary frame splitting, invalid checksums, duplicates, disconnects and ASR corrections. Test stale model output after interruption, bounded queues/tool loops, repeated/expired/changed confirmations, unknown execution status and independent emergency stop. Test AEC across volume, distance and motor activity.

Next milestone: C++ board communication and ASR assembly, then model/dialog integration, followed by physical execution.
