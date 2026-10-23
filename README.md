# MICOUltraAgent

Voice interaction and action control for the MICOUltra robot head. The iFLYTEK AIUI board handles microphones, wakeup, ASR and TTS. The host manages LLM calls, local knowledge, head motion and Flexiv RDK plans.

Updated: 2026-10-23. Stage 1 is complete. The C++ runtime builds and passes offline tests; C++ board communication is not implemented yet. A Python probe has verified the basic ASR/TTS hardware path.

## Build and run

Ubuntu 22.04 amd64, with GCC, CMake, zlib development files, apt-get and dpkg-deb. Python 3 is required for tests only.

```bash
cd ~/workspace/MICOUltraAgent
bash scripts/bootstrap-deps.sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

The bootstrap script downloads pinned Ubuntu packages into `.deps/`. It does not need sudo or install system packages. Build versions are recorded in the development guide.

```bash
./build/micoultra-agent --help
./build/micoultra-agent --config config/example.json --check-config
./build/micoultra-agent --config config/example.json --run-for-ms 1000
./build/micoultra-agent --config config/example.json
```

The last command runs until Ctrl+C or SIGTERM. Configuration order is defaults, explicit JSON file, then CLI overrides. Logs use JSON Lines on stderr. The host field currently accepts IPv4/IPv6 addresses, not DNS names. Port and timeout settings will be used by board communication in stage 2.

## Project documents

- [Development guide](docs/development-guide.md): implementation order, acceptance criteria and progress.
- [C++ architecture](docs/cpp-architecture.md): modules, threads, streaming and action rules.
- [Interface research](docs/aiui-interface-research.md): official AIUI capabilities and hardware limits.
- [Agent instructions](AGENTS.md): entry point for future code generation.

## Source control

This directory is a standalone Git repository using the `main` branch. Track source, tests, example config, build scripts and documentation. Local dependencies, build output, logs, Python caches and private environment/config files are ignored.

Use `git status` and `git diff` before committing a completed, verified change. A local commit is a checkpoint, not a remote backup. Configure a remote only when its URL is provided; use `git push -u origin main` for the first upload and `git push` for later commits. Do not force-push shared branches.

## Intended behavior

Users can ask questions using background instructions and local documents about MICOUltra product positioning, Flexiv company background and demonstrations. Product positioning is distinct from live robot localization; live location requires a separate tool.

Registered tools support head nods, head shakes, robot status and approved Flexiv plans. A spoken plan name or alias maps to an exact approved name. The host asks for confirmation, checks current robot conditions and executes once. Feedback distinguishes accepted, started, completed, stopped, failed and unknown states.

Local retrieval can work with a cloud LLM, but retrieved excerpts sent with a request leave the host. Keep API keys in environment variables or ignored local files.

## Runtime design

C++20, CMake and Boost.Asio. Namespace: `flexiv::micoultra`. The design follows the I/O runner, network, frame codec and business parsing layers in `workspace/flexiv_amr_sdk`; it keeps the existing Boost.Asio dependency.

One `IoContextRunner` owns a dedicated I/O thread. The host keeps session state on that executor. Blocking model requests, retrieval and RDK calls use separate bounded workers as needed. The RDK worker owns robot access. The core has no ROS dependency.

```mermaid
flowchart TD
    User[User speech] --> Board[AIUI board: wakeup and ASR]
    Board --> Link[AiuiLink]
    Link --> Agent[AgentRuntime]
    Agent --> Model[LLM API]
    Model <--> Knowledge[Local knowledge]
    Model --> Actions[ActionCoordinator]
    Actions --> Head[Head driver]
    Actions --> RDK[Flexiv RDK]
    Head --> Agent
    RDK --> Agent
    Model --> Speech[SpeechQueue]
    Agent --> Speech
    Speech --> Link
    Link --> Board
    Board --> Speaker[Speaker]
```

## Hardware verification record

Ubuntu shares Wi-Fi Internet over `enp0s31f6`, using NetworkManager profile `MICOUltra-Shared`. Host address: `10.42.0.1/24`; DHCP pool: `10.42.0.10–254`. Board MAC: `06:87:28:6c:75:cc`; last observed IP: `10.42.0.50`.

The board address is a DHCP lease. Reconnection often keeps it, but the address is not reserved. Recheck it before testing or provide `--host`.

Verified using the Python probe:

- TCP `10.42.0.50:19199` and protocol handshake ACK.
- TTS command ACK, synthesis start, synthesis end with `error:0`, and speaker output confirmed by the user.
- Incremental `iat` text with `apd`, `rpl/rg` correction and `ls:true`. One final utterance was a greeting meaning "hello".
- The board also returns its own `nlp` answer. Integration must select one answer path to avoid duplicate replies.

Observed status: AIUI `6.6.0001.0046`, `wakeup_mode:mmsp`, and `cae_mode:sleep` while idle. Face-associated VAD events appeared before ASR. A `server disconnected` event alone does not prove a network failure; check the wakeup and session lifecycle.

Not yet verified: AEC, natural interruption, consecutive TTS behavior, playback completion, incremental text input to TTS, or ASR/TTS after disabling default answers.

## Python hardware probe

```bash
python scripts/aiui_probe.py --host 10.42.0.50 --seconds 60
python scripts/aiui_probe.py --host 10.42.0.50 --seconds 30 --tts 'Hello. This is a voice test.'
```

The probe handles framed TCP data, checksums, handshake retries, ACKs, duplicate events and GZIP. It prints raw events and sends a TTS request once after handshake. It is not a production client and does not assemble final ASR text or reconnect automatically. Synthesis completion does not prove acoustic playback completion.

## Layout

```text
MICOUltraAgent/
├── CMakeLists.txt
├── AGENTS.md
├── include/micoultra/
├── src/
├── apps/
├── config/
├── tests/
├── scripts/
└── docs/
```

## Open integration details

Confirm the exact board/voice-card model, firmware package, ASR/TTS licenses, cloud requirements, playback/reference wiring and the supported way to disable default replies. Before physical action tests, obtain the head protocol, limits, installed RDK version, robot connection settings and allowed plan list. Model integration requires the chosen provider, model and authentication method. Knowledge content requires approved product and company sources.
