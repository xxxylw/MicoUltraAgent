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
