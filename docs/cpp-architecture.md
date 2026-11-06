# C++ 架构设计

更新日期：2026-10-30。正式实现采用 C++，保留 Boost.Asio；`flexiv_amr_sdk` 作为软件架构参考。

## 技术选型

C++20、CMake、Boost.Asio、nlohmann/json、zlib、spdlog，依赖版本由构建配置固定。阶段一采用回调，不依赖协程，已在 GCC 11.4 下构建。

模型 HTTPS/SSE 当前使用 Boost.Beast、OpenSSL 与共享 Asio executor 异步实现，包含 TLS 校验、HTTP、增量事件解析、超时和取消；没有为模型调用创建阻塞工作线程。

参考：[Asio 文档](https://think-async.com/Asio/asio-1.38.2/doc/)、[Boost strand](https://www.boost.org/latest/doc/html/boost_asio/reference/io_context__strand.html)。

## 模块与线程

公开命名空间为 `flexiv::micoultra`，与 `flexiv::amr` 的公司/业务层级保持一致。头文件路径仍为 `micoultra/`，可执行文件为 `micoultra-agent`。模块提供小接口，隐藏协议细节；在确有替代实现的位置设置可替换接口，例如实机输入与日志回放。

第一版采用单进程、单 Agent。一份 `io_context` 由 IoContextRunner 的专用线程运行，主线程协调进程生命周期。会话状态在 I/O executor 上串行修改；RDK 由专用线程独占调用，阻塞 HTTP 和检索按需使用有界工作队列，结果通过 `post()` 返回 I/O 线程。

在 I/O 线程内可直接发起异步操作；来自其他线程的请求先投递，再操作 socket、定时器或状态。异步操作发起后应快速返回，不能在回调里执行阻塞收发、`future.get()` 或等待机器人执行。

以后若让多个线程运行同一 context，需要用 strand 串行化模块状态及异步操作发起。仅绑定 strand 不代表可以从任意线程并发调用同一个 socket。

### 第一版模块清单

下表是后续文档和代码生成的统一命名。模块按职责划分，不代表每项都要新建线程或单独进程，也不预先创建空类。

| 模块 | 职责 | 当前实现情况 |
| --- | --- | --- |
| Runtime（应用组装职责） | 接收已解析的 Options，创建与连接模块，管理启动、关闭和生命周期 | 已实现于 src/runtime.cpp 的 run(options)，由 src/main.cpp 调用；没有 Runtime 类 |
| IoContextRunner | 拥有一份 io_context 和专用 I/O 线程，管理工作守卫、join 与异常传递 | 已实现 |
| AiuiClient | 连接讯飞板，收发 ASR/TTS 与人脸数据，向业务输出类型化事件 | 已实现，实机验收见阶段二记录 |
| ModelClient | 模型 HTTP/SSE、流式文本，支持超时与取消 | 已实现 HTTPS/OpenAI 兼容流式文本与完整工具调用分片合并 |
| AgentRuntime | 统一交互流程：上下文、工具调度、动作确认、短句队列、目标选择和表情决策 | 已实现唤醒、轮次、历史、取消、短句队列与播放状态；只读工具循环已实现；正式目标选择/RK 待实现 |
| KnowledgeBase | 管理本地资料、索引与检索，返回片段和来源 | 已实现启动预载 Markdown、独立有界工作线程与 search_knowledge |
| RobotExecutor | RDK 程序与 AMR 站点导航的互斥执行、停止、监控与真实状态 | 已实现模拟路径及原生 Adapter；头部动作仍待后续 |
| DisplayClient | 向 RK 显示程序发送语义状态、处理重连快照和显示健康 | 已实现独立WebSocket快照、心跳、回执和有界会话；真实语音同步与长期待验 |

RK Android 端另有 ExpressionRenderer，使用独立APK内的WebView加载本地JS/SVG。轮廓位于三维椭球曲面，经四元数旋转和透视投影生成眼睛与嘴部；按用户要求参考 Bible Strong Avatar Lab 的方法和角色/预设/动画分层，几何及代码独立实现。AgentRuntime计算六状态，DisplayClient通过专用WebSocket交付全量快照；渲染器替换不改变网络语义。它与上位机分开部署，不决定任务是否执行或完成；接口与生命周期见[显示接口](display-interface.md)。

### 当前入口与组装关系

`runtime.cpp` 正在参与构建和运行：[CMakeLists.txt](../CMakeLists.txt) 将它编入 micoultra_core，[runtime.hpp](../include/micoultra/runtime.hpp) 声明自由函数 `flexiv::micoultra::run(const Options&)`，[main.cpp](../src/main.cpp) 在正常启动时调用该函数。`Runtime` 是本文对应用组装职责的称呼，不是一个已定义的 C++ 类，也不同于业务类 `AgentRuntime`。

```text
src/main.cpp
├── parse_options(args)：读取文件、合并命令行、校验配置
├── --help / --check-config：输出后直接退出
└── run(options)                       src/runtime.cpp
    ├── 运行日志、信号与定时退出、事件循环延迟观测
    ├── IoContextRunner                I/O 线程和 work guard
    ├── AiuiEventDispatcher            类型化事件分发
    ├── AiuiEventLogger                板端事件日志订阅
    ├── StdioBridge（--web-stdio）      本地 Web IPC 与命令入口
    ├── AiuiClient（非 --offline）     语音与视觉连接
    ├── ModelClient（创建 AiuiClient 时）
    └── AgentRuntime（创建 AiuiClient 时）
        ├── ConversationContext        prompt、事实、短期历史
        ├── 对话轮次、唤醒、取消、超时与工具循环
        └── 有界短句队列和播放状态
```

`web/server.py` 启动 `micoultra-agent --web-stdio` 子进程，因此 Web 与直接运行 CLI 使用同一条 `main → run(options)` 路径，没有另一套 C++ Runtime。`--offline` 仍调用 run，保留线程、信号和退出管理，但不创建 AiuiClient、ModelClient 或 AgentRuntime；`--help` 与 `--check-config` 才会跳过 run。

RobotExecutor 现由 runtime.cpp 按 robot.mode 创建并注入 AgentRuntime；KnowledgeBase、DisplayClient 和 RK ExpressionRenderer 仍为后续模块。动作确认、正式交互目标选择和表情决策是 AgentRuntime 的后续职责，不能将规划中的依赖关系视为已实现。

### 模块之间如何调用

当前由 runtime.cpp 的 run 创建依赖，将 AiuiClient 和 ModelClient 注入 AgentRuntime；通过 dispatcher 订阅 ASR、连接、播放器、TTS 和人脸元数据事件，再 post 到 I/O executor 交给 AgentRuntime。人脸与图像已供日志和 Web 使用，尚未交由 AgentRuntime 做正式目标选择。

AgentRuntime 负责对话、只读工具查询和播报，run 负责组装、启动和关闭；两者不合并业务职责。后续接入 KnowledgeBase、RobotExecutor 和 DisplayClient 时，仍由 run 创建并注入依赖，由 AgentRuntime 管理业务流程。事实回答来自 LLM；按用户指定，首次工具查询前由程序播报一次“我看看。”，不从表情映射或动作状态生成其他固定话术。

#### 类型化事件分发（2026-10-27）

已实现 `AiuiEventDispatcher`，作为 Runtime 的内部组装基础设施，不新增顶层业务控制模块。AiuiClient 仍只接收一个 EventHandler，Runtime 将其连接到 `dispatcher.Dispatch(event)`；消费者通过 `Subscribe<T>(handler)` 订阅具体事件类型，每个类型可以注册多个消费者。

内部 `AiuiEventLogger` 注册日志订阅，负责板端事件的 JSON 字段与人脸 200ms、图像 1s 限流；人脸出现/消失立即记录。日志限流只结束当前日志回调，不阻止后续业务订阅者。通用日志时间戳和运行生命周期日志仍由 Runtime 的日志 sink 处理。

约束：

- 启动前完成注册，首次 Dispatch 后订阅列表冻结；无动态退订机制。
- 只在现有 I/O 线程同步分发，同类型按注册顺序调用。事件以 const 引用借用，不复制图像；回调不能保留引用或阻塞，异步工作自行取得所需数据。
- 禁止嵌套 Dispatch；会同步产生事件的命令通过 post 投递。首次握手的一次性 CLI 命令已采用此方式，并在执行前复核连接代次、就绪和关闭状态，重连不重放。
- 某个订阅者抛异常时，当前事件的其余订阅者仍获通知，之后重新抛出首个异常。协议解析与事件交付分开捕获；业务异常不记作 payload_error 或 invalid_frame，而是传至 IoContextRunner 的失败路径。这里不自动恢复失败业务或重试动作。

当前 run 为 AgentRuntime 注册的是 AsrResult、ConnectionEvent、PlaybackEvent、TtsEvent 和 FaceFrame；VAD 仍用于日志/Web 诊断，没有订阅到 AgentRuntime。后续人脸目标选择和表情决策仍归 AgentRuntime，执行与限速限位归 RobotExecutor。播报队列保持 AgentRuntime 内部职责。

AgentRuntime 当前用成员字段维护对话、工具步数和播放状态，并拥有有界短句容器。RuntimeState、PendingAction 与 ResolveExpression(state) 是后续接入动作确认、任务和表情时可采用的组织方式，目前没有定义这些类型或函数。它不解析协议帧、不直接访问 socket、不实现 RDK 驱动，也不渲染动画。

ResolveExpression 对外仅输出 idle、listening、thinking、speaking、working、error，默认优先级为 error > working > speaking > thinking > listening > idle。内部确认、暂停、完成或状态未知等事实保留，不增加表情枚举；后台说话人跟随不自动占用 working。具体映射见表情方案。

AiuiClient 内部已有 Channel、FrameDecoder/EncodeFrame、AsrAssembler 等可测试辅助实现；它们不是额外顶层模块，不各建线程。RobotExecutor 内部管理头部驱动、跟随控制、点头/摇头仲裁及 RDK 适配。目标选择归 AgentRuntime，限速限位和真实电机访问归 RobotExecutor。

当前不为动作确认、短句队列或表情决策分别建立独立控制类。相关校验、取消和去重要求继续保留；仅当实现出现多个复杂策略或并发执行需求时再提取模块。

连接使用 connection_epoch，会话使用 session_id，用户轮次使用 turn_id；模型请求、工具调用和执行任务分别有 ID。丢弃旧连接、旧轮次的异步结果。机械任务独立于对话轮次，新问题不能自动重启机器人动作。

## I/O 性能判断

当前主要传输识别文字、模型输出和控制命令，预计一份 context、一个 I/O 线程足够。Agent 状态复杂不等于单次回调耗时长：校验并投递动作后立即返回，机器人运动期间不占用事件循环。

回调允许处理小消息解析、ASR 合并、ACK、状态和短句缓冲；限制帧大小、解压后大小、单次处理量与队列容量。磁盘、检索和阻塞 SDK 放到工作线程。当前日志为同步输出，持续事件接入后监测其阻塞，必要时改为有界异步日志。

阶段二已增加读取回调耗时、写队列/待确认请求峰值和事件循环调度延迟指标。只有观察到持续积压，才考虑更多 I/O 线程及 strand；优先解决长回调，避免用增加线程掩盖阻塞工作。语音端点等待、云端识别、模型首 token 和 TTS 应分别测量。

## AMR SDK 参考方式

参考目录为 `workspace/flexiv_amr_sdk`，不把它的源码作为本项目构建依赖。

| 源码 | 本项目采用方式 |
| --- | --- |
| [SeerIoContextRunner](../../flexiv_amr_sdk/src/vendor/seer/network/seer_io_context_runner.h) | 管理 context、work guard、线程及异常传递 |
| [SeerNetworkClient](../../flexiv_amr_sdk/src/vendor/seer/network/seer_network_client.h) | 分离网络生命周期与业务逻辑，共享 runner |
| [SeerTcpRequestChannel](../../flexiv_amr_sdk/src/vendor/seer/network/seer_tcp_request_channel.h) | 借鉴通道与超时分层；AIUI 采用持续读、ACK 跟踪和有序写队列 |
| [SeerFrameCodec](../../flexiv_amr_sdk/src/vendor/seer/network/seer_frame_codec.h) | 编解码不依赖 I/O，便于离线测试 |
| [命令构造](../../flexiv_amr_sdk/src/vendor/seer/seer_command.h)与[解析](../../flexiv_amr_sdk/src/vendor/seer/seer_parser.h) | 命令、事件解析、ASR 合并分别实现 |
| [公开客户端](../../flexiv_amr_sdk/include/flexiv/amr/vendor/seer/seer_amr.h) | 长生命周期客户端通过 PImpl 隐藏实现，值类型保持简单 |
| [依赖脚本](../../flexiv_amr_sdk/thirdparty/scripts/install_asio.sh) | 仅参考封装方式，保持 Boost.Asio 与独立构建 |

SDK 同步 Request 内部通过异步操作和 future 完成；AIUI 会主动推送 ASR/VAD/TTS，因此不能照搬“一问一答”的接收流程。

正常关闭顺序：停止接收新任务，在 executor 上取消定时器/关闭 socket，处理取消回调并结束待完成请求，释放工作守卫，线程自然结束，再由拥有者 join。关闭幂等；回调只请求关闭，不 join 自身。捕获对象必须存活到回调结束，立即 `io.stop()` 仅作异常兜底，不能据此宣称清理回调已运行。

## Agent 与动作规则

事实回答、确认问题与状态解释由 LLM 生成；用户指定的工具查询提示“我看看。”由程序在首次调用前播报一次；程序管理真实事实、工具权限和执行流程。参考需求中的固定话术不作为模板播报。AgentRuntime 立即计算并通过 DisplayClient 更新表情，无需等待 LLM，也不要求每次变化都主动讲话。详细职责与 RK 显示设计见[状态与屏幕表情](expression-presentation.md)。

1. 最终 ASR 进入 AgentRuntime，明确停止/取消意图优先走确定路径；有歧义时澄清。
2. 模型接收背景 prompt、有界历史、相关资料及允许工具描述。
3. 流式文字进入短句缓冲；工具参数完整且校验通过后才能调用，不能执行半截 JSON。
4. 只读查询可直接运行，机械动作由 AgentRuntime 校验并提交给 RobotExecutor；plan 必须先创建待确认任务。
5. 确认绑定会话、任务、真实 plan、参数及有效期；上位机生成或核对确认话术，不相信模型自行填写 confirmed=true。
6. 明确确认后复核机器人条件，以原子状态转移消费一次任务。
7. 实际结果作为工具反馈或确定话术返回；指令开始不等于完成，busy=false 仍需结合故障与取消判断。

超时、取消、断连、会话重置或目标改变使待确认任务失效。plan 候选来自实际清单与项目白名单的交集，别名冲突时澄清。知识文档是资料，不是控制指令。

限制工具步数、单工具时长、整轮时长、上下文和队列。网络失败后不盲目重放机械指令；结果不明标记 unknown/reconciling 并查询事实，进程重启不自动恢复旧动作。

动作状态包括 pending_confirmation、executing、succeeded、failed、cancelled、expired、unknown，与对话状态独立。高优先级停止不能抢占已阻塞的 SDK 调用，必须测量停止路径，必要时采用厂商支持的控制方式或进程隔离。实体急停独立于应用。

文档版本的 RDK 提供 plan_list()、ExecutePlan(name, ...)、plan_info()、busy() 和 StopPlan()，plan 需要 NRT_PLAN_EXECUTION 模式。使能、状态和错误处理按安装版本适配，见 [RDK 文档](https://www.flexiv.cn/software/rdk/api/v2.1/classflexiv_1_1rdk_1_1_robot.html)。

## 回声消除与打断

上位机收发文字，板端负责音频。优先验证板端 AEC 和实际播放参考信号，不默认在电脑新增 WebRTC AEC。

接线依赖板型：[RK3588S 手册](https://aiui-doc.xf-yun.com/project-1/doc-817/)要求回采以支持播报时打断；[另一 RK3588 手册](https://aiui-doc.xf-yun.com/project-1/doc-362/)区分内部与外部回采。确认板子、六麦声卡、功放与接线后再改 channel_filter，连接功放信号前核对电平。

AEC 不等于消除电机噪声，麦克风位置、振动、增益和隔音需另测。半双工可作为调试降级，但不代表全双工通过。

有效插话后切换轮次，停止 TTS、清理旧队列、取消或屏蔽旧模型输出，再处理新句子。VAD 本身不是有效用户插话的充分依据，合成结束也不等于声学播放结束。

## ROS 取舍

核心不依赖 ROS，仅在整机系统需要时增加 ROS 2 adapter。ROS 不直接缩短端点判断、云端识别、模型或合成延迟。

adapter 可用 topic 发布 ASR/对话/状态，service 提供短查询，action 表达长任务。人类确认、防重复执行仍由核心负责；action 受理不代表确认或机械完成。明确 ROS executor 与 Asio 的对象及线程归属。

## 流式与延迟

### 能力区别

- ASR 已实测增量返回。Partial 可展示或预做只读检索，Final 提交正式请求；第一版不为每个片段调用模型。未来推测生成需隔离，并与最终文本核对后才能发布或调用工具。
- LLM 采用流式输出，首个完整短句不必等到全文结束。
- 音频流式输出是整段文字提交后逐步返回音频，当前板端缓冲尚未测量。
- 文字流式输入是同一次合成持续追加文字，现有 19199 start 测试没有证明支持；不逐 token start，也不假设多次 start 自动排队。

[流式合成](https://aiui-doc.xf-yun.com/project-1/doc-800/)与[合成接口](https://aiui-doc.xf-yun.com/project-1/doc-788/)描述特定发音人的分帧能力；[SDK 说明](https://aiui-doc.xf-yun.com/project-1/doc-407/)指出通用大模型链路不支持流式文本合成。云端能力不能直接推导当前 socket/固件支持。

### 实施路径

先保留板端 ASR/TTS；模型首个有意义短句就绪后提交合成，同时继续生成后文。分句综合标点、语义、最小长度、最大等待和最大长度，保护数字、英文及 plan 名称，阈值按实测调节。

开启分句队列前验证重复 start、可靠播放结束、stop 清理积压音频及句间截断/停顿。未经证明不能按合成结束调度下一句，也不并发提交多句。

若板端有追加接口则扩展 AiuiClient，否则评估 Android 播放适配或上位机流式 TTS 配合明确的 PCM 输出路径。9080 是板端音频输出，不是播放输入；改变播放链路后重验 AEC。

### 时间指标

主指标为用户实际说完到有效回答开始出声，区分冷启动和热会话。使用 steady_clock 记录：

1. 首个 ASR Partial、收到 VAD 结束、ASR Final。
2. 检索起止、模型请求、首 token、首个可播短句。
3. TTS 提交、ACK、合成起止与真实声学起播。

VAD 事件到达不是物理说话结束，ACK/合成开始不是起播；没有播放事件或同步录音时，只报告可观察的中间指标。先收集 p50/p95、失败和切句情况，再定延迟目标。

优先优化 TCP/HTTPS 复用、上下文、检索缓存、模型及推理预算、首句和支持的 TTS 流式，再调端点等待。声学验证后才调 VAD，速度优化不能切断指令或绕过确认。

## 重点验收

实机 C++ ASR/TTS、任意分包、坏校验、重复消息、断连、ASR 修正；打断后的过期模型输出、有界队列/工具循环、重复/过期/改目标确认、执行状态未知与独立急停。AEC 覆盖音量、距离和电机动作。

阶段二已实现 C++ 通信和 ASR 合并，测试与未验项见[阶段二记录](stage2-validation.md)。后续先完成播放语义、声学和目标关联核查，再接模型会话，最后接真实动作。

## 阶段三本地网页桥接（2026-10-27）

内部 StdioBridge 在显式 --web-stdio 模式下订阅 dispatcher，不增加独立板端客户端或顶层业务控制模块。事件字段沿用内部序列化逻辑，网页的人脸事件不受 CLI 日志限流影响；JPEG 以本地有界管道传到 Python，慢客户端只影响网页，不阻塞 I/O 线程。Python web/server.py 管理唯一 C++ 子进程、最新帧、有限历史和 HTTP/SSE；没有直接访问板端协议。

命令只开放手动 speak/stop，经异步管道回到现有 I/O executor 执行，不重放断连命令。屏幕表情、目标选择、模型及播报队列仍按既定阶段推进，不由联调网页决定。网页是开发工具，与 RK Android ExpressionRenderer 分开。

## 播放器反馈研究补充（2026-10-27）

当前 socket 已返回 EVENT_TTS=15，官方常量与实机证实 BEGIN=1、COMPLETED=5 的正常播放路径。代码目前把它记成通用 Diagnostic，尚未维护播放器状态。stop 的本轮实测只有 ACK、4 秒内无完成，不能把停止或合成结束当作自然播放完成。后续 AgentRuntime 内的队列单飞调度可消费专门播放事件，初始化/重连为 unknown，并明确无请求 ID 回调的归属限制。证据见 [播放器反馈核查](aiui-playback-research.md)。

## 2026-10-28：阶段四最小实现

ModelClient 内部单个 Request 拥有 resolver、TLS stream、HTTP parser、SSE 缓冲及绝对截止时间。所有回调在共享 executor 上运行；Cancel 关闭底层 socket 并抑制旧请求回调，无阻塞模型线程。HTTP 使用 Beast，TLS 使用 OpenSSL，验证信任链和主机名，不跟随重定向，不回显错误响应体或 Authorization。当前 provider=bailian/openai_compatible 共用 OpenAI 兼容协议；以后非兼容协议在 ModelClient 内适配，不扩散到 AgentRuntime。

Runtime 订阅 ASR/连接/播放器/TTS 后 post 交给 AgentRuntime，避免在 dispatcher 回调内同步 Speak 导致嵌套派发。AgentRuntime 的模型文字、状态和完成结果经 Diagnostic 复用原日志/IPC 通路，Python 仅保留快照并展示。停止先取消 AgentRuntime，再停止板端与 bridge，最后排空 I/O 回调。

用户指定只用 Final 中的唤醒短语打断，VAD 和 Partial 不触发取消。短句队列和 wake timer 留在 AgentRuntime，不额外增加控制类。初始化、stop 和无法归属的播放状态保留 unknown，人工确认入口仅为联调降级，详见[阶段四记录](stage4-validation.md)。

### 对话上下文辅助类

ConversationContext 归 AgentRuntime 所有，负责稳定 prompt、本轮可信时间/设备事实、有界完整轮次历史和知识片段组装，不新增线程或顶层控制模块。AgentRuntime 保留取消、播放和对话流程；KnowledgeBase 后续独立检索后提供片段。详见[上下文设计](context-and-tools-design.md)。

## 2026-10-29：只读工具的实际归属

工具循环保留在 AgentRuntime，没有新增 ToolManager 或独立 Runtime 类：

| 文件 | 当前职责 |
| --- | --- |
| src/runtime.cpp | 创建依赖、事件订阅与 post、Web 命令接线、启动及关闭 |
| src/agent_runtime.cpp | 同一 turn_id 内的模型续轮、串行工具执行与回填、预算/取消、最终回答播报 |
| src/model_client.cpp | HTTPS/SSE、tool_calls 分片合并与完整性检查，不执行工具 |
| src/tools.cpp | ToolSpec 注册：名称、说明、参数 schema、校验和只读处理函数 |
| src/conversation_context.cpp | 统一组装初次与续轮消息，每步刷新可信事实 |
| web/server.py、web/app.js | 有界记录并展示步骤/工具结果，不决定工具或对话流程 |

首批工具为连接状态、播放状态和当前时间。查询阶段不播报，结束查询后发起禁用工具的流式回答；唤醒招呼保留直接流式路径。配置、预算、消息上限和验证边界见 [上下文与工具设计](context-and-tools-design.md#2026-10-29首版只读工具实现) 与 [阶段四验证记录](stage4-validation.md)。

本次仅核对源码入口、构建清单和模块归属并修正文档；不修改运行代码，不新增实机验收结论。

## 2026-10-29：可观测状态工具补充

在原有连接、播放和时间查询上，新增 get_face_observation、get_agent_status、get_connection_statistics，默认启用共六项。run 新增 FaceFrame 订阅，经 post 将元数据交给 AgentRuntime；AgentRuntime 只保留当前视觉连接的最新帧，视频换代或断开时清除，不做身份识别、说话人锁定或头部动作。

FaceSnapshot 在工具实现中统一检查代次与 500ms 新鲜度；无数据/旧数据的数量为 null，新鲜空帧的数量才为 0。详情最多 8 张，总数和 truncated 明确给出。Agent 状态来自现有成员字段，通信计数调用 AiuiClient::Statistics；均不新增硬件查询或阻塞 I/O。扩展快照仅供工具执行，不逐次放入公共 system 消息；get_current_time 明确选取时间字段，避免带出其他状态。

## 2026-10-29：自然工具循环与输出拦截

修复此前将一次无调用回答丢弃后再请求最终回答的路径。启用工具时按完整步骤缓存正文：原生 tool_calls 交给 RunTools，首次调用排队一次用户指定的“我看看。”；没有调用的 stop 回答直接发布，不再生成另一份答案。最终正文在模型步骤完成后才进入网页和短句队列，提示与结果串行播放。

工具调用批次默认且最多两轮（tools.max_rounds_per_turn=1–2），与单次调用数量预算分别计数。上限后保留 schema、设置 tool_choice=none 生成结果说明；一轮最多两次工具批次加一次结果请求，另仅允许一次格式纠正请求，整轮截止时间不续期。文本工具标签、XML/JSON/代码在发布前拦截，不从正文构造执行调用；允许一次明确协议纠正，重复异常安全结束。agent.notice 在 Web 独立显示，提示不作为事实回答或长期历史保存。

## 2026-10-29：提问快照的多模态输入

新增可选 vision 配置和 Web set_vision 开关，默认不发送图片。AgentRuntime 持有最新的有界 JPEG 副本；Runtime 的 ImageFrame 回调只更新缓存、不产生嵌套分发，因此可在现有 I/O executor 上同步调用，避免把每帧大字节数组复制进 post 队列。ASR Final 入口冻结 shared_ptr，再按原方式 post 对话处理，StartModel 只在有效问题中校验连接代次/帧龄并编码。

ConversationContext::Begin 接受可选 JPEG data URL，将当前 user.content 组装为 text/image_url 数组；pending 历史仍是原问题字符串，Continue 沿用固定图像，Finish/取消释放本轮图像消息。HTTP 适配无需另建上传通路。图片只在当前问题上下文存在，不进入历史/诊断；vision.snapshot 提供附图元数据。关闭开关对后续问题生效，不撤回已提交的当前问题。完整边界见 vision-input.md。

## 2026-10-29：回答后连续追问

AgentRuntime::Pump 在回答已生成、短句队列为空且最后一次播放完成后提交历史，并统一调用 WaitForQuestion；普通回答与唤醒招呼均进入 listening。等待窗口复用 agent.wake_timeout_ms，每次播报完成重新计时，StartModel 时取消；不引入新的会话控制模块。对话连续追问与单问题内最多两轮工具调用分别管理。播放 unknown 会清除 waiting_ 并取消等待定时器，防止异常后继续接受追问或迟到定时器覆盖 error。Web 在 answer_completed 的 listening 状态保留完成回答快照。

## 2026-10-29：改为图片工具按需提供

替换此前自动附图入口：ConversationContext::Begin 只接受文字/参考资料，不再接受 image_data_url；首个模型请求始终无图片。AgentRuntime 在提问时只保存本地快照与可用性，AvailableTools 根据本轮视觉权限过滤 get_camera_image。注册表的通用 execute handler 经参数校验后调用注入的 camera_image 能力，AgentRuntime 编码本轮图片，以 ToolResult.content 为对应 tool_call_id 返回含 text/image_url 的数组。日志只使用元数据结果，不使用该多模态内容。

同一问题最多添加一个图像块；重复调用返回 already_provided，后续请求仍持有第一次图像结果。Context 的工具文本仍限 64KiB，另单独计数并限制一个图像 Data URI；Finish/Cancel 清理当前交换，历史只有文字。视觉权限只影响后续问题，普通问题不再因开启权限就上传图片。公共 prompt v5 要求聚焦当前请求，仅在确需视觉时调用图片工具，禁止在无关回答补充画面描述。最新操作见 vision-input.md。

### 2026-10-29：移除 Web 摄像头权限开关

移除 AgentRuntime::SetVision、可变运行时权限和 set_vision Web 命令。vision.enabled 启动配置默认 true；结合视频通道及 tools.enabled 决定图片工具是否可用。Web 只显示 vision.snapshot 状态。首请求纯文本、工具调用后才附图及单题快照边界保持不变。CLI 图片交付仍由 --images/video.receive_images 控制，允许纯语音启动。


### 2026-10-30：RDK / AMR 互斥执行

按用户最新范围，RobotExecutor 首版只执行 RDK 已有程序和 AMR 站点导航；不要求导航前机械臂回零，不检查机械臂姿态。两侧运动任务共享唯一许可，准备/执行/停止期间持有；实际速度、任务 busy、连接代次与采样年龄均参与复核。

RobotExecutor 由运行入口创建并注入 AgentRuntime，内部 MotionAdapter 为 SDK 与模拟设备的替换接口；SDK 对象由独立工作线程独占。AgentRuntime 负责目标确认、有效期和会话约束；工具 handler 通过注入的 request_motion 能力提交强类型动作请求，不能直接跳过确认启动设备。查询与工具结果始终标记 simulated/native，不把模拟执行解释为实机动作。

详细步骤、构建、验收及 SDK 限制见 [执行层实施与验收](robot-executor-implementation.md)。


### 2026-10-30：固定 vendor 依赖

所有第三方库从 vendor/ 的头文件与预编译包取得；根 CMake 不再搜索系统开发包或相邻 SDK 源码。RobotExecutor 的 SDK 接口与线程职责不变，RDK/AMR 的库版本与来源见 vendor/manifest.json。SDK 实现源码不随本项目分发，CMake imported target 保留必要传递依赖，运行库通过相对路径加载。


### 2026-10-30：通用工具执行接口

ToolSpec 仅保留名称、描述、参数 schema、validate、execute 和 available；不再包含 returns_image、ends_conversation、robot_action。新增工具通过注册 handler 接入统一的参数校验、预算、结果记录和模型续轮，AgentRuntime 不按工具名称或动作字符串分派。

ToolContext 注入本轮快照、查询提示、图片、结束对话和机器人操作能力；确认状态、播报状态仍由 AgentRuntime 持有。普通新工具直接组合已有能力；需要新的宿主能力时扩展能力接口，不给 ToolSpec 增加业务标记。模型动作申请只生成待确认项，RobotExecutor 仍在宿主收到有效确认后执行。

execute 接受完成回调，必须快速返回；异步 handler 的能力调用及完成均在所属 I/O executor 上执行。批次逐个续接，完成结果通过 post 回到 I/O 循环；每轮生命周期凭据阻止取消后的迟到结果，完成回调最多交付一次。原有整轮超时仍覆盖等待期间。ToolResult.result 为日志安全的 JSON，content 为仅送模型的可选内容；图片不进入诊断日志。


### 2026-11-02：KnowledgeBase 接入

runtime.cpp 根据 knowledge.directory 创建独立 KnowledgeBase 并注入 AgentRuntime。ToolContext 暴露 search_knowledge 能力；工具 handler 只校验查询并发起检索。Markdown 在启动阶段加载到不可变索引，查询在模块内部单工作线程上执行，通过 post 回共享 I/O executor，再检查轮次有效性。检索结果作为有来源的 tool 数据续接，不提升为 system 指令；不改动 ConversationContext 的历史边界。详见 knowledge-base.md。
