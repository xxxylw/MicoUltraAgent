# 讯飞播放器反馈核查

日期：2026-10-27。仅核查官方文档、官方 SDK 常量源码与已有实机事件；未改板端配置或重启服务。

## 结论

当前板端存在可利用的**播放器状态事件**：`aiui_event.content.eventType = 15`，即 `EVENT_TTS`。官方文档把它定义为 SDK 托管播放器的开始、暂停、恢复、进度和完成回调；已有实机日志也收到 `arg1 = 1/5`。因此“目前只有合成开始/结束、没有找到播放反馈”已不再是完整结论。

但目前上位机仅把这类消息保存为通用 `board.event`，尚未建立播放器状态模型。要回答“播放器现在空闲吗”，应消费这些回调，并验证当前固件的 stop、覆盖、断连及请求关联边界；不能用 `synthesis_ended` 或未收到事件直接推导空闲。[回调解析 §2.6](https://aiui-doc.xf-yun.com/project-1/doc-16/)、[云端 TTS §3.2](https://aiui-doc.xf-yun.com/project-1/doc-23/)

## 数值不是猜测：官方源码依据

第一方仓库为 `IflytekAIUI/DemoCode`。本次固定源码提交 `414da5f64b7834cfc27e803b185be62fb7db1100`，其 `aiui/c/include/aiui/AIUIConstant.h` 定义如下：[官方常量头文件](https://github.com/IflytekAIUI/DemoCode/blob/414da5f64b7834cfc27e803b185be62fb7db1100/aiui/c/include/aiui/AIUIConstant.h#L394-L402)。同文件第 104 行及官方消息事件说明确认 `EVENT_TTS = 15`。[消息事件说明](https://aiui-doc.xf-yun.com/project-1/doc-14/)

| `eventType` | `arg1` | 官方符号 | 官方语义 |
| --- | --- | --- | --- |
| 15 | 1 | TTS_SPEAK_BEGIN | 开始播放 |
| 15 | 2 | TTS_SPEAK_PAUSED | 暂停播放 |
| 15 | 3 | TTS_SPEAK_RESUMED | 恢复播放 |
| 15 | 4 | TTS_SPEAK_PROGRESS | 播放进度 |
| 15 | 5 | TTS_SPEAK_COMPLETED | 播放完成 |

该头文件没有在这里定义 `arg1 = 0` 为“合成”；未知值应保留诊断。第一方源码证明常量定义，不单独证明当前设备固件所有边界行为均一致，仍需结合当前实机验证。

## 合成结果与播放状态分开

官方云端 TTS 文档 §2 的 `EVENT_RESULT` 用于合成音频及缓存进度，其中可能出现 `sid`、`dts`、`cancel` 等信息。§3.1 区分 `tts.play_mode = sdk`（Android SDK 托管系统播放器）和 `user`（开发者自行播放）；§3.2 才描述 `EVENT_TTS` 播放器回调。[云端 TTS](https://aiui-doc.xf-yun.com/project-1/doc-23/)

套件 Socket 另有 `type: tts_event`、`eventType: 0/1` 的包装事件，套件手册说明的是合成开始/结束。现有代码将其命名为 `synthesis_started/synthesis_ended`，同时将 `aiui_event eventType:15` 记录为 `board.event`。两类事件当前常相邻，但不能因为时间相邻就把所有固件、播放模式和中断路径中的两者视为同一种保证。[套件开发手册](https://aiui-doc.xf-yun.com/project-2/doc-398/)

## 已有实机证据与尚缺证据

已有 `logs/stage3-web-runtime-events.jsonl*` 样本包含多组：

- 本地 `tts.event phase=submitted`；
- 板端 `board.event event_type=15,arg1=1,arg2=0`，随后包装合成开始；
- 板端 `board.event event_type=15,arg1=5,arg2=0`，随后包装合成结束。

这些数据证明当前链路确实交付类型 15 和数值 1/5，而不是只有 SDK 文档理论支持。日志没有已保留的可靠 TTS 任务 ID。声学起止对应、自然完成、stop 中断和新 start 覆盖时的回调行为，以本轮父任务实机测试结果补充，不能仅凭过去相邻事件认定全部通过。

本轮父任务从现有唯一客户端的网页 SSE 又采集了受控样本，选定事件保存在 `/tmp/micoultra-player-research.jsonl`：

| 场景 | 已收到的事件 | 本轮能确认的范围 |
| --- | --- | --- |
| 正常短句 | `15/1` 在 elapsed 1006940ms，`15/5` 在 1012478ms，间隔约 5538ms | 当前固件在该次正常播放中返回 BEGIN/COMPLETED |
| 长句后 stop | `15/1` 在 1013192ms；stop 提交 1014196ms、ACK 1014197ms；其后观察 4 秒没有 `15/5` | 该次 stop 中断不提供可见 COMPLETED，不能把“等待完成回调”当作停播必有路径 |

这是当前固件的一次正常结束和一次停止中断的事件证据，不是所有情况下回调时限的保证；ACK 只确认协议消息，不能据此一律设置播放器 idle。覆盖场景仍需要专项记录。当前 C++ 代码未改为播放器状态机，本轮仅研究。

本次没有找到以下保证：

1. 每个 `EVENT_TTS` 都携带与上位机命令 ID 一一对应的请求标识；
2. stop/覆盖必定返回独立的 cancelled 事件，或必定不返回 completed；
3. `arg2` 在所有 `EVENT_TTS` 子类型中统一代表错误码；
4. 重连后可以查询并恢复当前具体播放任务；
5. “播放完成”回调就是喇叭物理最后一个采样结束的零误差时间戳。

因此必须保留未知状态和实机校验，不给并发播报或迟到事件虚构请求归属。

## 能否主动查询“空闲”

在已核查的套件 Socket、消息事件和云端 TTS 文档中，未找到已证实适用于当前固件的独立播放器 `isSpeaking/idle` 查询接口。

`CMD_GET_STATE = 1` 查询的是 AIUI **交互服务状态**，返回 idle/ready/working；不是播放器空闲。[官方常量头文件](https://github.com/IflytekAIUI/DemoCode/blob/414da5f64b7834cfc27e803b185be62fb7db1100/aiui/c/include/aiui/AIUIConstant.h#L132-L136)、[SDK 状态说明](https://aiui-doc.xf-yun.com/project-1/doc-15/)。套件 `status` 下的 volume/speech_device 等查询也没有给出等价播放器空闲的保证。[套件开发手册](https://aiui-doc.xf-yun.com/project-2/doc-398/)

这里的可行方向是**事件驱动的本地状态跟踪**，不是声称已有任意时刻都准确的远程状态查询。

## 对后续短句队列的约束

以下是基于官方接口和已知现场覆盖行为的实现建议，尚非本次交付的队列代码：

- 本地发出一句后立即进入 pending/busy，不等 BEGIN 才占用播放器，否则生成速度快时会连发并覆盖。
- BEGIN/RESUMED 进入 playing，PAUSED 仍占用当前句，不当作空闲。
- 只有属于当前有效播放流程的 COMPLETED 才可作为取下一句的依据；默认回复和其他播放源必须明确处理，不能假定所有类型 15 都来自本队列。
- stop/用户插话先作废旧队列，再停播，不把取消后的 completed 当作“继续旧队列”的信号。
- 初次连接/初始化与重连不能仅凭握手成功认定 idle，应先为 unknown；提交失败、必要连接断开、无法归属的迟到回调及等待超时也进入 unknown/error，不能自动当成 idle，也不盲目重发。
- 连接代次与本地轮次有助于丢弃已知旧结果，但如果线上的 completed 没有请求 ID，仅增加 turn_id 不能识别所有“旧完成晚于新开始”情况。必须先测试 stop/覆盖回调顺序，或采用具有明确串行栅栏的播放路径。

## 来源与读取方式

核查官方 doc14、doc16、doc23、套件 doc398，以及第一方示例仓库中的常量头文件。网页读取超时时使用 curl 获取公开页面，因本地证书链问题对讯飞文档使用 `-k`；没有上传语音或凭据。未采用第三方重封装 SDK 的 `isSpeaking()` 来推导当前 Socket 固件能力。


## 2026-11-06：当前固件的启动自动恢复

本节补充当前实现，前文2026-10-27的“仅研究/尚未建模”为历史。用户要求正式部署不依赖Web点击确认。

### 厂家服务核查

核对RK已安装APK与本地归档SHA256完全相同：

| APK | 版本 | SHA256 |
| --- | --- | --- |
| ControlService | 1.29.fcacca0d | f188ca0bb5f2d9e818793fafa0664cf5b89b09b31ca602e61e943d9fef5c5ed3 |
| UARTService | 1.27.fcacca0d | 33a56905dcbc844bab11da4d7882fd7d712013db55bb043304c66a2225bb847d |
| AIUIService（六麦） | 1.3.0.fcacca0d | e178a53be0ea4ed33811cdafab02e805b5c39f963f3a0b646aeb8ec44f949fd0 |

REA Android provider缺少配套JADX MCP JAR，未能提供反编译结果；改用官方JADX v1.5.6命令行只读分析，不修改或重签厂家APK。整体反编译存在部分失败方法，以下仅依据已取得的相关方法，不声称完整还原全部厂商实现。

- ControlStatus.toJson输出录音保存/倒计时、Demo启动、UART开关，没有播放器状态。
- 19199实际上由UARTService的UARTProcessor处理。status.query明确分支为wifi、mlicense、volume、speech_device。实机speech_device_status返回audio/video/mmsp/engine健康状态及版本，没有播放器busy/idle或任务ID。
- servicekit.tts.SpeechSynthesizer.isSpeaking虽然存在，但SynthesizerService最终调用com.iflytek.cloud.SpeechSynthesizer，属于MSC路径。当前Socket startCloudTTS调用AIUI CMD_TTS=27，不能把前者的false当作当前播放器空闲；未绑定或未初始化时该包装也可能直接返回false。
- AIUIAgentBinder.sendMessage对CMD_RESET=4调用destroyAIUI，再initAIUI。AIUIAgentImpl.destroy等待工作线程销毁TtsProcessor和native agent；TtsProcessor.destroy停止并丢弃旧PCM播放器。此路径会重新初始化语音/摄像采集，保留磁盘配置，不是只修改上位机状态。
- CMD_GET_STATE=1返回EVENT_STATE=3，READY=2、WORKING=3。这仍是交互引擎状态；只有在支持上述销毁语义的固件上，配合先复位、再顺序查询，才用于新会话初始化确认。

### C++恢复策略

配置tts.recovery支持manual与reset。缺省manual保留旧设备兼容性；示例配置和当前已核查设备使用reset。自动策略仅在启用LLM交互时生效，不影响独立CLI的一次性TTS探针。

1. 控制连接建立/重连后，取消旧模型、短句队列和待确认动作，清除图像/人脸缓存，保持播放unknown，暂停接收新的交互请求。
2. 发送CMD_RESET；收到当前连接、当前命令ACK后发送CMD_GET_STATE。ACK只推进命令顺序，不直接解除播放限制。
3. 查询命令ACK之后等待当前连接的READY/WORKING事件。未就绪时每250ms重新查询；收到状态后保留200ms事件排空期，若仍出现播放事件则重新恢复，不能靠200ms定时器单独认定静音。
4. 复位/查询整体限时10秒；超时按1秒间隔重试，每批最多3次，随后30秒再试。断线取消本代定时器并重新恢复。成功输出playback_recovered，playback=idle、requires_idle_confirmation=false。
5. 自动模式下禁止调用confirm_idle跳过恢复；Web仅显示恢复/就绪/失败状态。手动stop或播放语义异常也触发恢复；不重放旧回答或机器人任务。

这是一条“清理旧会话并建立新会话”的恢复策略，不是新增了任意时刻准确的isSpeaking查询。它依赖当前核查的厂家复位实现、单一上位机控制者和按顺序处理命令；EVENT_TTS/STATE仍没有可用的请求级关联标识，不能据此支持多客户端并发抢占。不同厂家固件应先验证销毁/初始化语义，不能直接套用。失效时保持未就绪，不自动声称旧播报已完成；物理扬声器静音精度与长期稳定性需另行验收。

原始探针、反编译和实机记录留在临时/忽略目录，不提交凭据或完整厂家反编译源码。官方事件与状态含义来源仍为本文上方第一方SDK常量及AIUI文档。


### 本次验证记录

- 原版Web重启检查稳定复现requires_idle_confirmation=true；新增启动回归在旧二进制失败。
- 当前RK启动约0.8秒恢复；播报BEGIN后重启上位机，约1.6秒恢复；UART进程终止造成真实控制断线，新epoch下约1.4秒恢复。所有场景均未发送confirm_idle。
- 新鲜图像恢复HTTP200，RK渲染器connected=true、state=idle，5秒采样150帧；Android媒体音量回读10/15。
- 21项CTest中的20项首次通过；完整对话项首次被旧生成目录的60秒时限终止，重新生成90秒时限后通过（约73秒）。另补测查询ACK缺失与迟到播放两个回归通过。完整63个对话用例随后通过（约75秒），相关协议/Web/配置回归同时通过。最终取消序号与阶段保护版本的9个新增恢复用例全部通过（约20秒），最终二进制实机启动自动就绪、新鲜JPEG恢复、Web和投屏服务均active。
- 板端ss的定向断线功能发生工具自身段错误，未采用该结果证明重连；实际重连依据是随后UART进程退出、连接epoch变化及新恢复回执。未修改防火墙、系统音量、厂商配置或安装包。
