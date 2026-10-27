# 阶段二：运行与验证

日期：2026-10-23。当前 C++ 客户端已实现，本文区分离线验证、实机结果与未验项目，不代表头部运动或说话人关联已完成。

## 构建与测试

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

CTest 包含 4 项：协议/ASR/几何、线程生命周期、CLI 契约、模拟板端 TCP 集成。最后一项只访问本机回环地址，需要允许本机 socket；不依赖真实板子，不发送机械动作。

离线已通过：任意分包、粘包、噪声同步、坏校验后恢复、GZIP/截断/解压限额、大图像跳过/交付、帧 ID 边界、ASR 替换/空终态/终态去重/会话隔离、几何偏差和无效框、握手/命令同 ID 重试、旧连接状态丢弃、重连不重放单次 TTS、停止指令和错误负载后继续接收。集成样本是 synthetic，不冒充实机原始帧。

## 日常命令

同一板子的控制接口只运行一个客户端。先结束旧的 C++ 或 Python 探针，再启动新程序；实测多个控制客户端会互相挤掉连接并引发反复重连。

```bash
# Listen to ASR and face metadata. Stop with Ctrl+C.
./build/micoultra-agent --config config/example.json

# Run a bounded test without decoding or retaining images.
./build/micoultra-agent --run-for-ms 30000 --images off

# Submit one TTS request after handshake.
./build/micoultra-agent --run-for-ms 15000 --tts 'Hello. This is a voice test.'

# Stop TTS once after handshake.
./build/micoultra-agent --run-for-ms 3000 --stop-tts --faces off

# Enable image delivery to the library callback.
./build/micoultra-agent --run-for-ms 5000 --images on

# Run the event loop without board connections.
./build/micoultra-agent --offline --run-for-ms 1000
```

默认连接 `10.42.0.50:19199` 和 `10.42.0.50:9090`。IP/端口可由配置和 `--host`、`--port`、`--video-port` 覆盖。连接失败时程序退避重试；运行时限或 Ctrl+C 会取消连接/定时器，排空取消回调再退出。

`--tts` 与 `--stop-tts` 是一次性命令，首次握手后提交，不在重新连接后重放。同一连接中未确认的协议消息最多重试 3 次，沿用相同 ID；仍未确认则断开重连，不宣称已播放。当前退出码 0 表示运行正常结束，不单独证明硬件能力成功，应检查对应事件。

## 图像开关与人脸数据

配置：

```json
{
  "video": {
    "port": 9090,
    "enabled": true,
    "receive_images": false
  }
}
```

- `enabled` / `--faces on|off` 控制 9090 连接；需要人脸时保持开启。
- `receive_images` / `--images on|off` 控制本机是否保留并交付图像负载，默认关闭，不影响人脸事件。
- 关闭图像时仍消费混合通道的数据并 ACK，按块跳过图像，不分配完整图像缓冲，不解码或保存图像；不是让板子停止传输图像。
- 开启时库输出含字节数据的 ImageFrame，CLI 只限频打印长度/格式，不显示或保存图像。
- 人脸库回调保留每个元数据帧；CLI 日志约限频到 5Hz，目标消失可及时报告。图像描述日志约限频到 1Hz。

库事件另带 steady_clock 接收时间 received_at，供后续判断新鲜度。`faces.frame` 日志包含 `epoch`、`frame_index`、`image_width`、`image_height` 和 `faces`。每个有效人脸包含：

| 字段 | 含义 |
| --- | --- |
| track_id | 板端 faceInfo.faceIndex，0 也是有效值，不保证跨重连或目标丢失后不变 |
| box | 人脸框 x、y、宽、高 |
| wakeup / quality | 板端唤醒和人脸质量状态，不能独立当作当前发声依据 |
| center_px | 人脸中心在图像中的像素坐标 |
| offset_px | 人脸中心减画面几何中心，右/下为正 |
| offset_normalized | 像素偏差除以画面宽/高的一半，无量纲，正常框范围内为 -1 到 1 |
| coordinate_space | 日志标识图像坐标为 image_right_down |

没有有效人脸时 `faces` 为空，不能继续用旧框。后续控制仍需检查数据新鲜度、确认相机安装/镜像/主点与机械轴，按阶段三/六标定增益和限位。这里不输出未经标定的电机角度、不发送舵机命令、不自动认定某张脸就是当前说话人。语音 VAD 的 `face_id` 另外上报，尚未确认与 track_id 的对应关系。

## 事件与资源限制

`asr.partial` 展示合并中的文字，`asr.final` 每轮只输出一次；`vad.event` 保留语音活动和 face_id。TTS 分为 submitted、synthesis_started、synthesis_ended，以及独立 command.ack，三者不等于声学播放结束。合成事件不附带可靠请求 ID 时 command_id 为 0，不伪造关联。

`runtime.metrics` 记录每秒定时器的调度延迟，`board.statistics` 在退出时汇总读取回调耗时、帧/字节、去重、重试、队列峰值及丢弃图像计数。它们不等于完整语音响应延迟。

当前限制：控制负载受协议 16 位长度限制；非图像 JSON/GZIP 解压后最多 1MiB，单图像最多 8MiB，单次网络读 16KiB；有序写队列最多 128 项、未确认请求最多 32 项、接收去重缓存最多 1024 项。ASR 同时最多 32 个活动会话，单会话 512 个片段/替换标记、合并文字最多 64KiB，终态缓存 128 个会话。半帧连续 5 秒没有进展会重连。接收错误使用新连接代次隔离旧回调。

## 当前实机结果

