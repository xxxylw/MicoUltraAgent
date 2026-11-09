# 开发实施指南

本文是后续代码生成的实施顺序和进度记录。[C++ 架构设计](cpp-architecture.md)规定模块与并发约束，README 记录使用方式与硬件结果。

更新日期：2026-11-04。

## 最新基线（2026-11-04）

用户确认聆小糖切换和六麦 AIUIService 升级成功，现场 ASR 恢复。现有板端 SDK 6.8.0002.0042、MMSP mic6、6 路麦克风加 2 路回采，aiui_ver=3；上位机 TTS 音量20、语速60。Web真实语音/视觉已恢复，用户确认完整Web对话、六麦播放/AEC和打断恢复两项现场清单通过，robot.mode仍disabled。此前四麦升级失败的过程作为历史保留，不代表当前仍使用mic4或ASR完全不可用。完整升级、声音切换和原始数据证据见接口核查记录；下一步及未验收边界统一见 current-status.md。

## 当前起点

采用 C++20、CMake、Boost.Asio，核心不依赖 ROS。参考 `flexiv_amr_sdk` 的分层和线程管理，保留现有网络库；Python 仅作硬件探针。

Python 已验证 `10.42.0.50:19199` TCP/握手、增量及最终 ASR、外部文本 TTS 和扬声器出声。IP 使用动态租约，测试前检查或覆盖。设备 AIUI 版本为 `6.6.0001.0046`，采用多模态唤醒。

C++ 阶段一已完成；阶段二客户端代码已实现，离线验证通过，基础实机验收已通过，实际连接失效后的再次握手可继续补测。模型和只读工具现已接入，见阶段四追加记录；真实动作工具尚未实现。2026-10-27 用户实机确认连续 start 会覆盖旧播报、stop 能使声音停止；曾观察双讲时 ASR 混入设备播报内容；后续用户确认基础 AEC/播放中识别当前正常，量化和多条件验证仍待进行。可靠播放结束、文本追加及关闭默认回答后的能力待验证。

## 阶段状态

| 阶段 | 交付物 | 状态 |
| --- | --- | --- |
| 1 | 可构建、可配置的 C++ 运行框架 | 已完成，构建与离线测试通过 |
| 2 | 常驻 AIUI 通信、ASR 合并、人脸元数据接入 | 已完成，离线与基础实机验收通过 |
| 3 | 延迟基线、播放语义、AEC 和说话人目标关联 | 进行中：六麦适配后ASR恢复，聆小糖已确认；新基线基础AEC/打断用户确认通过；多人关联、量化延迟和稳定性待验 |
| 4 | 流式 LLM、语音对话和六状态屏幕表情 | 进行中：C++ HTTPS/SSE、唤醒/取消/短句队列与 Web 已实现；真实百炼文本链路已验、只读工具循环已接入；基础对话/分句播报用户确认通过；协议严格边界及RK待验 |
| 5 | 本地知识检索 | 首版已完成：离线回归与Web知识检索问答通过，后续按语料需要扩展 |
| 6 | 工具确认、RDK/AMR 互锁执行、头部跟踪 | 进行中：RDK/AMR 首版与确认路径已实现，实机待验；头部待开始 |
| 7 | 整机语音/表情/跟踪联调、恢复与部署 | 待开始 |

按依赖推进，同次工作可连续完成多个阶段。满足当前验收再扩展；缺失信息影响实现或实机操作时提出具体问题。硬件不可用时继续离线实现，现场检查标记待验证。

## 代码生成流程

1. 读取阶段状态、源码、构建和现有改动，明确本次交付物。
2. 检查环境，复用已可用的依赖；新增依赖固定来源和版本。
3. 实现当前阶段的一条完整路径，在组合入口传入依赖；使用回放和模拟执行验证外部依赖，避免堆积空抽象。
4. 运行相关构建、离线及实机检查，编译通过不等于硬件通过。
5. 更新状态、运行说明和验证记录，向用户说明结果、证据及下一步。

业务放在可复用 C++ 库中，先提供 CLI。明确资源归属、取消、超时和队列容量；协议 ACK、合成、播放、机械执行分别建模。

模块统一采用架构文档中的 Runtime、IoContextRunner、AiuiClient、ModelClient、AgentRuntime、KnowledgeBase、RobotExecutor、DisplayClient。动作确认、短句队列与表情映射归 AgentRuntime 内部，知识库独立保留；AsrAssembler 是 AiuiClient 的内部辅助实现，不是新增顶层模块。RK 播放程序称为 ExpressionRenderer。

**语言约定：代码与代码注释使用简单英文，README、docs 和开发说明使用中文。** 头文件简述函数用途及必要的线程、生命周期或错误约束；.cpp 只注释关键步骤和不明显的约束，不重复函数说明。Python 探针和测试使用简短英文 docstring，配置字段与日志文本使用英文。

## 阶段一：C++ 运行框架

工作：

- 检查 Ubuntu、编译器、CMake、Boost、zlib、JSON 和日志依赖。
- 创建核心库和 CLI，支持板端地址/端口、超时、日志级别及命令行覆盖。
- 配置校验、结构化日志、优雅退出、steady_clock 耗时测量。
- 按实际需要建立 include/micoultra、src、apps、tests/fixtures、config 和 knowledge。
- 密钥使用环境变量或被忽略的本地配置，示例不带凭据，日志不暴露密钥与鉴权请求。

完成条件：全新构建目录 configure/build 成功，帮助、配置、非法输入及正常退出可运行；记录命令和版本。本阶段不宣称实现板端通信。

已交付 micoultra_core、micoultra-agent、严格 JSON 配置、命令行覆盖、JSON Lines 日志、信号/定时退出和 IoContextRunner。runner 拥有专用线程及 work guard；Runtime 在 I/O 线程取消操作、释放守卫，拥有者再 join。runner 单次启动、正常关闭排空回调，工作线程异常在 join 后返回，析构 stop 仅作兜底。

