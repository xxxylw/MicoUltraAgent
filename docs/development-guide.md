# Development guide

This is the implementation order and progress record for future code generation. [C++ architecture](cpp-architecture.md) defines module and concurrency rules. The README records usage and hardware observations.

Updated: 2026-10-23.

## Starting point

Use C++20, CMake and Boost.Asio, without a ROS dependency. Reference the layers and thread ownership in `flexiv_amr_sdk`; keep the current library choice. Python is a hardware probe, not the production runtime.

Python hardware tests have verified TCP/handshake at `10.42.0.50:19199`, incremental/final ASR and audible text TTS. The IP is dynamic; check or override it. AIUI version observed: `6.6.0001.0046`, with multimodal wakeup.

C++ stage 1 is implemented. Board communication, model calls and physical tools are not yet implemented. AEC, natural interruption, consecutive speech, playback completion, text append and operation after disabling default replies remain unverified.

## Stage status

| Stage | Deliverable | Status |
| --- | --- | --- |
| 1 | Buildable and configurable C++ runtime | Complete; build and offline tests passed |
| 2 | Persistent AIUI link, ASR assembly and CLI tests | Next |
| 3 | Latency baseline, playback semantics and AEC checks | Pending |
| 4 | Streaming LLM and voice dialog | Pending |
| 5 | Local knowledge retrieval | Pending |
| 6 | Tool confirmation, head motion and Flexiv execution | Pending |
| 7 | Whole-robot recovery, optimization and deployment | Pending |

Work in dependency order. Multiple stages may be completed in one work session. Meet current acceptance criteria before expanding. Ask for missing information when it affects implementation or hardware use. With hardware unavailable, continue offline implementation and mark physical checks as pending.

## Code generation workflow

1. Read the current status, source, build files and existing changes. Identify the concrete deliverable.
2. Check the environment and reuse working dependencies. New dependencies need a reproducible version and source.
3. Implement one complete path for the current stage. Inject dependencies at the composition root. Use recorded input and simulated execution where appropriate, rather than adding empty abstractions for future features.
4. Build and run relevant offline/hardware checks. A successful build is not hardware acceptance.
5. Update the stage status, usage and verification record. Report the result, evidence and next step.

Keep business logic in a reusable C++ library and provide a CLI first. Specify ownership, cancellation, timeouts and queue limits. Model protocol ACK, synthesis, playback and physical execution as different states.

Use simple English in all project files. Headers describe each function briefly and state necessary thread, lifetime or error rules. In .cpp files, comment only key steps and non-obvious constraints; do not repeat header descriptions. Python tools and tests use short English docstrings.

## Stage 1: C++ runtime

Work:

- Check Ubuntu, compiler, CMake, Boost, zlib, JSON and logging dependencies.
- Create a core library and CLI. Configure board address/port, timeouts and log level; support CLI overrides.
- Validate config, emit structured logs, exit cleanly and measure elapsed time with steady_clock.
- Create directories as needed: include/micoultra, src, apps, tests/fixtures, config and knowledge.
- Store secrets in environment variables or ignored local files. Example config contains no credentials; logs must not expose keys or authorization requests.

Acceptance: configure/build from a clean build directory; run help, config checks, invalid-input checks and orderly shutdown. Record actual commands and versions. Do not claim board support at this stage.

Delivered: micoultra_core and micoultra-agent, strict JSON config, CLI overrides, JSON Lines logging, signal/timed shutdown, and IoContextRunner. The runner owns a dedicated worker and work guard; Runtime cancels operations and releases the guard on the worker, then joins on the owner. It is single-use, drains cancellation callbacks on normal shutdown and reports worker failures after join. Destructor stop is an emergency fallback.