- C++ 控制握手成功，9090 返回 JPEG 格式和 1432×1228 图像尺寸。
- 单次 TTS 返回 ACK、合成开始和 error=0，用户已现场确认 C++ 测试语音出声。
- 人脸元数据已在 C++ 中读到有效 track_id、框及中心偏差，也观测到目标消失事件。
- 另一个 5 秒实机样本开启 `--images on`，成功交付 JPEG 图像事件，同时收到 61 条人脸元数据，解析错误为 0；`--stop-tts` 命令也收到 ACK。该样本没有正在播放的语音，因此仅验证停止命令被确认，尚未验证播放中断效果。
- C++ 已收到“你好你是谁”“喂喂喂”“喂你是谁”“Hello hello”等最终结果，用户已确认与原话一致；还收到一条空终态，后续 AgentRuntime 不应将空文本作为用户请求送给 LLM。这是基础一致性验证，不代表正式识别准确率评测。
- 一个 12 秒单客户端样本收到 149 条人脸元数据，跳过约 11.96MB 图像负载，parse_errors=0；控制读取回调最大约 0.83ms，视频读取回调最大约 1.28ms。只是本次环境样本，不是性能保证。
- 多客户端冲突样本不作为稳定性证据；用单客户端样本和模拟重连测试分别评估。
- 最终 60 秒监听收到 748 条人脸元数据，跳过 748 帧图像、约 57.15MB 负载；解析错误为 0，控制/视频读取回调最大约 1.12/1.45ms，事件循环调度延迟最大约 0.57ms。只是该次环境样本。
- 用户确认在这次监听期间拔插了网线，之后识别内容一致且人脸数据继续返回。本次没有观察到 TCP 连接代次变化，按短暂链路中断后会话继续记录；不能冒充“实机连接被关闭后重新握手”的测试。后者由模拟板端主动关闭连接的测试覆盖。

现场日志在被 Git 忽略的 `logs/stage2-*.jsonl`，可能含用户识别文字。源码仅跟踪测试与汇总，不将现场日志提交到仓库。正式 C++ 原始帧录制/回放 CLI 尚未提供，当前保存的是类型化诊断事件。

阶段二基础实机验收已通过。实机长时间断网并使 TCP 会话真正失效后的重新握手可在阶段三继续补测；说话人与人脸 ID 关联、AEC、连续 TTS 播放语义、表情和舵机跟随属于后续阶段。

## 2026-10-27：识别结果空闲 500ms 结束

按用户选择，同一会话连续 500ms 没有新的有效 ASR 更新，上位机将当前合并文字输出为 `asr.final`，无需继续等待板端 `ls:true`。计时使用 steady_clock，由共享 I/O 线程的异步定时器驱动；新片段或替换结果重新计时。板端 `ls:true` 若先到则立即结束。

Final 日志增加 `final_reason`：`text_idle_timeout` 表示本地识别结果空闲超时，`board_ls` 表示板端结束。会话键仍为 epoch、sid 和 stream_id；两种结束共用完成缓存（最近 128 个会话），缓存中的迟到片段和板端 Final 均丢弃，不再次提交。断连和关闭清理计时与中间结果，不补发旧 Final。

这是用户明确选择的文字结果空闲策略，不是音频静默检测。网络或识别服务超过 500ms 没返回结果也可能提前截断；同一会话结束后迟到的修正不会再改写已提交内容。未修改板端 VAD 配置，也未接入音频检测。空结果不会变成有效用户请求，后续 AgentRuntime 仍需过滤空文本。

验证：离线时钟测试覆盖 499/500ms 边界、新片段续期、独立会话、板端先结束、迟到结果去重和重置；模拟 TCP 集成覆盖无板端 Final 时自动结束、续期、迟到片段/Final 丢弃和下一会话正常结束。真实板端体验和截断率仍待现场验证。

本次构建环境中 GCC 11 与 GCC 12 均出现过编译器内部崩溃，最终独立 GCC 12 构建成功；`ctest --test-dir build-gcc12 --output-on-failure` 为 4/4 通过（含回环 TCP）。原 `build/` 程序未更新。本次实机验证请使用：

```bash
./build-gcc12/micoultra-agent --config config/example.json --run-for-ms 60000 2>&1 | tee logs/stage2-text-idle.jsonl
```

复现构建：`cmake -S . -B build-gcc12 -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON -DCMAKE_CXX_COMPILER=/usr/bin/g++-12`，随后 `cmake --build build-gcc12 --parallel 1`。测试没有连接真实板子，没有执行机械动作。

## 2026-10-27：类型化 dispatcher 与日志订阅者

新增 `include/micoultra/aiui_event_dispatcher.hpp` 与内部 `src/aiui_event_logger.*`。Runtime 中不再包含按事件类型格式化日志的 visit；日志限流保留原有输出语义，不影响其他订阅者。AiuiClient 对外 EventHandler 接口及板端协议保持不变，首次握手 CLI 命令延后到当前分发完成后执行。

新增确定性测试覆盖类型筛选、多订阅者顺序、未订阅事件、注册冻结、嵌套分发拒绝、异常后继续通知及恢复分发标志、人脸/图像日志限流不丢业务帧、图像引用不复制和 ASR Final 日志字段。新增本机模拟板端测试，验证订阅者异常穿过 AiuiClient/Channel 返回运行线程，不被误记为协议解析错误。原有 ASR 500ms、协议、CLI、重连及 TTS 单次执行测试继续运行。

实机语音、人脸和断连恢复尚未针对本次重构复测；本轮测试只使用本机模拟板端。

本次最终验证：`cmake --build build-gcc12 --parallel 2` 成功，`ctest --test-dir build-gcc12 --output-on-failure` 为 6/6 通过（含两项本机回环测试）。新版程序为 `build-gcc12/micoultra-agent`，原 `build/` 程序未更新。
