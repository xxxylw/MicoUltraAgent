# AIUI interface research

Date: 2026-10-23. This note records documentation findings. Later hardware results are in the README.

## Primary source

[Multimodal interaction kit development manual](https://aiui-doc.xf-yun.com/project-2/doc-398/), page marked updated 2025-06-03.

The full HTML was read during research after browser fetch timed out. A public-page curl request used `-k` because of a local certificate-chain issue. No credentials or user data were submitted.

## Documented capabilities

- UARTService forwards AIUIService results and host commands in both directions. AIUIService manages wakeup, endpoint detection, offline commands and cloud communication.
- UART1: 115200 baud, 8N1, no flow control. Socket port: 19199.
- Messages use binary frames, message IDs, little-endian length, checksums, ACKs and retries. AIUI result payloads are GZIP-compressed UTF-8 JSON. Raw JSON alone is not the wire protocol.
- `aiui_event` contains eventType, arg1, arg2, info and result. `sub_filter` supports `iat`, `nlp`, `asr` and `tpp`. Incremental ASR and final markers must be checked against actual firmware.
- AIUIProductDemo is optional. `{"type":"aiui_cfg","content":{"launch_demo":false}}` disables its launch. This is persistent configuration and restarts the service; do not send it each turn.
- Disabling the demo does not stop AIUIService or necessarily disable cloud NLP. Event filtering controls reporting, not cloud processing. Confirm an ASR-only configuration with the vendor for the installed version.
- External text TTS supports `start`, `pause`, `resume` and `stop`. Example logical message: `{"type":"tts","content":{"action":"start","text":"Hello"}}`. Frame it before transmission.
- `tts_event` eventType 0 means synthesis start; 1 means synthesis end with an error code. Neither proves that the speaker finished playback.
- A stop command supports software cancellation. Natural interruption still needs AEC, wakeup, endpoint, playback and stale-model-output tests.
- Port 9080 provides board-output audio: 16 kHz, 16 bit, mono, with VAD states 0/1/2/3. It is not a documented PCM playback input.

Additional references: [AIUI configuration](https://aiui-doc.xf-yun.com/project-1/doc-13/), [recognition and control protocol](https://aiui-doc.xf-yun.com/project-1/doc-367/), [streaming ASR](https://aiui-doc.xf-yun.com/project-1/doc-28/).

## Architecture conclusion

The board can provide wakeup/ASR/TTS while the host owns LLM calls, knowledge retrieval, conversation state and robot tools. The LLM and knowledge index do not need to run on the board.

Map spoken names to an approved plan, store a pending task with exact parameters and require explicit confirmation. Recheck robot conditions before execution. Deduplicate recognition and execution requests. The model must not generate arbitrary control code or declare a trusted confirmation by itself.

Flexiv plan interfaces were checked separately by the main task. See [RDK 2.1 Robot reference](https://www.flexiv.cn/software/rdk/api/v2.1/classflexiv_1_1rdk_1_1_robot.html). Adapt the actual code to the installed RDK version.

## Remaining hardware questions

Confirm the board and firmware match the manual, ASR/TTS licensing and network requirements, supported offline voices, audio wiring and electrical levels, head control interface, robot/RDK settings, approved plans and authoritative MICOUltra materials.