Environment: Ubuntu 22.04.5 amd64, GCC 11.4.0, CMake 4.4.0, Boost 1.74.0 (Ubuntu 1.74.0-14ubuntu3), nlohmann/json 3.10.5, spdlog 1.9.2, fmt 8.1.1 and system zlib 1.2.11. CMake requires exact versions except zlib, which has a minimum. Local packages are under .deps. See [build instructions](../README.md#build-and-run).

## Stage 2: C++ hardware path

Work:

- Follow the AMR reference decisions in the architecture document. Use the existing IoContextRunner and its cancel/drain/join lifecycle.
- Implement AiuiLink: persistent TCP, frame codec, checksum, handshake, ACK, retry, GZIP/JSON and bounded reconnect backoff.
- ACK promptly on the communication path; do not wait for a model, disk or robot call. Use one ordered write queue and keep buffers alive until writes finish.
- Bound frame buffers, decompressed size, duplicate cache and outgoing queue. Report invalid data. Clear old requests and ASR state on reconnect without replaying speech or robot actions.
- Implement AsrAssembler with connection epoch, sid/stream_id, sn, apd and rpl/rg. Emit Partial and one Final; do not concatenate filtered fields blindly.
- Provide listen, speak-once and stop-speech CLI operations. Record typed events and selected raw events for replay.

Offline acceptance: test representative TCP splits/joins, invalid checksum, GZIP, duplicate frames, message ID wrap, ASR replacement, empty final fragments, repeated final events, separate sessions and stale callbacks after reconnect. Label recorded samples with their origin and artificial edge cases as synthetic.

Hardware acceptance: C++ handshake succeeds; a spoken utterance prints one correct Final; the user confirms speech playback; reconnect recovers without replaying old commands. Preserve supporting events and timestamps.

## Stage 3: Playback and latency baseline

Work:

- Timestamp ASR Partial/Final, VAD and TTS submission/ACK/synthesis events. Measure acoustic playback separately using a supported playback event or recording.
- Test whether consecutive start replaces or queues speech, stop during playback and whether queued audio remains after stop.
- Check board, mic card, speaker/amplifier and reference wiring. Back up config before changes and keep a restore path.
- Test playback without user speech, real interruption, distance/volume and motor noise. Mark motor tests pending if motors are unavailable.
- Check how to suppress default replies while retaining ASR/TTS. Event filtering does not mean cloud NLP is disabled. Retest after persistent changes.

Acceptance: document playback capabilities and latency samples, separating observed events from acoustic checks. Choose a verified scheduling strategy. Without reliable playback completion/text append, document a fallback and vendor questions; do not use fixed sleeps as proof of reliable queuing. Set latency targets after measurement.

## Stage 4: Streaming LLM and dialog

Prerequisite: confirm the provider, model and authentication method. Without credentials, implement replay-based tests first.

Work:

- Implement HTTPS, incremental SSE/provider parsing, timeout and cancellation. A network chunk is not a complete model event.
- AgentRuntime owns session/turn IDs, bounded history and tool budgets. Submit Final text; initially use Partial for observation.
- SpeechQueue buffers meaningful phrases using stage-3 scheduling results. Do not emit incomplete numbers/names or tool JSON.
- On valid interruption, stop speech, clear old phrases and cancel/ignore old model output. Dialog interruption and robot stop are separate operations.
- Select one answer path so vendor and host replies do not compete.

Acceptance: live speech receives a model-generated spoken answer; test streamed output, provider failure, interruption and delayed stale responses. Confirm no duplicate replies on site. Retain whole-text or verified phrase mode until board text append is confirmed.

## Stage 5: Local knowledge

Import approved MICOUltra and Flexiv documents. Start with local Markdown and explainable retrieval returning sources and excerpts. Add vectors when document size and retrieval quality justify them. Retrieved text sent to a cloud model leaves the host.

Acceptance: a fixed question set covers hits, missing facts, conflicting sources and irrelevant retrieval. Answers cite evidence and do not invent missing facts. Mark example documents clearly; examples are not approved product facts.

## Stage 6: Tools and robot actions

Implement ActionCoordinator with a non-moving recording executor first. Then adapt the actual head protocol and installed RDK version.

Work:

- Define schemas, allowlists and ranges; dispatch only complete validated tool arguments.
- Enforce head angle/speed/count limits. Plan candidates are the intersection of actual robot plans and the speech allowlist. Support unambiguous spoken aliases.
- Bind pending confirmation to session, task, exact target, parameters and expiry; consume once atomically.
- Serialize RDK access on its worker. Verify stop response time. On uncertain execution, enter unknown/reconciling and query state.

Offline acceptance: missing/repeated/expired confirmation, changed targets/sessions, concurrent requests, interruption, disconnect and recovery do not cause unexpected or repeated execution. Treat read-only retrieval separately from motion.

Hardware acceptance: use a user-designated demo plan with valid operating conditions. Verify one confirmation starts one execution and start/end/failure/stop reporting is accurate. Hardware emergency stop remains independent. If wiring, connection details or an approved plan are missing, record the gap; do not choose unknown motion plans.

## Stage 7: Robot validation and deployment

Measure cold/warm latency, p50/p95, failures, network recovery, long runs and resource usage. Bound logs and define retention. Optimize endpoint waiting, model context/first token, retrieval and synthesis buffering based on data. Add ROS 2 only for a real integration need.

Acceptance: reproducible report for agreed scenarios; instructions for config, start/stop, restart and troubleshooting. Before systemd deployment, define working directory, credentials and device dependencies. Restart must not replay pending or previous execution commands.

## Verification record

| Date | Work | Evidence | Next |
| --- | --- | --- | --- |
| 2026-10-23 | Python hardware probe | Handshake, final iat, TTS error=0 and user-confirmed sound | C++ runtime |
| 2026-10-23 | Stage 1 | Clean configure/build; CLI contract passed six test groups; effective config checked | AiuiLink and AsrAssembler |
| 2026-10-23 | Architecture reference | Read AMR runner/client/channel/codec/parser/PImpl; adopt layering and worker ownership, retain Boost.Asio | Stage 2 |
| 2026-10-23 | Runner extraction | Build and CTest 2/2 passed; dedicated thread, cancellation drain, errors, single start and self-join checks | Stage 2 |
| 2026-10-23 | Namespace | Unified flexiv::micoultra; build and CTest 2/2 passed | Use for new modules |
| 2026-10-23 | English project text | Build and CTest 2/2 passed; no Chinese text in maintained project files; local document links and Python syntax passed | Stage 2 |

Append actual commands, pass/fail results and unverified items after changes. Mark a stage complete only when all its criteria pass; use hardware-pending when only offline work is complete.