实测环境：Ubuntu 22.04.5 amd64、GCC 11.4.0、CMake 4.4.0、Boost 1.74.0（Ubuntu 1.74.0-14ubuntu3）、nlohmann/json 3.10.5、spdlog 1.9.2、fmt 8.1.1、系统 zlib 1.2.11。除 zlib 约束最低版本外，其余在 CMake 固定精确版本，本地包位于 .deps。命令见 [README](../README.md#构建与运行)。

## 阶段二：C++ 复现硬件链路

工作：

- 按架构中的 AMR 参考决定实现，沿用 IoContextRunner 的取消、排空与 join 生命周期。
- 实现 AiuiClient：TCP 长连接、帧编解码、校验、握手、ACK、重试、GZIP/JSON 和有界退避重连。
- 通信路径及时返回 ACK，不等待模型、磁盘和机器人；单一有序写队列，缓冲区存活至写完成。
- 限制帧缓冲、解压后大小、去重缓存和发送队列；报告坏数据，重连清理旧请求/识别状态，不重放播报或动作。
- AsrAssembler 按 connection_epoch、sid/stream_id、sn、apd、rpl/rg 合并，输出 Partial 和单次 Final，不直接拼接 filtered。
- 提供监听、单句播报和停止 CLI，记录类型化及必要原始事件；添加回调耗时和事件循环调度延迟指标。
- 说话人跟随的数据侧按[跟随方案](speaker-following.md)接入 9090 元数据，并核对与 19199 的目标关联；未验证关联前不驱动头部。
- 图像保留/交付可配置，默认关闭；人脸元数据独立接收。输出 faceIndex、人脸框、画面尺寸、像素及归一化中心偏差。即使关闭图像处理也要消费混合通道并 ACK，不宣称远端停止发送图像。

离线验收覆盖代表性的 TCP 分包/粘包、坏校验、GZIP、重复帧、ID 循环、识别替换、空终态、终态重发、不同会话和重连旧回调。记录实机样本来源，人造边界样本注明 synthetic。

人脸数据验收：C++ 可处理 9090 的四字节长度、及时 ACK 和图像/元数据混合帧，输出画面尺寸、人脸框、跟踪 ID、质量和接收时间。无头部驱动时仅打印，不发送运动；大图像不阻塞语音接收。

实机验收：C++ 握手成功，一句讲话只输出一次正确 Final，用户确认 TTS 出声，拔插恢复且不重复执行旧指令。保存事件与时间证据。

实际交付、命令、图像开关及测试结果见[阶段二运行与验证](stage2-validation.md)。C++ 不再只是运行框架；原阶段一行为可用 --offline 验证。

## 阶段三：播放与延迟基线

工作：

- 记录 ASR Partial/Final、VAD、TTS 提交/ACK/合成时间；声学起播通过播放事件或录音另测。
- 测试连续 start 是替换还是排队，播放中 stop，以及停止后积压音频是否清除。
- 核对板型、声卡、扬声器/功放、回采接线，修改配置先备份并保留恢复方式。
- 测试无人说话时播报、真实插话、不同距离/音量和电机噪声；电机未接则保留待验证。
- 核查如何抑制默认回复并保留 ASR/TTS；过滤事件不等于关闭云端 NLP，持久配置改变后复测。
- 同时观察 19199 与 9090，验证 faceId、faceIndex、唤醒和发声的关联；左右移动、离开、遮挡、多人及重连都要检查。只输出选定目标与期望方向，先核对坐标、镜像和过期策略，不驱动电机。

完成条件：形成能力表和延迟样本，区分观察事件与声学确认，选定已验证调度策略。没有可靠播放结束/追加能力时记录降级与厂商问题，不凭固定 sleep 宣称队列可靠，测量后再定延迟目标。

跟踪侧完成条件：有可回放的目标关联样本，方向变化符合现场观察，目标丢失/失效不继续产生新运动目标；未确定关联时保留待验证，不能把单人位置读取当作多人说话人锁定通过。

## 阶段四：流式 LLM 与对话

前置：确认服务商、模型和认证方式，无凭据时先实现回放测试。

工作：

- 实现 HTTPS、增量 SSE/服务商协议解析、超时和取消；网络块不等于完整模型事件。
- AgentRuntime 管理会话/轮次、有界历史与工具预算；Final 提交，Partial 初期用于观察。
- 在 AgentRuntime 内合并事实，表情只使用 idle、listening、thinking、speaking、working、error；DisplayClient 将快照发送给 RK ExpressionRenderer。Android WebView 加载本地三维曲面投影/SVG播放器绘制双眼微笑脸；主要参考 Bible Strong Avatar Lab 的角色、表情预设和动画序列分层，见[表情方案](expression-presentation.md)。
- 先用模拟状态验证六种动画、优先级和过渡，再接真实对话/播报事实；working 的真实任务接入在阶段六完成。阶段三核实播放事件后才能把 speaking 认定为真实起播。
- 所有语音回复由 LLM 生成，状态变化无需自动播报；不采用参考文档固定话术。确认任务与执行结果仍由程序校验。
- AgentRuntime 内维护有界短句队列，按阶段三已验证方式播报，不播半截数字、名称或工具 JSON。
- 有效插话时停止播报、清理旧短句、取消或忽略旧模型输出；对话打断与机械停止分别处理。
- 选择统一回答路径，避免讯飞与上位机回复竞争。

完成条件：真实讲话获得模型生成的播报；覆盖流式、服务失败、打断及延迟旧输出，现场确认不双重回答。未确认文本追加前，保留整句或已验证分句模式。

表情验收：六种状态都可切换，重复状态不重启动画，变化基本顺滑；error/working 不被普通对话覆盖，过期轮次不覆盖当前表情。断开显示连接不阻塞语音。此阶段可模拟任务，文档明确标记模拟验证。

## 阶段五：本地知识库

实现独立 KnowledgeBase，导入认可的 MICOUltra 与 Flexiv 资料，先用本地 Markdown 和可解释检索，返回来源及片段。AgentRuntime 调用检索并组织模型上下文；索引与资料读取不堆进 AgentRuntime。资料量和质量需要时再加向量检索。检索片段送云端模型仍会离开本机。

完成条件：固定问题集覆盖命中、缺失、冲突及无关资料；回答可追溯，缺失不编造。示例资料明确标识，不能当正式产品事实。

## 阶段六：工具与机器人动作

先在 AgentRuntime 内实现待确认任务及工具校验，配合不运动的记录型 RobotExecutor 验证，再接实际头部协议及安装的 RDK 版本；不新增独立确认控制模块。

工作：

- 工具 schema、白名单与参数范围明确，只分发完整校验后的调用。
- 头部限制角度/速度/次数；plan 候选为实际清单与语音白名单交集，口述别名必须无歧义。
- 头部增加已标定的说话人跟随控制及动作仲裁，先水平、后上下；实现目标保持、过期停止、限速限位，点头/摇头与跟随不能竞争写电机。
- 确认绑定会话、任务、目标、参数和有效期，原子单次消费。
- 专用线程串行 RDK，验证停止响应时间；执行不明进入 unknown/reconciling，查询事实。
- 将真实任务开始/暂停映射为 working，故障映射为 error；完成、停止和取消后重算当前六状态表情，不增加独立成功/暂停表情。内部精确任务状态继续保留。

离线验收：未确认、重复/过期确认、改目标/会话、并发、插话、断连与恢复都不能造成意外或重复启动，只读检索与运动分别处理。

实机验收：在用户指定且条件满足的演示 plan 上，一次确认一次执行，开始/结束/失败/停止反馈准确，实体急停独立。接线、配置或允许 plan 缺失则记录，不自行选择未知运动。

头部跟踪验收：明确摄像头是否随头转动、控制协议、反馈和机械限位后低速验证；先水平再上下。覆盖人移动、目标丢失、旧帧、驱动故障、跟随中点头/摇头、动作结束恢复。确认限速限位有效，头部不抖动、不积压历史目标，两个控制源不竞争写电机；普通自动跟随不因连续电机更新把 idle 强制改为 working。

## 阶段七：整机验证与部署

测冷/热延迟、p50/p95、失败率、断网恢复、长时间和资源占用。日志有界并明确保留策略，按数据优化端点等待、上下文/首 token、检索与合成缓冲。确有整机需求再加 ROS 2。

同步验证 RK 显示程序开机启动、外观配置版本、断线恢复快照、状态过期和长期帧率；后续细化基础脸或替换素材时，保持相同语义接口。

整机覆盖用户说话时头部跟踪、模型等待时 thinking、真实播报时 speaking、任务执行时 working 和异常时 error；检查电机噪声对 ASR 的影响。分别断开语音板、显示程序和头部驱动，验证 error、停止跟踪与恢复逻辑，重连只应用最新目标和状态。

完成条件：约定场景的可复现报告，配置、启停、重启与排查说明。部署 systemd 前明确目录、凭据和设备依赖，重启不重放待确认或历史执行命令。

## 开发验证记录

| 日期 | 工作 | 证据 | 下一步 |
| --- | --- | --- | --- |
| 2026-10-23 | Python 实机探针 | 握手、iat 终态、TTS error=0，用户确认出声 | C++ 框架 |
| 2026-10-23 | 阶段一 | 全新 configure/build，CLI 六组测试通过，生效配置已检查 | 通信与 ASR 合并 |
| 2026-10-23 | 架构参考 | 已读 AMR runner/client/channel/codec/parser/PImpl，采用分层与线程归属，保留 Boost.Asio | 阶段二 |
| 2026-10-23 | 提取 runner | 构建、CTest 2/2 通过，验证线程、取消排空、异常、单次启动和自 join 防护 | 阶段二 |
| 2026-10-23 | 命名空间 | 统一 flexiv::micoultra，构建、CTest 2/2 通过 | 后续模块沿用 |
| 2026-10-23 | 代码英文注释 | 头文件函数说明、cpp 关键步骤、工具 docstring 使用英文；构建及 CTest 2/2 通过 | 阶段二 |
| 2026-10-23 | 文档语言澄清 | README、docs、开发约定恢复中文，源码保持英文；仅改文档 | 阶段二 |
| 2026-10-23 | 表情呈现设计 | 已读飞书 revision 341 的相关正文和完整表情表；多维表格缺少读取权限。仅借鉴状态与表情，呈现决策归 AgentRuntime，RK 本地播放器负责渲染，全部语音由 LLM 生成 | 阶段四逐步实现，当前仅文档 |
| 2026-10-23 | 模块收敛 | 确定八项上位机模块与 RK ExpressionRenderer，独立保留 KnowledgeBase；确认、短句队列、表情和目标选择归 AgentRuntime，文档与图示统一 | 阶段二按统一命名实现 |
| 2026-10-23 | 表情首版范围 | 明确双眼微笑脸、RK Android Canvas 参数化自绘、基本顺滑过渡；已读 bloub README/架构/许可证，作为后续动画参考，尚未实现渲染或引入第三方代码 | 阶段四实现最小渲染路径 |
| 2026-10-23 | 六状态与开发阶段 | 表情收敛为 idle/listening/thinking/speaking/working/error；阶段二接人脸、三验证关联、四实现表情、六接真实跟踪及任务、七整机联调 | 阶段二开始实施 |
| 2026-10-23 | 阶段二实现 | AiuiClient、协议/ASR 合并、人脸几何、TTS、重连及图像交付开关完成；CTest 4/4 通过。C++ 实测握手、人脸、ASR 结果与 TTS 出声；用户确认识别一致且拔插后继续收数据。此次 TCP 未换代次，真正关闭后重连由模拟测试覆盖 | 阶段三：播放语义、声学与目标关联 |

后续追加实际命令、通过/失败和未验证项。所有验收条件满足才标记完成，仅离线通过时标记实机待验证。

### 2026-10-27 补充

按用户选择，在阶段二 ASR 合并中加入 500ms 识别结果空闲结束：新有效片段续期，超时输出 Final；板端先返回 ls:true 则立即结束，两者共用完成去重。日志区分 `text_idle_timeout` 与 `board_ls`。这是文字更新空闲，不宣称音频静默；真实网络停顿下的误截断和现场体验待验证。阶段三的声学、播放和说话人关联验收仍未完成，见阶段二记录的补充说明。

本次使用 GCC 12 独立构建目录 `build-gcc12`，CTest 4/4 通过；原 `build/` 程序未更新。离线验证完成，500ms 策略的实机验证待进行。

### 2026-10-27：事件消费者拆分

实现类型化 AiuiEventDispatcher 和内部 AiuiEventLogger，Runtime 事件入口仅转发 Dispatch；日志格式、200ms 人脸限流和 1s 图像限流独立于业务消费者。首次握手 CLI 命令采用 post，避免 Speak 同步提交事件导致嵌套分发。注册在首次分发后冻结；订阅者异常先完成当前事件的其他交付再传播，协议错误与业务失败分开处理。

阶段二基础设施重构，不代表阶段四 AgentRuntime、播报队列或头部跟随已实现。验证记录见阶段二文档；下一阶段仍按既定播放语义、声学和说话人关联验证推进。

本次最终验证：`cmake --build build-gcc12 --parallel 2` 成功，`ctest --test-dir build-gcc12 --output-on-failure` 为 6/6 通过（含两项本机回环测试）。新版程序为 `build-gcc12/micoultra-agent`，原 `build/` 程序未更新。

### 2026-10-27：阶段三网页联调入口

新增 web/ 面板和内部 StdioBridge，使用同一 AiuiClient 读取真实图像、人脸和 ASR，经本地管道提供 SSE/HTTP 页面；支持手动 TTS/stop 与现场标记。实机 Chrome 显示真实 1432×1228 图像，用户确认网页能显示识别结果并可播报。阶段三转为进行中；连续 start、播放中 stop、可靠播放起止、AEC/插话、默认回复关闭及多人关联仍待验证。详见 [阶段三验证记录](stage3-validation.md)。

### 2026-10-27：网页缓存与日志容量

服务端事件限制 512 条/2MiB、历史限制 100 条/1MiB（均为 JSON 载荷），JPEG 只保留最新帧。新增标准库后台日志队列，每类限制 128 条/1MiB，满时计数丢弃日志，不阻塞实时接收；stderr 由独立线程读取。日志采用固定文件名，每类当前文件及 3 个备份、每个最多 5MiB，两类约 40MiB，跨重启不再生成无限时间戳文件。旧时间戳日志保留。

web_storage 与 web_panel 测试通过，覆盖按字节/条数淘汰、文件轮转、慢磁盘队列上限、磁盘错误计数和完整网页数据/命令链路。实机面板重启应用后再确认连接与图像。

已重启本地面板应用本次策略：实机语音/视觉通道重新就绪，JPEG HTTP 200；storage 显示两类日志队列为空，丢弃和写入错误均为 0。

### 2026-10-27：播报输入快捷键

网页播报输入支持 Enter 发送并清空，Shift+Enter 换行，中文输入法组合期间不发送；未连接或空白输入不提交。浏览器拦截命令验证回车/清空、换行和输入法保护通过，无 JavaScript 异常；未发送实机测试语音。静态资源刷新即生效，无需重编译 C++ 或重启服务。

### 2026-10-27：阶段三播放语义与双讲观察

用户实机确认连续播报是覆盖行为，播放中 stop 可使声音消失；安静时无自声识别，但用户插话后播报内容会混入 ASR。记录为覆盖/停止的现场定性结论和双讲识别未通过，不将其推断成 AEC 完全未启用。下一步核对板型、输出与回采链路，构建可重复的双讲测试；当前未修改持久参数。阶段四不得把连续 start 当作自动排队。详见阶段三验证记录。

### 2026-10-27：语音暂时失效复核

先前控制连接断开后已自动重新握手；原客户端短句测试收到 ACK/合成反馈且用户确认出声。播放中/播完后的标记对照均有 VAD、无 ASR，未得到“仅播放中关闭识别”的证据。用户后续确认现场已恢复，认为与画面中缺少 faceID 有关，记为疑似人脸/多模态唤醒条件，未改语音逻辑或配置。详见阶段三验证记录。

### 2026-10-27：播放中识别确认与网页卡顿恢复

用户确认当前 AEC 和播放中 ASR 可用，按基础现场验收记录；剩余播放起止/延迟、stop 后残留、默认回复关闭、多人关联、断线与长时间稳定性继续推进。

网页后端检查 /api/state 约 25ms、JPEG 约 3ms，队列无积压；旧隔离页面出现调试请求超时。另以 web/test_stream_recovery.py 挂起一次 JPEG，复现旧帧永久停留且仍显示 LIVE，确定刷新链路缺少超时与异常恢复。现改为原生图片/SVG、约 1.8 秒图像超时、finally 重试、独立过期检查、事件心跳及后台暂停。该复现是已确认的卡顿路径，不据此将所有整页无响应都归因为同一原因；长时间现场稳定性仍需观察。

本次回归：web_storage/web_panel 通过；Chrome 真实画面、SVG 框坐标与过期清除、模拟 ASR/Enter/stop、移动布局通过，无 JavaScript 异常。同一个挂起 JPEG 复现由失败变为通过，恢复后 15 秒帧号增加 94，Object URL 峰值 2、结束 1，DOM 记录保持上限。已重启面板；用户需刷新静态页面加载新逻辑，不需重编译 C++。

### 2026-10-27：播放器状态研究

找到并核实原先未解析的 EVENT_TTS（eventType=15）播放器回调及官方数值。实机正常播报已收到 BEGIN=1/COMPLETED=5；播放中 stop 后收到 ACK，但随后 4 秒没有完成回调。已有基于事件跟踪播放状态的依据，当前程序仍仅通用日志，尚未交付 idle/playing 状态或短句队列。默认回答归属、停止/覆盖与迟到回调边界、连接 unknown 状态需随队列实现验证。详见 [播放器核查](aiui-playback-research.md)。

### 2026-10-28：阶段四 C++ / Web 首条开发路径

已新增 ModelClient 与 AgentRuntime，统一 agent/asr/llm 配置；文字空闲 Final 改为默认 700ms。用户决策：Final 中含“你好/Hi/Hello＋可配置名字”才唤醒或打断，整句不提取新问题，等待下一条 Final 提问；其他讲话不打断回答。HTTPS/SSE 接百炼 OpenAI 兼容接口，流式短句串行调用现有 Speak。取消作废旧轮次，不恢复旧回答。

播放器回调无可靠请求 ID，初始、断线和 stop 后 unknown；联调暂用实际静音后人工确认空闲，不宣称无缝打断恢复已完成。真实百炼需要 config/local.json 填 Base URL、模型和密钥后启用，当前不凭模拟服务宣称实机完成。RK 表情、多人检测及阶段三遗留项仍待验收。详细交付和测试见[阶段四验证记录](stage4-validation.md)。

### 2026-10-28：更新唤醒回复规则

按用户最新要求，“你好/Hi/Hello＋名字或别名”的 Final 不再只等待问题，而是携带系统 prompt 请求模型生成招呼；整句后半段仍不作为新问题。招呼播报结束后才开始等待提问。已修复 Agent 请求的 system 消息数组误插入问题，真实百炼完整 Agent 链路已验证收到招呼；物理播放与中断恢复继续单独验收。见[阶段四记录](stage4-validation.md)。

### 上下文与工具后续设计

[上下文与工具设计](context-and-tools-design.md)记录稳定 prompt、可信时间/设备快照、原生 Function Calling、有界执行循环及语音输出阶段隔离的建议。上下文部分已实现为 AgentRuntime 内的 ConversationContext，工具循环仍待实施。沿用 ModelClient/AgentRuntime，只增加工具值结构和函数，不增加一套运行框架。

### 2026-10-28：上下文首版落地

ConversationContext 已实现稳定 prompt、每请求日期/星期/时区与设备事实、有界完整历史和知识片段入口。构建及 CTest 12/12 通过，真实百炼经 C++ 链路正确回答当日日期与星期；Web 已重启。知识检索和工具调用仍待后续实现，详情见阶段四验证记录。

### 2026-10-29：只读工具框架

阶段四新增有界 Function Calling 循环与三个本地只读工具，未推进阶段六真实动作。支持流式工具参数合并、同一步多调用、多步续轮、全部结果回填、调用预算、整轮生成截止时间和取消隔离。查询过程进入 Web 时间线，最终回答采用独立无工具流式请求。配置、扩展入口和限制见 [上下文与工具设计](context-and-tools-design.md#2026-10-29首版只读工具实现)；本次构建与验证结果见阶段四记录。

### 2026-10-29：可观测状态查询

增加人脸观测、Agent 状态、通信统计三个只读工具，连同原有连接、播放和时间共六项默认启用。人脸采用当前连接代次和 500ms 新鲜度，区分无新数据与新鲜的零人脸，未接入真实动作或身份识别。验证范围与实际结果见阶段四记录，使用示例见 web/README。

### 2026-10-29：工具标记播报修复与两轮上限

按现场截图复现文本工具标记被播报，调整为原生调用才续轮、无调用即本次最终答案；正文发布前校验结构化标记。首次工具调用前只播报一次用户指定的“我看看。”；工具批次最多两轮，另保留单调用数量与整轮超时。详见阶段四本次验证记录。

### 2026-10-29：中文数字的 TTS 文本整理

现场回答含“看到 1 个人”，本机回放确认空格原样进入板端 TTS。仅在 AgentRuntime 提交播报时清理汉字/ASCII 数字之间的空格与 Tab，保留显示与历史原文；增加实际提交文字诊断。软件载荷回归和听感验收分别记录，详见阶段四记录。

### 2026-10-29：空格规则扩展，待用户自行构建

对照最近模型回答，数字之外还有“我是 Mico”一类汉字/英文间空格。SpeechText 扩展为清理每句话首尾及汉字两侧的 ASCII 空格/Tab，保留英文词间和分隔数字间空格；新增混合姓名、日期和时间的回归用例。按用户要求本次不编译、不运行 C++ 集成测试、不重启服务，源码与测试暂留工作区，待用户验证。步骤见 [修改 C++ 后怎样构建和验证](build-workflow.md)。

### 2026-10-29：提问附图开关

新增默认关闭的 vision 配置与 Web 运行时开关，按 ASR Final 接收时最近 JPEG 冻结问题图片；过期、断连或超限则省略，同一问题工具续轮不换图，历史不存图片。用户已选择由助手完成此次构建、测试和 Web 重启，因此此次会一起验证此前留给用户构建的 TTS 空格扩展。结果记录在阶段四文档，使用与协议依据见 vision-input.md。

### 2026-10-29：回答后继续等待下一问

定位原实现仅在 greeting_completed 后调用 WaitForQuestion，普通回答进入 idle，导致一问后必须再唤醒。修改为每次完整播放完成后进入 listening，复用配置等待窗口；工具两轮预算仍按单个问题重置。新增无唤醒追问、历史承接、超时休眠和播放 unknown 关闭等待的本机集成回归。验证结果见阶段四记录。

### 2026-10-29：普通问题不附图，视觉改为工具

用户反馈普通回答总附加图片理解，改为首请求纯文字和 get_camera_image 按需多模态工具结果；系统 prompt 限制只回答当前问题，不主动附加无关画面。原 vision 开关改为工具权限，工具关闭、未调用或参数错误时不上传；同题一次图片块、跨题不保留图片。构建、回归与重启结果见阶段四记录。

### 2026-10-29：移除 Web 摄像头权限开关

按用户要求移除 Web 摄像头权限复选框与 set_vision 接口，camera tool 默认可用。保留部署级 vision.enabled 配置；普通问题仍不自动上传图片。验证结果见阶段四记录。

### 2026-10-29：机器人第一视角提示词

系统提示词改为非夕 MICO Ultra 双臂轮式机器人第一视角，简短自然交流。保留按需视觉及事实边界，区分平台能力与当前语音工具能力。来源与验证见阶段四记录。

### 2026-10-29：配置系统提示词与米可唤醒别名

机器人第一视角提示词统一写入默认、示例和本机 agent.system_prompt，ConversationContext 继续追加工具与事实规则，避免重复硬编码人设。新增“米可”唤醒别名，沿用“你好/Hi/Hello＋名字”的唤醒方式。


### 2026-10-30：打断自动接续

唤醒打断本程序已提交的播报后，利用板端 start 覆盖行为自动提交新回复，取消正常打断的人工空闲确认；初始化/重连及异常保留 unknown。新 BEGIN 前忽略旧完成/进度事件。详细验证与无任务 ID 的回调归属限制见阶段四记录。阶段三/四仍进行中，AEC 已由用户确认通过。


### 2026-10-30：结束对话工具

新增 end_conversation，由模型判断告别语境并调用。AgentRuntime 在告别实际播完后回到等待唤醒，不再开放追问窗口；中断与失败清除待退出标记。详细验证见阶段四记录，阶段四仍进行中。


### 2026-10-30：Mico 本体第一视角语气

默认、示例与本机 agent.system_prompt 统一称呼为 Mico，产品名写作 Mico Ultra。明确以机器人本体第一视角使用“我”，语气友好、好奇、平和、略带俏皮，短句口语交流，避免客服套话、汇报口吻和反复询问需要什么帮助；沿用工具事实和未接动作不得假装执行的约束。


### 2026-10-30：RDK / AMR 首版

先写 [执行层实施与验收](robot-executor-implementation.md)，再实现 RobotExecutor、原生/模拟 Adapter、六个工具与单次确认。RDK 只执行程序，AMR 只导航站点；两侧互斥，不引入机械臂姿态检查。默认 robot.mode=disabled，未配置实机目标时不建立控制连接。构建与测试结果见该文档，阶段六转为进行中，不宣称头部或实机验收完成。


### 2026-10-30：文件组织整理

应用入口移至 src/main.cpp，私有头文件移至 internal/，所有测试脚本归入 tests/，测试 CMake 从根目录拆出。构建统一为 build/default、build/native 和 build/amr-sdk，旧产物归档到 build/legacy。业务行为、SDK 版本与本机配置不变；详细职责见 [文件组织](directory-layout.md)，当前命令见 [构建工作流](build-workflow.md)。历史记录中的旧路径保留作证据。


本次目录整理验证：普通版全套 CTest 14/14 通过，原生版 robot_executor/cli_contract/web_panel 3/3 通过；两个迁移后的浏览器回归均通过。Web 已以新原生路径启动，语音/视频就绪。源码业务行为和阶段验收状态沿用原记录，实机运动仍待现场验证。


### 2026-10-30：第三方依赖随项目分发

Boost、JSON、fmt、spdlog、OpenSSL、zlib、Asio、Eigen、RDK 与 AMR 统一固定到 vendor/。RDK/AMR 使用公开头文件与二进制包，移除相邻源码仓库和 .deps 的构建依赖。引导脚本改为离线完整性校验；CMake 使用随包 imported target 和相对运行库路径。具体包内容、编译及不含业务源码的 CLI 运行包见 [分发指南](distribution.md)。历史验证中的下载/源码构建方式保留作记录，不是当前构建入口。


本次 vendor 迁移验证：普通版 CTest 16/16、原生关键回归 5/5 通过；独立 /tmp 目录缺少旧缓存与相邻 SDK 时原生构建成功。CLI 运行包移动目录后在无 LD_LIBRARY_PATH 覆盖下正常运行，未包含业务源码或私密配置。版本/许可证/校验清单随 vendor 提交，机器人控制仍保持禁用。


### 2026-10-30：工具注册表去除业务标记

删除 ToolSpec 的 returns_image、ends_conversation、robot_action 和只读专用 read；改为通用 execute 完成回调与 available 能力过滤。工具 handler 通过 ToolContext 调用宿主能力，AgentRuntime 统一处理批次与结果，保留目标确认、告别播报及本轮图片状态的所有权。模型专用多模态内容和诊断 JSON 分开；取消轮次的迟到结果不续接对话，重复完成只交付一次。

验证：普通版增量构建及 CTest 16/16 通过（含完整离线对话回归）；原生版增量构建及 tools、robot_executor、cli_contract、runtime_distribution、web_panel 5/5 通过。新增自定义延后工具单测覆盖注册即可接入、重复完成、取消、无效参数、异常与能力不可用。构建日志没有第三方源码编译，vendor 内容未改动。Web 已加载新原生程序，state 与视频帧接口均 HTTP 200。机器人保持禁用，本次没有实机运动验证；阶段仍沿用阶段四，现场验收项保持待确认。


### 2026-10-30：可配置 TTS 音色、音量和语速

新增 tts.vcn、tts.volume、tts.speed 配置及严格类型/范围校验；AiuiClient::Speak 在每次 start 的 content.parameters 中传入所选参数，自动回复和手动播报共用。示例与本机配置设置聆小糖 x5_lingxiaotang_flow、音量 40、语速 60，修改配置后重启即可，不必重新编译；机器人仍禁用。

验证：原生版增量构建成功，CTest 16/16 通过。新增测试覆盖配置边界/非法输入和真实协议帧中的 parameters 内容；vendor 库没有重新编译。Web 已加载新程序，控制就绪、状态与视频帧 HTTP 200；短句实机合成开始/结束均 error=0。音色是否实际采用及音量/语速听感仍待用户确认：聆小糖的极速链路支持条件见 [接口核查记录](aiui-interface-research.md#2026-10-30tts-发音人与语速参数)。未调整板端 APPID、链路或固件，未执行机器人动作；阶段验收状态不变。


### 2026-10-30：聆小糖听感核查与参数调整

用户反馈音色不符，vcn 复核为 x5_lingxiaotang_flow 无拼写差异；本机与示例配置改为 speed=50、volume=30，重启 Web 加载，无需编译。只读 ADB 回查 /sdcard/AIUI/cfg/aiui.cfg：tts.engine_type=cloud，tts.voice_name=x4_lingxiaoying_em_v2（聆小樱），tts.play_mode=sdk；global.scene=main，未显式配置 global.aiui_ver=3，audioparams 未指定发音人。APK 版本为 AIUIService 1.1.0.e2afabc4、UARTService 1.27.e2afabc4，不能将 APK 版本当作 SDK 版本；历史 SDK 记录仍为 6.6.0001.0046。

这是当前板端默认配置的证据，不证明每次主动 TTS 实际采用的音色。官方聆小糖仅支持极速链路，SDK 6.8+ 且 global.aiui_ver=3 的要求见[链路配置说明](https://aiui-doc.xf-yun.com/project-1/doc-798/)；版本/链路/激活兼容性尚待核实，不能根据 ACK 或合成 error=0 宣称聆小糖切换成功。近期 logcat 未找到可用的实际 vcn 记录，因此未复现并锁定音色不符的唯一原因，未试改 voice_name 别名或自动升级服务。

验证：--check-config 回读新参数正确；现有本地协议集成测试 IntegrationTests.test_tts_parameters 通过，证明参数进入 content.parameters。新参数短句实机返回 synthesis_started/synthesis_ended error=0，控制通道就绪；听感仍待现场确认。未修改板端 APPID、链路、默认音色或固件，机器人保持禁用。


### 2026-10-30：板端 SDK 升级准备（等待适配安装包）

用户授权升级板端并验证聆小糖。通过 ADB 回读现有 AIUIService APK，从 arm64-v8a 和 armeabi-v7a 的 libaiui.so 均提取到 SDK 版本 6.6.0001.0046，确认此前历史版本仍在使用；主板 ro.product.model=LubanCat-4，主要 ABI=arm64-v8a。APK 版本分别为 AIUIService 1.1.0.e2afabc4、UARTService 1.27.e2afabc4、ControlService 1.29.e2afabc4、AIUILauncher 1.4.e2afabc4。

升级前备份在 logs/board-upgrade-20261030-172428/：四个服务 APK（含 pm path 记录的安装路径）、/sdcard/AIUI/cfg 与 /sdcard/AIUI/mmsp/cfg。8 个备份文件已生成 SHA256 清单，APK ZIP 完整性校验通过。备份目录权限 0700、文件权限 0600，并由 .gitignore 排除；包含私密配置，不应提交或公开分发。此备份不等同完整设备镜像或应用私有数据备份，尚未验证回退安装。

检查本机 workspace/Applications/Downloads/Documents 与板端 /sdcard 未找到新版 APK。核查官方套件/SDK说明，并下载 [RK3588S 套件手册](https://aiui-doc.xf-yun.com/project-1/doc-817/)公开附件，只含规格书、使用手册、白皮书三个 DOCX，不包含升级软件。官方 [新版套件说明](https://aiui-doc.xf-yun.com/project-1/doc-816/)注明旧版升级 2.5.1 时涉及语义字段不兼容和新 APPID；不能将套件应用版本、APK versionName 与 AIUI SDK 版本混为一谈。

当前缺少厂家为本套件提供的、包含 SDK 6.8+ 的签名服务升级包及兼容说明；若要求迁移应用，还需可用的极速链路 APPID/凭据和聆小糖激活配置。已向用户询问下载链接或本地包路径。本次未执行安装、卸载、板端配置写入或服务重启，未宣称完成升级或完成升级后音色测试。Web/状态与视频接口均 HTTP 200，控制和视频通道 ready。

取得升级包后的验收顺序：核对来源/哈希、包名/签名、ABI、SDK版本、配套服务和回退办法；按厂家流程备份补充数据并安装；配置与云端应用匹配的极速链路；重启回读实际 SDK 和配置；验证握手、ASR终态、人脸/JPEG、TTS与播放起止、stop/覆盖及插话；使用 x5_lingxiaotang_flow、speed=50、volume=30 测试，并结合实际引擎参数或音频参考和现场听感确认音色，不能仅凭合成 error=0 判断成功。


### 2026-10-30：补充公开 SDK 下载渠道

继续检索发现公开 Maven Central 构件 cn.xfyun.aiui:AIUI:6.8.0003.0011；直接请求官方仓库元数据确认 latest/release 均为该版本，更新时间字段为 20260324055418。公开地址：https://repo.maven.apache.org/maven2/cn/xfyun/aiui/AIUI/6.8.0003.0011/AIUI-6.8.0003.0011.aar 。此前“缺少适配套件安装包”的结论不能被理解为“SDK 无公开下载渠道”。

已下载到 logs/board-upgrade-20261030-172428/candidates/AIUI-6.8.0003.0011.aar，9,410,948 字节，SHA256=f205e01e1b21ffce60c29592fc9c3df5e028a185195f2b1d48560b801cd8874e。ZIP 完整性通过，包含 arm64-v8a/armeabi-v7a 的 libaiui.so 与 libvtn_mic1.so，从 arm64 库提取到 SDK 版本 6.8.0003.0011；包内没有 APK。这是 Android 集成用 AAR，不是已适配本套件的 AIUIService/UARTService 升级安装包。

公开示例仓库 https://github.com/IflytekAIUI/DemoCode 的完整递归文件清单中未找到 AIUIService、UARTService 或 APK/AAR；仅发现示例中的旧 libaiui.so。公开二进制分发与完整引擎源码开放应区分，不能根据示例仓库或 Maven 元数据的许可证就推断板端服务及全部引擎源码可用。当前尚未拿到本套件可重建的服务源码/签名或兼容的升级 APK，因此未替换库、重签服务、安装 AAR 或修改板端。SDK 候选包已取得，板端升级和新音色验证仍待服务集成条件满足。


### 2026-10-30：用户下载的 Linux SDK 包兼容性核查

实际文件 /home/qiruihuang/Downloads/Linux_aiui6.8.0003.0011_abb0f3b1.zip（16,174,106 字节），SHA256=c7d81784c87b39820dacfd34b03f35fc342afbcdf5f790dc8da218801906082d。ZIP 完整性通过，共 69 项；README 明确为 Linux SDK，libs/x64/libaiui.so 的 ELF machine=62（x86-64），libs/x86/libaiui.so 的 machine=3（i386）；不含 ARM 库或 APK。文件未解压到 vendor 或推送板端，未执行示例程序。

ADB 回读当前板端为 LubanCat-4，Android 12、API 32、arm64-v8a。这一 Linux x86/x64 SDK 与板端 Android ARM64 不兼容，不能用于替换当前 AIUIService 内的库或作为服务升级包。它可以作为 Ubuntu 上位机接入讯飞的开发材料，但属于另一条集成路线，不能据此宣称板端升级完成。继续板端方案需要适配 RK3588S 多模态套件、包含 SDK 6.8+ 的 Android AIUIService APK 及配套服务版本说明；普通 Android AAR 同样不是可直接安装的服务包。

### 2026-11-02：天气查询工具

新增 get_weather，通过 ToolContext 注入异步 WeatherAPI 查询能力，工具注册表沿用通用回调接口。支持当前天气和今天起 1–3 天预报；位置必须明确，返回供应商位置、时间及日期。Key 仅保存在本地配置，示例留空，配置检查仅显示配置状态。实现及验证说明见 [天气工具](weather-tool.md)。

验证结果：原生构建通过；CTest 17 项中 16 项通过（含 weather、tools、agent_dialogue、web_panel 和 aiui_integration），vendor_integrity 达到原有 20 秒上限；单独执行 tests/test_vendor.py 用时 32.477 秒，3 项全部通过，15751 个依赖文件校验通过。使用新增 C++ HTTPS 实现和本地 Key 查询上海，成功收到当前天气及 2026-11-02 至 11-04 三天预报，未调用大模型或触发实机播报。配置检查确认 Key 不输出。Web 已重启加载新程序，HTTP 200，语音控制与视频连接正常；语音触发天气问答仍待用户现场确认。


### 2026-11-02：本地知识库首版

新增独立 KnowledgeBase，运行入口创建并注入 AgentRuntime，通过 ToolContext 提供 search_knowledge。首批 5 个短 Markdown 条目涵盖公司、Enlight、MICO 系列、Mico Ultra 项目结构与官方演示。官方来源及项目负责人确认分开保存，未知整机参数不推断。启动预载索引，独立有界工作线程检索，返回最多 3 段及来源/版本；无命中明确返回，工具结果不提升为 system。说明见 [知识库模块](knowledge-base.md) 与 [来源核查](knowledge-sources.md)。验证结果待完成后追加。

验证结果：本机 GCC 12 多次内部崩溃，固定 CPU/串行/关闭调试信息后仍复现；改用独立 build/native-gcc11（GCC 11 Release，原生 RDK/AMR 选项开启）构建成功，未改 vendor。CTest 排除未变更依赖的 vendor_integrity 后 17/17 通过，包括 knowledge_base、tools、weather、agent_dialogue（含真实本地检索续接模型）、web_panel、aiui_integration 与可搬迁安装包。vendor_integrity 的 20 秒限制及单独通过记录见天气工具追加记录，本次未重复扫描。

新版 Web 已改用 build/native-gcc11/micoultra-agent，HTTP /api/state 为 200、进程存活，语音/视频连接均 ready，启动日志 knowledge.loaded 确认 5 个条目。机器人仍 disabled。未调用云端模型或触发实体动作；真实语音提问后模型是否按需检索、回答是否符合预期仍待现场确认。新增资料、改目录或关键词后需重启。

### 2026-11-03：板端 mic4 升级尝试，签名不兼容后已回退

厂家 mic4_1.3.0.fcacca0d 含 SDK 6.8.0002.0042；实机安装 UARTService 报 INSTALL_FAILED_SHARED_USER_INCOMPATIBLE，与 android.uid.system 平台签名不兼容。已恢复原四个服务及私有数据，配置逐字节核对一致，原 AIUIService 1.1.0.e2afabc4 和控制端口 19199 恢复。此次升级未成功，真实语音/视频仍待现场回归。完整依据及备份路径见接口核查记录。需厂家提供匹配现有系统签名的包或配套系统迁移说明；切换 Windows 不解决本次签名问题。

### 2026-11-03：恢复普通问答的流式首句 TTS

保持 OpenAI 兼容协议，移除 enabled_tools 导致的全文缓存，正文按完整句子立即入 TTS 队列，工具结果续答同样处理；不增加额外模型请求。系统规则要求同次响应正文/工具互斥，混合输出取消且不执行工具；首次查询提示沿用“我看看。”。队列仍基于播放完成串行提交。异常与提前播报的取舍见 context-and-tools-design.md。

真实本地 TLS/SSE 与 C++ 组合复现旧版首句等待失败，新版通过；GCC 11 原生构建与 17 项功能/集成回归通过（对话 51 用例）。Web 已重启、HTTP 200，但板端网络当前不可达且 USB ADB 列表为空，实体首声延迟待重新连接后验收；未宣称现场提速数值。详细证据见阶段四验证记录。

### 2026-11-03：明确非夕机器人本体身份

默认、示例及本地人设强化第一人称归属表达：Mico 就是非夕研发的 Mico Ultra，询问非夕时从“研发我的公司”切入，介绍结构用“我的双臂/底盘”；不再先第三人称介绍公司后用“顺便说一句”附带身份。不主动纠正用户公司称呼，不例行追加推销式追问，继续区分产品事实与当前动作能力。本地配置保留其他现有字段。

用户提供飞书 Wiki/Base 产品资料链接，首次 user 只读解析返回 need_user_authorization，暂未读取或收录表格事实。待完成授权后只挑选可归属 Mico 型号、来源清楚的产品信息；不得把表情话术、计划能力或其他型号参数当作当前本机事实。

本次人设验证：GCC 11 原生构建成功，上下文/UTC/DST/CLI/知识库五项定向回归通过，本地与示例中文提示词一致。Web 已重启，HTTP 200，语音和视频均 ready=true；自然语言实际表达仍需真实对话体验。未新增未经读取的飞书资料。

### 2026-11-03：现场调用链时延核查与思考模式开关

现场 turn 5 的模型步骤一等待 12.273 秒才形成知识库调用，检索本身约 1ms；工具续答的首句在全文完成前 1.058 秒提交，提交至播放 BEGIN 为 446ms。turn 4 的回答只有末尾一个句号，所以句子提交仅比全文完成早 4ms；当前不按逗号拆分。详见 [时延核查](latency-analysis.md)。

新增可选 llm.enable_thinking，本地 qwen3.8-flash 与示例明确设置 false，未配置的其他部署不发送该字段。新增仅含时间的 model.timing，区分响应头、首 SSE、首次思考/工具/正文；不保存思考内容。官方默认思考行为是待验证的长等待解释，不能把历史 12 秒全部归因于思考。

隔离 Chrome 逐段追加和真实 C++ -> IPC -> HTTP SSE 首段提前送达检查通过，未复现 Web 全文缓存。两次云端 A/B 尚未执行：自动审批因外发本地提示词及工具定义缺少明确授权而拒绝，已请求用户同意；不得通过其他执行路径绕过。

本次结果：GCC 11 构建成功，CLI 11 用例及三个定向回归通过；其他 16 项功能/集成回归通过，新增日志测试隔离修正后整个对话组 54 用例通过。隔离浏览器检查通过。Web 已重启、HTTP 200、语音/视频 ready=true，实际配置 enable_thinking=false。尚未做获授权的云端 A/B 或下一轮现场声学测量。

### 2026-11-03：Web 重连气泡索引修正

复现有 TTS 但底部未显示对应文字的一条原因：重启导致 turn_id 重用，旧页面快照恢复未清理 messageNodes，新回复更新到旧气泡位置。web.snapshot 现清理索引并按服务端历史重建，再恢复当前半句，避免旧进程气泡与新轮次混用。隔离 Chrome 最小复现由失败转通过，新增重启与续流回归及原浏览器检查通过。静态 JS 刷新生效，不需重启语音服务。thinking 继续开启，最新两次告别均通过工具结束；ASR Final 至板端起播为 6.614/3.317 秒。详见阶段四记录。

### 2026-11-03：LubanCat 适配包升级完成

厂家 mic4 `(1)` 与上午失败包完全相同；`(2)` 的签名与当前板一致，已通过网络 ADB 更新 AIUIService 1.3.0、UARTService 1.27、ControlService 1.29、系统 Launcher 1.4，后缀均 fcacca0d。重启后 APK 哈希与候选一致，运行进程实际映射 SDK 6.8.0002.0042。完整备份在 logs/board-upgrade-20261103-160710-lubancat2/。覆盖安装保留数据，AIUI/MMSP 配置逐字节未变，没有刷系统。

可选 TcpSampleDemo 因 targetSdk 降级被拒绝，保留旧版，不影响四个运行服务。Web 已恢复语音/视频连接，真实 JPEG 及短句 TTS 合成反馈通过；ASR、插话和音色听感待现场。当前链路及默认聆小樱未改，仍需核对极速链路和云端聆小糖授权。详细版本、签名、安装异常处理及证据见接口核查记录。

### 2026-11-03：极速链路凭据配置与低音量试播

用户提供自有 AIUI 凭据后，备份并切换板端 login、aiui_ver=3、main_box 和聆小糖默认值；SDK 6.8.0002.0042 下新应用 TTS 成功，语音/视频连接正常。用户确认出声，但音色仍未确定、音量太大。主机现显式传 x5_lingxiaotang_flow，音量由默认 50 降为 20，语速保持 50；重启并完成第二次短句合成，error=0。凭据未进入 Git，备份与证据见接口核查记录。音色身份及音量听感待现场确认，不以 ACK/合成成功替代。

### 2026-11-03：恢复真实麦克风 ASR

切极速链路后出现 VAD 有事件但无 ASR。强制SDK唤醒仍无现场 IAT；厂家固定音频通过同一 SDK 和云端成功识别，排除全局鉴权/ASR解析不可用。结合厂家 APK 静态门控条件和 faceId=-1 证据，备份后将 mmsp.cae_mode 切 ivw、mmsp.wakeup_mode 切 keep_wake，真实 Final“123123”等恢复，用户确认有文字。其余极速链路、音色、音量、模型配置未改，Web 语音/视频正常。上位机唤醒规则不变，当前不宣称多模态说话人关联验收通过；详见接口核查记录与本地诊断证据。

### 2026-11-03：SDK 内置录音实机对照

按用户要求，使用下载包SDK 6.8.0003.0011构建独立临时录音诊断程序；暂停厂商录音服务后，直接由SDK内置录音从AIUI USB声卡采集，用户真实讲话返回最终ASR“123123我是米可。”及数字测试语。证实该组合的麦克风、应用与SDK实时识别可用；未证明厂商多模态路径或板端6.8.0002.0042小版本回归已排除。结束后卸载临时应用、恢复全部厂商包与服务，配置回读未变，Web真实JPEG及人脸恢复。详细隔离方法、证据及限制见接口核查记录。当前产品仍为原多模态模式，多模态无ASR尚待修复。

### 2026-11-04：知识库分类与维护结构

knowledge 独立保存 README、MAINTENANCE、CHANGELOG、sources/registry.md 及 content 下的公司、产品、项目、案例分类。5 个既有事实条目迁移到对应目录，网址改为可读来源名称，保留原始核查日期。来源台账包含提取后的事实，整个 knowledge 目录不含超链接。加载器优先递归读取 content，维护文件不参与检索；兼容直接加载内容目录及旧平铺语料，条目 ID 使用相对路径，并限制目录深度及数量。

验证：GCC 11 原生增量构建成功；knowledge_base、runtime_distribution、agent_dialogue 三项通过（对话套件 54 个用例）。对话测试首次因沙箱不允许创建套接字而未启动，经沙箱外重跑通过。新增回归覆盖分类目录、同名文件相对 ID、目录符号链接拒绝及维护文件排除。git diff --check 通过，knowledge 内网址和链接扫描无命中。未重启现场服务，真实语音问答仍待现场验证；重启后加载新分类资料。

### 2026-11-04：厂家授权后多模态实机复测

沿用既有 AppID/key/api_secret，回读 login 与昨日保存配置一致；保持 aiui_ver=2、scene=main_box、mmsp/mmsp 及原 TTS 配置。本机面板初始未运行，启动 build/native-gcc11 现有链路后，control/faces ready，真实 JPEG 返回 200。用户确认面向摄像头讲话，首轮有 14 条 VAD 起止，face_id 均 -1，ASR Partial/Final 为 0。

为刷新初始化授权，仅 force-stop 并重新启动 com.iflytek.aiuiservice/.service.AIUIService，随后正常重启唯一 Web/C++ 客户端；未改板端配置或升级 SDK。初始化日志出现 AUTH SUCCESS、AEEEngine auth success、MMSPUnit init success、mmsp init result 0、EVENT_CONNECTED_TO_SERVER。它们证明相应初始化检查成功，不能证明所有云端能力或授权项均通过。

用户确认再次讲话，仍收到 VAD、没有 IAT。厂家 UART 的 DataLink 原始 convert result 已包含 sub=vad、faceId=-1，C++ 仅原样读取该字段；不是网页自行填入的 -1。同时视频元数据有人脸 track_id=0、wakeup=true，说明人脸检测/唤醒与语音身份关联不能混为一项。厂商日志显示 VtnWrapper 有 STATUS_FIND_BOS/EOS；尚未证实与人脸关联的 MMSP 音频段已送入 SDK CMD_WRITE，因此不能把 VTN VAD 当作多模态识别输入成功，也不能仅凭 -1 断言 ASR 被哪个门控阻断。

本轮结论：授权初始化成功后，多模态真实拾音到 ASR 的链路仍未通过。已排除本方显示转换生成 -1；根因仍需厂商核查 MMSP 输出通道、人脸/音频关联及 SDK 写入门控。未擅自切换纯语音、aiui_ver 或应用凭据。私密证据位于 logs/multimodal-retest-20261104/（Git 忽略，0700），可读脱敏事件摘要为 vendor-event-summary.txt；包含配置的原始 logcat 不应直接分享。Web 保持运行，真实完整对话、AEC 和多人关联未通过本轮验收。

### 2026-11-04：厂家体验界面出现有效 faceID、IAT 与 NLP 11200

用户重启板子后使用 USB scrcpy 操作厂家 Demo。初始仅显示 Init UART Success；检查发现自有 Web/C++ 仍占用远端控制连接，Demo 未建立本机19199连接。暂停自有面板并在Demo中断开重连后，确认127.0.0.1:19199建立连接，页面显示eventType=8参数回读。仅为排除同时连接影响，不据此证明固件只能支持一个TCP客户端。自有面板保持暂停，厂家Demo单独测试。

用户截图出现10024；官方说明为识别结果为空。该截图会话完整错误未从已覆盖日志中取回，不将系统UID10024当作该错误证据。随后开启持续日志，用户再测试并报告11200，取得完整事件：13:56:53.608 VAD faceId=0，13:56:54.030同一编号VAD结束，13:56:54.143厂家DataLink返回sub=iat、ls=true、文字“中风”；测试要求的句子为“今天天气怎么样”，因此仅确认存在真实识别结果，未确认准确性。13:56:54.147同一audio-3会话在sub=nlp阶段返回11200，原文“UnknownError: converResData fail: 该appId没有相关功能的授权或者tokens超过限制”。sid为wgw000bd319@dx1a1a521bc23a14a532。

这项新证据更新此前结论：当前厂家多模态链路已经观察到有效faceID和最终ASR，但稳定性、准确性及本方客户端端到端仍未复验。初始化AUTH成功不等于NLP业务功能授权和额度全部通过，11200需厂家核查该应用在当前main_box场景下的语义/大模型功能及额度。不能把此前所有无ASR都归因于此NLP错误；两者发生阶段不同。本轮未改AppID、SDK或板端配置。脱敏事件保存在logs/vendor-demo-error-20261104/recognition-and-nlp-error.txt，原始日志私密保存、Git忽略。

### 2026-11-04：10024 完整事件确认空 IAT

14:00:21.779厂家Demo会话audio-11（sid=wgw000b4170@dx1a1a524e52fa168532）同时取得空的最终IAT和10024。IAT字段filtered为空、ls=true、ws[].cw[].w为空；错误原文“UnknownError: converResData fail: check param failed, audio or text is invalid.”，sub=nlp。此前14:00:20.716和14:00:21.636分别有faceId=0的VAD起止，相邻VTN VAD仍为-1。说明存在有效faceID仍可能返回空识别，不能把-1视为唯一原因。

可确认是厂家链路识别结果为空，后续NLP报告输入无效，并非本方解析丢字；具体为何音频未产出文字仍待核查。优先对照多模态输出音频有效性、音视频时间对齐及分句是否截断，不直接调整声道、增益或延时。10024与此前NLP授权/额度11200分别记录，不能把两者合并为同一原因。脱敏原始事件位于logs/vendor-demo-error-20261104/empty-iat-10024.txt。本轮仅只读取证，厂家Demo和USB投屏保留，自有面板仍暂停。

### 2026-11-04：按用户要求切回 aiui_ver=3

依据厂家参数说明，global.aiui_ver选择云端交互链路：1传统语义、2通用大模型、3极速超拟人，不是本地SDK安装版本。用户明确要求从2改为3并重启。先备份到logs/aiui-ver3-20261104/before.cfg，再仅将global.aiui_ver字符串改为3，推送回读逐字段一致；恢复该字段后与原配置完全相同，确认AppID、凭据、MMSP、TTS和其他字段未变。已发出ADB reboot。重启后启动与配置回读结果另行记录；本次变更不等于10024/11200或ASR准确性已修复。

重启后确认sys.boot_completed=1，配置与预期逐字段一致，global.aiui_ver保持字符串3。USB控制投屏已重新启动；尚未进行本次版本3下的真实讲话复验。

### 2026-11-04：按厂家说明保存原始音频和图像

已读取用户提供语雀页面的公开HTML内容及官方RK3588S手册。备份mmsp.cfg，仅临时将log.save_datalog从字符串0改为1，保留现有datalog_path=/sdcard/mmspdemo/data。第一次重启后短采集data15仅有JPEG和唇形图像、音频0字节，用户确认讲话的时间晚于采集窗口，故不据此判断麦克风无声。第二次重启语音服务后短采集，用户确认讲话；停止前先pull文件，随后恢复原始mmsp.cfg并重新启动AIUIService。aiui_ver=3、应用凭据和录音通道配置未改。

data17保存原始input_16k_16bit_6ch共5237760字节、vad0.pcm共49920字节及JPEG、唇形数据；mmsp_out_16k16bit1ch及_rec/_vad仍为0字节。原始信号非零、无数值削波，不代表语音内容或ASR准确性通过。文件名标6ch，但按8ch解释时长20.46秒、前6路峰值2947到3626、后2路峰值7，更符合本次采集时长及此前8路输入观察；这是格式候选推断，需厂家确认实际保存声道布局。

本机logs/audio-capture-20261104/review/data保留厂家原始数据，review内保存明确标注的6/8声道候选WAV和audio-analysis.json，未增强/归一化。供用户检查的压缩包为mico-audio-data-20261104.zip，仅含data和派生音频、说明，不含凭据或私密logcat；录音和人脸图像仅用于本次诊断。已恢复录制关闭，不能因处理后输出文件为空直接宣称算法没有输出，需厂家核查保存条件/实现及实际音频路径。

### 2026-11-04：用户试听原始音频确认

用户确认candidate-8ch-channel-1.wav可听到正常声音；结合非零统计，至少该候选声道存在可辨认讲话，不能再将当前问题笼统描述为麦克风无声。仍不能据此确认其他通道映射、回采、MMSP降噪输出或ASR准确性。截图Service1.3.0.fcacca0d、MMSP1.1.0_mic4_40x60_fcacca0d、SDK6.8.0002.0042与厂家同包版本记录一致，但算法资源及旧配置与新实现的适配未完成厂商确认。回查mmsp.cfg与本次升级前备份逐字段一致；配置保留说明迁移未改动，不证明新版本默认要求相同。当前优先假设为多模态输出/分句门控、音频声道映射或音视频时间对齐、算法资源与保留配置兼容；均待受控验证，不能仅凭文件为空定根因。

### 2026-11-04：厂家circle6环形六麦适配包升级

厂家解释四麦为4路拾音+2路回采、六麦为6路拾音+2路回采，错误四麦适配可能把六麦人声通道当作参考并消除。此为厂家给出的根因候选，与原始8路音频可听见人声、处理后文件为空相符；真正效果仍需六麦包前后对照，不能以解释代替验收。

Downloads/MICOUltra_Materials有两份circle6包：带空格“circle6_1.3.0.fcacca0d .zip”为LubanCat重签包，SHA256 b452c037d509d8b16b4dd7ed713e4c7a1124e2aeb4aaa5c096be76674a020222；无空格包为Rockchip签名，SHA256 4380c6186177476c7e20b40621f6630463e232f9c9dcef8f5ad27edf92f2cafe。两ZIP CRC检查通过。REA open_binary确认ZIP身份；Android解析provider仍因缺少JADX MCP JAR不可用，故用本地只读二进制XML解析核对包名/版本，未声称完整反编译。LubanCat APK证书DER SHA256为2ce358bbab1a879fb52ac6f04312fa872a019755441b22e9854436c0469690b3，与当前服务一致；Rockchip证书不同，未尝试安装。

两代LubanCat包比较：libaiui.so完全相同（SDK6.8.0002.0042）、libcae-jni.so相同、默认assets/cfg/mmsp.cfg及avvad.jet相同；assets/mmsp/mmsp.jet从10139876变为12767972字节且哈希不同。AIUIService、ControlService APK有变化，UARTService/Launcher与当前实机逐字节一致。备份五APK、完整/sdcard/AIUI、服务私有数据及系统Launcher到logs/circle6-upgrade-20261104/backup/；备份SHA256清单已生成。private tar解析67项通过；其为运行中备份，不承诺状态数据库原子快照。

停止厂家Demo后，仅adb install -r -g覆盖六麦AIUIService和ControlService，Android返回Success；未卸载、未替换SDK单库、未运行厂家一键脚本、未修改现有配置。重启后四个实际安装APK的SHA256逐项匹配六麦包；aiui.cfg与mmsp.cfg回读与升级前逐字段一致，保留AppID、密钥、aiui_ver字符串3及录制关闭。

实际初始化日志：MmpEngine Version 1.1.0_mic6_40x60_fcacca0d，MMSPUnit nMicNum=6、nRefNum=2，CAE_PARAM_VERSION为se_circle_mmsp_1.0.3.3784，AUTH SUCCESS、MMSPUnit init success、mmsp init result 0。SDK仍6.8.0002.0042。USB控制投屏恢复，厂家Demo通过127.0.0.1连接并进入DisplayActivity；自有Web仍暂停以隔离测试。已提示用户现场讲话；真实ASR、rec有效性、AEC和完整上位机对话尚待本轮结果，不标记通过。资料库project-resources内当前APK切为circle6，mic4归入previous保留。

六麦版现场验收补充：用户明确反馈“ASR正常了”。持续厂家原生日志保存到asr-validation.json/recognition-events.txt，记录最终IAT“1234567”“小飞小飞。”，出现faceId=4与6等有效编号，仍存在VTN类faceId=-1事件，不能要求所有VAD编号均非负。本次采集窗口未观察到eventType=2错误；有限窗口不证明NLP授权、长时准确率或AEC全部通过。相同SDK/凭据/云端配置下，仅替换六麦适配Service与ControlService即恢复用户确认的识别，支持此前四麦包与六麦八通道硬件适配不符是主要故障原因；没有逐项分离Service/ControlService或直接测量误消除，不将厂家关于内部消除机制的解释写成已独立验证。

临时日志采集已停止，保留厂家体验页和USB投屏。自有Linux Web/C++仍暂停；后续需要退出厂家Demo后单独恢复上位机，不能把厂家Demo成功等同于完整模型对话回归。原始录制仍关闭，未复录六麦版rec文件，故rec恢复有效尚未验收。备份、候选包检查、安装记录、实际运行型号与识别证据均位于logs/circle6-upgrade-20261104/。

### 2026-11-04：恢复Linux Web并归档六麦原包

按用户要求关闭本次USB scrcpy和厂家Demo，恢复唯一web/server.py及build/native-gcc11/micoultra-agent，通过10.42.0.50:19199和9090连接六麦板端。实测/api/state alive=true，control握手ACK、faces连接均ready，/frame.jpg为200有效JPEG，人脸track_id=11/wakeup=true。Agent启动播放状态为unknown，仍需设备实际静音后由用户确认空闲；本轮尚未在恢复后的上位机完成语音模型续轮验收。robot仍disabled。

资料库已归档六麦APK到project-resources/micoultra-agent/aiui-service/apks/current，原四麦版保留previous。新增packages/circle6两份厂家原始ZIP（文件名原样保留）及平台适用说明，复制前后SHA256一致，manifest与SHA256SUMS已更新。无空格ZIP为Rockchip签名未安装，带空格ZIP为当前LubanCat适用包。

### 2026-11-04：Git整理、TTS语速60和Web重启

按用户要求，本机config/local.json显式tts.volume=20、tts.speed=60，vcn保持聆小糖；--check-config检查有效值一致。config/example.json与README示例同步非敏感参数。本机登录配置和日志、APK/原始录音仍Git忽略，不提交凭据或二进制归档。用户确认音色切换与六麦ASR已成功；current-status.md集中记录当前基线、通过范围及下一步顺序，避免把历史四麦故障误当现状。

正常停止已核对的唯一Web进程并以build/native-gcc11/micoultra-agent重启，/api/state alive=true，control/faces均ready，/frame.jpg返回200、79970字节有效JPEG。新连接播放状态unknown，需现场静音后人工确认空闲，未自动绕过。robot仍disabled，未调用真实模型或启动动作。

本轮定向CTest 4/4通过：knowledge_base、cli_contract、runtime_distribution、agent_dialogue（54个本地模拟对话用例），总耗时56.38秒；git diff --check通过。此前知识库分类代码已构建，本次TTS和状态文档修改无需重新编译。接下来先验收Web完整语音对话，再验证六麦AEC/插话、延迟和稳定性，之后接RK显示/头部，执行层现场验证仍待进行。

### 2026-11-04：用户确认Web对话及六麦AEC/打断通过

用户明确反馈上一轮下一步清单第1、2项测试均通过：Web唤醒、提问、追问、知识检索、按需视觉、告别，以及六麦基础播放、AEC、插话、stop后恢复。作为用户现场确认记录，不冒充助手独立复测或量化报告；多人关联、30分钟稳定性、网络恢复和延迟统计仍待做。人工空闲确认和机器人disabled不自动移除。

当前播报代码核查：ModelResult(delta)累积buffer并Split(false)，完整句子排入队列，Pump调用AiuiClient::Speak提交独立tts start；板端实际播放COMPLETED推进下一句。因此当前为模型流式文字驱动的分句串行TTS，非同会话追加文本或模型直出音频。current-status.md已更新已完成项及后续顺序；源码尚无DisplayClient/Android ExpressionRenderer，屏幕六状态是下一项明确的新功能，头部与RDK/AMR按既有验收边界继续推进。本轮仅维护文档，不改运行逻辑，不重复测试已确认的项目。


## 2026-11-06：启动与重连的自动播放恢复

用户要求正式部署不依赖Web确认空闲。当前固件没有可证实的直接播放器快照查询；基于已核对APK的复位销毁实现，新增tts.recovery=reset，C++在新连接上复位引擎、顺序查询状态并在就绪后解除播放限制。ACK只推进顺序，失败保留unknown并限频重试；连接代次及取消序号隔离旧回调。默认manual兼容未核查固件，当前本机及示例明确选择reset。Web保留维护入口但自动模式隐藏并禁止confirm_idle。

未更换厂家APK、SDK或RK表情APK。真实启动、播报中重启、UART进程退出后的控制重连均无需人工确认恢复成功；语音/摄像复位产生短暂初始化间隔。新回归覆盖启动/重连、停止、缺状态、缺复位ACK、缺查询ACK、尚未就绪、迟到播放、恢复中断线和超时重试。完整对话测试加入真实10秒超时场景，CTest时限由60秒调整为90秒；旧生成目录首次因仍沿用60秒而中断，重新生成后完整对话通过。具体版本与验证结论见current-status.md及aiui-playback-research.md。

验证汇总：21项CTest覆盖的测试均已通过（20项首轮通过，对话项更新生成时限后通过）；完整63个对话用例约75秒通过，协议/Web/配置三项相关回归通过。最终定时器阶段与代次保护版本的9个新增恢复用例全部通过（约20秒）；最终二进制已在本机Web加载，实机自动就绪且新鲜图像HTTP200，投屏服务active。


## 2026-11-06：首个双端预发布与CI

版本定为0.3.0-alpha.1，Linux编译版本与APK版本由VERSION统一，Android VERSION_CODE=30001。新增Ubuntu22.04 amd64 DEB打包、配置/数据分离及永久systemd服务；C++日常模式和Web维护模式互斥。首次安装启用开机启动但不立即连接设备，先配置私有设备参数；升级保留配置和运行模式。Web新增可指定日志目录以适配只读程序安装路径。

GitHub push/PR检查复用Linux/Android构建工作流；版本tag经校验后构建、测试、签名并发布，发布签名已独立保存在加密Secrets，本机私有备份不入Git。发布只提供已支持的amd64和APK，没有声称ARM64、第二台实机、RK开机前台或整机冷启动验收通过。验证和Release链接以最终发布结果为准。

发布前本地验证：GCC11 Release原生构建成功，21/21 CTest通过（完整对话约75秒）；DEB提取后的help/配置/离线运行、内容与维护脚本检查通过；调试APK与固定签名发布APK构建通过，证书指纹匹配且debuggable=false；附件SHA256清单验证通过；actionlint1.7.12验证三个工作流通过。实际安装及systemd切换由GitHub一次性runner执行，不在开发电脑安装软件包。

首次GitHub CI中Android通过，Linux编译与20项CTest通过；对话延迟指标测试暴露跨轮次竞态：异步提交新提问后，等待条件可能仍匹配上一轮唤醒完成，随后用已变化的turn_id筛选出空列表。已改为先等新提问轮次出现，再固定该turn_id等待完成和指标，保留三项里程碑完整断言；本地独立重复10次均通过。修复后重新执行GitHub CI，未跳过失败测试。

GitHub CI与tag发布构建均通过后，最终下载核对发现GitHub将DEB附件名中的~改为点号，校验清单仍使用原名。alpha.1已撤回草稿且保留tag历史；修正版改为0.3.0-alpha.2 / VERSION_CODE30002，公开文件名使用连字符，内部Debian版本保留~。新增文件名/DEB版本检查，并在公开Release前比较远端附件名、下载附件验证SHA256。另补VERSION的CMake配置依赖，保证增量构建会更新版本号。


## 2026-11-09：继续alpha.2发布

复核远端alpha.1仍为草稿，tag与历史CI记录保留。alpha.2文件名修复、远端附件回读校验和VERSION增量构建依赖已完成；本机GCC11原生Release重建、21/21 CTest（完整对话75秒）、Web JavaScript语法、DEB文件名/内部版本/提取运行检查通过。正式产物由alpha.2 tag对应GitHub Actions重新构建和签名，发布及下载校验结果另行追加。


发布结果：v0.3.0-alpha.2已发布为prerelease，源码提交48f3f2a1636706c15c0095ddc8f394e3f8bbc6ff。GitHub [CI](https://github.com/xxxylw/MicoUltraAgent/actions/runs/42548001832)与[Release](https://github.com/xxxylw/MicoUltraAgent/actions/runs/42548001827)全部通过，包含真实DEB安装及systemd生命周期、发布APK证书与禁用调试检查。正式[Release](https://github.com/xxxylw/MicoUltraAgent/releases/tag/v0.3.0-alpha.2)含DEB、APK、INSTALL.md、release-manifest.json、SHA256SUMS五个附件；工作流及本机独立下载后均通过全部SHA256，本机另确认manifest源码提交匹配tag、正式DEB提取运行通过。独立下载保存在build/release-validation/v0.3.0-alpha.2（Git忽略）。alpha.1仍为撤回草稿，未改写旧tag；本次未在开发电脑安装DEB或替换RK APK，现场部署验收边界保持不变。


## 2026-11-09：统一alpha.1并增加ARM64

按用户明确要求，将Release统一为v0.3.0-alpha.1，新增Ubuntu22.04 arm64完整DEB，保留amd64 DEB和同签名Android APK。旧alpha.1 tag将重定位到本次提交，alpha.2 Release在统一版验证完成后移除；旧提交及本节历史记录仍保留。APK版本名回到alpha.1，但versionCode递增到30003，避免阻断同签名覆盖升级；Linux alpha.2的已安装用户按安装说明显式降级。

新增同版本ARM64 OpenSSL/zlib、官方RDK2.1静态及wheel原生运行库、原提交AMR1.0.0交叉构建库，来源/校验值/参数已入vendor manifest与SHA256SUMS。CMake按目标架构选择整套库及OpenSSL配置头，DEB从构建缓存读取架构，并检查ELF机器类型。GitHub构建矩阵在amd64与arm64原生Ubuntu22.04执行相同完整回归、安装与systemd检查。依赖完整性与Python/JS语法已通过；本地及GitHub最终构建测试结果待追加。未替换当前开发电脑服务或RK APK，不宣称ARM64实体设备验收通过。


统一发布结果：GitHub [CI](https://github.com/xxxylw/MicoUltraAgent/actions/runs/42549423015)和[Release](https://github.com/xxxylw/MicoUltraAgent/actions/runs/42550125448)均全部通过。amd64/arm64两个Ubuntu22.04原生runner各通过21/21 CTest、DEB提取运行、实际安装与systemd互斥切换；发布APK同证书签名与禁用调试检查通过。最终[Release](https://github.com/xxxylw/MicoUltraAgent/releases/tag/v0.3.0-alpha.1)标题为alpha.1，含两个DEB、一个APK、INSTALL.md、release-manifest.json、SHA256SUMS六个附件。独立下载全部校验通过，两DEB元数据架构正确，manifest源码提交9814429与新alpha.1 tag一致；alpha.2 Release已移除，旧alpha.2 tag和历史提交保留。

本机amd64重建后21/21 CTest与DEB检查通过；本机ARM64交叉编译多次出现GCC11内部崩溃，未用其产物发布，正式ARM64包来自上述通过完整原生验证的GitHub runner。本次隔离构建容器已清理，未更换开发RK APK；ARM64实体设备部署、整机冷启动及长期验收仍待现场完成。正式附件独立下载保存在build/release-validation/unified-alpha1，Git忽略。
