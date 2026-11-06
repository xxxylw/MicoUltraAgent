# RK Android 表情实现调研

调研日期：2026-11-06。本文是技术选型建议，未安装表情 APK，未进行本次板端性能、投屏或 HDMI 验证。当前主要参考为 Bible Strong Avatar Lab；下文 GrokBot/bloub 记录作为历史调研保留，以末节的最新选择为准。

## 推荐结论

建议使用 **Kotlin 原生 Android 应用 + 自定义 View/Canvas + 参数化动画引擎 + OkHttp WebSocket**。先在 RK 本机渲染，通过 scrcpy 投屏到电脑；线到后验证 Android 的 HDMI 输出模式，复用同一个渲染器。这里是结合本项目黑底双眼、六种语义状态、连续视线参数和现有 C++ Agent 作出的工程判断，不是 Android 官方唯一推荐方案。

专业性主要来自状态、时间、恢复、生命周期和验收的正确性，不需要为了“专业”先引入游戏引擎或复杂动画框架。现有 [表情设计](expression-presentation.md) 的 AgentRuntime / DisplayClient / ExpressionRenderer 责任划分可以保留。

历史依据：[开发实施指南](development-guide.md) 的 2026-10-30 记录曾通过 ADB 回读 LubanCat-4、Android 12、API 32、arm64-v8a。该记录支持优先考虑原生 Android，但不是本次设备复核；构建工具与依赖的最低 Android 版本仍需在实施时锁定并验证。

## Android 技术与职责

| 技术 | 本项目用途 | 依据与边界 |
| --- | --- | --- |
| Kotlin + Activity | 应用启动、全屏窗口、配置和生命周期 | Activity 会经历创建、停止、恢复及进程销毁；必须处理重建与恢复。[Android 生命周期](https://developer.android.com/guide/components/activities/activity-lifecycle) |
| 自定义 View + Canvas / Paint / Path | 实时绘制眼睛、嘴部曲线与裁剪；按实际尺寸缩放 | 官方支持在 `onDraw()` 中使用 Canvas 绘图，并要求提前创建绘图对象，避免每帧分配。[自定义绘图](https://developer.android.com/develop/ui/views/layout/custom-views/custom-drawing) |
| Android 硬件加速 | 使用系统 2D 绘制管线 | View Canvas 支持 GPU 硬件加速，但部分绘制操作存在支持差异；须在 RK 上实测路径、裁剪与效果。[硬件加速](https://developer.android.com/develop/ui/views/graphics/hardware-accel) |
| Choreographer / View 帧调度 | 随系统帧节奏采样动画 | Choreographer 协调动画、输入及绘制；帧回调提供帧时间。无需另开一个固定 `sleep(16)` 的绘制线程。[Choreographer](https://developer.android.com/reference/android/view/Choreographer)、[FrameCallback](https://developer.android.com/reference/android/view/Choreographer.FrameCallback) |
| OkHttp WebSocket | RK 主动连接上位机，接收状态与快照 | OkHttp 有 WebSocket 工厂及 Ping 设置；Ping 默认关闭，启用后缺少 Pong 会通知失败。协议恢复由应用负责。[OkHttp 源码](https://github.com/square/okhttp/blob/master/okhttp/src/commonJvmAndroid/kotlin/okhttp3/OkHttpClient.kt) |
| DisplayManager / Presentation | 当 HDMI 被系统枚举为独立显示器时定向显示 | Presentation 使用目标显示器的配置与 Context，拔除目标显示器时会取消；不能假设每块板 HDMI 都是独立副屏。[Presentation](https://developer.android.com/reference/android/app/Presentation) |
| ADB + scrcpy | 开发期镜像 RK 实际画面 | scrcpy 支持 USB 或 TCP/IP 镜像，不要求 root；标准镜像要求 Android 5.0+ 和调试连接。[scrcpy 官方仓库](https://github.com/Genymobile/scrcpy) |

## 动画引擎怎么做才稳

以下是本项目建议，需实现和测试后才能宣称具备：

1. **分离采样与绘图**：纯 Kotlin 动画核心接收状态、参数和单调时间，输出一份 `FacePose`；Canvas 只画该姿态。视线、开眼程度、嘴部曲率、位置、旋转等使用归一化数值；测试可注入时钟和随机种子。
2. **从当前姿态过渡**：新状态到达时保存当前显示姿态，再朝新目标插值。中途打断不会跳回旧起点；重复状态和心跳只续期，不重新眨眼或重播入场动画。
3. **统一时间语义**：缓动按经过时间采样；如果使用弹簧，采用固定子步积分并限制大时间间隔。掉帧或后台恢复后不无限补算历史帧。Android 官方帧时间接口见上表，本条具体算法是工程建议。
4. **有界叠加**：基础状态姿态、眨眼、视线、呼吸及说话微动分别控制少量参数，明确合成顺序及限幅。避免多个动画同时写同一个属性。
5. **资源固定**：Paint、Path 和工作缓冲复用；每帧不做 JSON 解析、网络、文件加载或大量对象创建。绘图对象预创建直接遵循 [Android 自定义绘图建议](https://developer.android.com/develop/ui/views/layout/custom-views/custom-drawing)。
6. **生命周期可恢复**：View 不可见或卸载时撤销帧回调；可见时从最新有效状态恢复。进程重启先连上位机取新快照，不把磁盘里的旧 `speaking/working` 当作当前事实。生命周期边界依据 [Android 官方文档](https://developer.android.com/guide/components/activities/activity-lifecycle)，恢复策略为本项目建议。

首版可把 60Hz 下约 16.7ms、30Hz 下约 33.3ms 作为单帧周期参考，不把“目标 60fps”当作性能已达标。应记录本机渲染帧耗时、长帧分布及 CPU/内存，同时记录投屏开关后的变化；scrcpy 编码和电脑解码延迟与渲染耗时分开。

## 通信可靠性

沿用六种语义状态，不向 AIUI 19199 发送未支持的表情指令。RK 只接收呈现结果，任务状态和优先级仍由 AgentRuntime 决定。

建议协议至少包含 `version`、`runtime_epoch`、`sequence`、`state`、`ttl_ms` 和可选 `gaze_target`。以下都是本项目协议建议，不是 WebSocket 自带保证：

- 新连接先取完整快照；重连不补播旧动画队列，只应用最新状态。
- 同一 epoch 只接受递增序列；epoch 变化废弃旧连接数据，防止上位机重启后序号从头开始造成误判。
- 每个连接设代次，旧连接迟到的回调不能覆盖新连接状态；同时只保留一个有效连接和一个重连计时器。
- 传输 Ping/Pong 检测连接；应用快照/心跳续期检测业务状态是否仍有效。收到 Pong 不代表 Agent 仍在更新业务。
- 有效期用 RK 本地单调时钟从接收时刻计算；过期进入 `error`，恢复后采用新快照。不要拿两台机器未同步的墙上时间直接相减。
- 解析时校验版本、枚举、字段范围、包大小；未知字段可忽略，畸形包拒收并诊断，不能导致渲染崩溃。最新快照覆盖旧快照，避免消息积压。
- 重连采用有上限的指数退避和抖动；鉴权及网络地址可配置，日志不记录凭据。量产或跨不可信网络使用 WSS 并验证证书；本地调试的明文策略单独限制。

OkHttp 的 Ping 和失败通知能力有 [官方源码](https://github.com/square/okhttp/blob/master/okhttp/src/commonJvmAndroid/kotlin/okhttp3/OkHttpClient.kt) 支持；自动恢复业务状态、TTL 和应用序号均须自行实现。

## Canvas、Rive、Lottie 如何选

| 方案 | 适合情形 | 本项目判断 |
| --- | --- | --- |
| 原生 Canvas 参数化绘制 | 少量几何形状、任意时刻过渡、连续视线和嘴部参数 | 推荐主方案。动画逻辑由我们维护，但能对打断、状态、帧采样做确定性测试。Canvas 能力见 [Android 自定义绘图](https://developer.android.com/develop/ui/views/layout/custom-views/custom-drawing)。 |
| Rive | 需要设计师在可视化工具里制作角色和交互动画 | 合理备选。官方有 Android runtime，不同 runtime/renderer 的功能支持有差异，需要锁定版本并对 RK 做原型验证；当前官方文档同时描述新 Compose API 和旧 View API，应按所选版本确认稳定性与 ABI。[Rive Android](https://rive.app/docs/runtimes/android/android) |
| Lottie | After Effects 制作的片段、循环及装饰动画 | 适合固定动画素材；本项目的任意姿态打断、连续视线与多参数合成仍需额外设计。官方定义是将 Bodymovin 导出的 AE JSON 原生渲染。[Lottie Android](https://github.com/airbnb/lottie-android) |

上述适配优劣是工程判断，不是对框架能力的绝对限制。原生 Canvas 也可以做流畅、有弹性的复杂表情；决定观感的是参数、过渡和动作设计。若后续确定长期由动画设计师独立交付复杂角色，再评估迁移 Rive；传输协议不携带 Canvas/Rive 私有细节，保留换渲染器的空间。

## 投屏和 HDMI 要分清

当前推荐链路：Agent → WebSocket → RK 原生程序 → RK 系统画面 → scrcpy → 电脑。scrcpy 是观察和调试工具，不负责生成表情；其官方支持 USB/TCP/IP，并可限制分辨率、帧率或关闭音频。[scrcpy](https://github.com/Genymobile/scrcpy)

HDMI 到货后先确认系统显示拓扑：

- **HDMI 就是主屏输出或系统镜像**：直接显示现有全屏 Activity；不必为了使用 HDMI 强行引入 Presentation。
- **HDMI 是可用独立副屏**：用 DisplayManager/Presentation 将同一个表情 View 放到目标显示器，处理拔插及显示器配置变化。Presentation 的目标 Context、取消规则来自 [Android 官方文档](https://developer.android.com/reference/android/app/Presentation)。

因此线到后预计复用表情核心和网络层，但不能承诺“只插线无需适配”：主副屏、方向、分辨率、密度、EDID、黑边及固件 HDMI 策略都要现场验证。无 HDMI 时默认显示是否可捕获、RK 硬件编码器是否可供 scrcpy 使用，也尚未在本次验证。

## 实施与验收建议

1. 只读复核系统版本/ABI、ADB、显示器列表、无 HDMI 时屏幕尺寸、硬件加速及 scrcpy 编码能力；不先替换厂家 AIUI 服务或固件。
2. 独立 APK 实现离线六状态和可调参数，验证连续切换、同状态去重、旋转/Activity 重建及后台恢复。
3. 接 WebSocket，验证首连快照、Agent 重启、网络断开/恢复、过期、畸形包、旧连接迟到和快速状态切换。
4. 接真实播放 BEGIN/COMPLETED 与打断事件；分别测 Agent 事件到 RK 应用、RK 应用到本机绘制、投屏观察延迟。首版不把 TTS 合成事件当实际播放，也不宣称音素同步。
5. 长时间运行并观察 AIUI 摄像头/语音共存时的帧时间、内存趋势、CPU、温度和重连次数。HDMI 到货后再测拔插、分辨率/方向、开机恢复与真实声画同步。

开机自启、常亮、隐藏导航栏、专用设备模式及进程恢复必须按当前固件权限决定；不能把普通 APK 的 Activity 或后台 Service 当作永远不会被系统结束。应先验证部署方式，再决定是否需要厂家系统集成。

## GrokBot：已核实的公开实现与证据边界

调研日期：2026-11-06。用户所称 Grokbot 暂按 Grok Bot 动画角色理解；尚无用户提供的确切产品链接。本次未获得官方应用源码或本机官方安装包，不能断言官方内部渲染框架。以下仅对公开项目自己的实现作事实结论；非官方拆解报告不视为官方技术证据。

- [nasawz/GrokBot](https://github.com/nasawz/GrokBot) 是公开 Flutter 控件，README 明确使用 CustomPaint；[控件源码](https://github.com/nasawz/GrokBot/blob/master/lib/src/grokbot.dart) 可核实状态、gaze、turn、springFrequency、眨眼和生命周期接口。不能因为仓库同名就认定官方应用使用 Flutter。
- [iduu/grokbot-animation 架构](https://github.com/iduu/grokbot-animation/blob/main/ARCHITECTURE.md) 明确自己的运行时使用无框架 JavaScript ESM + SVG，分开时钟、物理、状态行为、几何和渲染。该项目 README 自述为非官方研究，并说明参考几何数据来源；不作为官方产品的实现证明。
- [引擎源码](https://github.com/iduu/grokbot-animation/blob/main/component/grok-bot-engine.js) 可核实 requestAnimationFrame 驱动、相同状态去重，以及切换表情前从当前插值轮廓计算新的起点。[几何源码](https://github.com/iduu/grokbot-animation/blob/main/component/runtime/geometry.js) 的 lerpRing 对对应轮廓点插值；[物理源码](https://github.com/iduu/grokbot-animation/blob/main/component/runtime/physics-system.js) 对弹簧状态作分步积分。

对本项目的建议：借鉴参数化轮廓、独立眨眼/视线通道、可中断连续过渡、时间驱动的设计，用自己的双眼微笑脸几何和六种业务状态在原生 Android Canvas 实现。轮廓点插值要求端点数量及语义对应一致；简单脸先使用圆角矩形与贝塞尔嘴线，确有自由形变需求时再增加轮廓数据。业务状态数量与视觉表情数量不必一一对应，一个 listening 可包含多次自然眨眼和注视变化。

这属于选型建议，尚未实现或在 RK 实机测量。参考工程的角色数据不直接纳入本项目。

## 历史：指定参考 bloub 后的选型调整（已被后续选择替代）

2026-11-06 用户明确指定 [jeremy-prt/bloub](https://github.com/jeremy-prt/bloub) 为参考，后续以此项目为主要动画架构参考，前文其他 GrokBot 项目仅保留为调研背景。bloub 是非官方视觉复现，不据此推定官方应用技术。

### 保留的技术

保留 Kotlin、原生 View/Canvas、系统帧调度、OkHttp WebSocket，以及 AgentRuntime 决定六状态、RK 本地动画的分工。bloub 的 Vue/TypeScript/SVG 是其网页实现；其动画核心不依赖 Vue 或内部时钟，因此没有必须把安卓端换成 WebView、Flutter 或 Rive 的理由。此结论是本项目工程选择。[bloub README](https://github.com/jeremy-prt/bloub/blob/main/README.md)、[核心源码](https://github.com/jeremy-prt/bloub/blob/main/src/bot/engine.ts)

### 需要具体化的动画设计

1. **确定性时间采样优先**：状态、视线等变更带本地单调时间；在固定的变更记录和种子下，`sample(t)` 不推进业务或随机状态，同一时间重复采样得到同一姿态。采样不自行读网络或系统时钟；外层帧调度传时间。bloub 的引擎存在显式 setter，并非完全没有状态，纯度指固定输入历史下的采样。[引擎源码](https://github.com/jeremy-prt/bloub/blob/main/src/bot/engine.ts)
2. **缓动作为默认**：采用有明确持续时间、无过冲的缓动，不预设全局弹簧引擎；弹性仅在确有需要的局部动作加入。bloub 架构明确主要转场用 ease-out，弹簧式效果只在局部使用。此前其他参考工程的弹簧方案不应混称为 bloub 的实现。[架构](https://github.com/jeremy-prt/bloub/blob/main/docs/architecture.md)
3. **连续打断**：连续切换发生在过渡中时，捕获当前合成姿态作为新过渡起点。我们的双眼微笑脸可先统一从当前姿态过渡；若后续加入移动粒子等装饰，再区分旧动画继续运行和冻结起点，避免装饰在整个过渡中僵住。[转场实现](https://github.com/jeremy-prt/bloub/blob/main/src/bot/engine.ts)
4. **视线独立于表情**：表情控制眼睛形状；外部目标控制注视方向，二者在核心统一合成。有人脸注视目标时降低自动游移，目标失效后平滑回到自然视线。不能让模型状态切换重置注视目标。[Look 和 setLook](https://github.com/jeremy-prt/bloub/blob/main/src/bot/engine.ts)
5. **姿态与绘图分离**：Kotlin 核心输出数值形式 FacePose/FaceFrame，Canvas 将其转成 Path/Matrix；无需仿照 SVG 输出字符串。双眼和嘴部优先用归一化几何，若将来增加整体形态变化再考虑对应轮廓采样。

### 不应直接搬入的细节

- bloub 的 `face.ts` 用固定种子预生成约 900 秒范围内的自动眨眼时刻，blinkLid 查询这张表；照搬后该时间范围结束就没有后续自动眨眼。机器人需无限期、确定性地生成后续时间段的眨眼安排，并验证分段边界连续，不能只把 900 改成一个更大的常数。[face.ts](https://github.com/jeremy-prt/bloub/blob/main/src/bot/face.ts)
- 球形身体、径向轮廓、遮罩眼洞、轨道和形态纠偏表服务于 bloub 的角色造型。我们当前是黑底白色双眼和嘴部，不需要为了参考它增加这些功能；以后改变角色造型时再单独选用。[架构](https://github.com/jeremy-prt/bloub/blob/main/docs/architecture.md)
- 参考项目的视觉状态不替换本项目六种业务状态。RK 本地为六状态定义自己的动画节奏；idle/listening 可有多种轻微变化，不要求协议增加表情 ID。

### 具体实施顺序

先实现可注入时间和种子的纯 Kotlin 动画核心，搭配 Canvas 离线六状态和 scrcpy；验证固定时刻采样一致、快速连续切换、超过 15 分钟及更长时间的眨眼、注视目标更新和可见性恢复。随后接网络快照/TTL/重连，再接 Agent 的真实事件。该顺序与现有架构兼容，暂不更换运行框架，不引入 bloub 作为安卓运行依赖。

本节为源码核查后的设计建议；尚未移植代码或实机验证。


## 当前主要参考：Bible Strong Avatar Lab（2026-11-06）

用户将主要参考更换为 [smontlouis/bible-strong-avatar-lab](https://github.com/smontlouis/bible-strong-avatar-lab)。此前 bloub 的造型与具体算法不再作为实现要求，通用的连续过渡、时间注入与长期运行要求保留。

### 核查结果

- Studio 是 React/TypeScript 编辑器，Motion 处理高频值，SVG 绘制角色；支持基础外观、表情预设、动画步骤和便携 `.avatar.json` 导出。[README](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/README.md)
- avatar-core 不依赖 React、DOM、Motion 或浏览器存储；负责定义校验、语义查找、播放与场景输出。播放推进使用单调时间与可注入随机源，返回路径、可见性和颜色。[core README](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-core/README.md)
- avatar-web 是 DOM 渲染器，使用同一 core；React 集成与 web 集成并不等于 Android 原生运行时。[web README](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-web/README.md)
- 根仓库、core、web 的 package.json 均标注 AGPL-3.0-only，不能沿用前一参考项目的 MIT 结论。[根包](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/package.json)、[core](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-core/package.json)、[web](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-web/package.json)

### 本项目调整

采用 Avatar / Expression / Animation / Playback 分层：基础外观单独保存；表情保存相对基础脸的参数；动画配置表情步骤、过渡、保持与播放方式；播放器维护进度。借鉴该领域划分，具体数据结构由本项目独立定义。[参考领域约定](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/CONTEXT.md)

业务六状态到本地动画的映射独立于视觉预设。idle/listening/thinking/speaking/working/error 不改名；视觉侧可配置多个预设组成一个循环。对配置检查版本、范围、引用完整性和缺失动画回退，加载失败时仍能用内置基础脸显示。

原生 Kotlin/Canvas、网络快照和恢复机制保持。此前纯时间采样的说法需细化：本项目可使用显式 PlaybackState + advance(state, time, random) 计算下一播放状态，再由 render 输出姿态；不要求直接照搬 bloub 的 sample(t) API。帧时间与随机源可注入、绘图不改业务状态仍是验收要求。

当前仅借鉴编辑与运行分离、相对表情和数据驱动动画，不声明兼容上游 `.avatar.json`，不引入上游源码/素材/依赖。嘴部为自有参数扩展，不假设上游现成支持。若明确需要原样使用 Studio 导出：WebView + 本地打包 avatar-web/core 可作为单独候选，与原生适配比较；需验证实际 WebView 版本、离线资源、进程恢复、渲染性能与动画抢占。尚未选择或验证这条路线。

本次只更新文档，未安装 APK、未部署编辑器、未在 RK 上验收。

## RK3588S 性能风险分析（2026-11-06）

结论为源码静态分析，尚无本板帧率、WebView版本、可用内存、温度或并发负载测量：不能保证 60fps，也没有证据证明单角色播放超出板端能力。当前主方案仍是借鉴分层、原生 Canvas 自行实现；因此参考工程完整 Studio 的体积不等于我们 RK 程序的负载。

完整 Studio 留在开发电脑用于设计；若未来直接复用网页播放器，只部署本地 avatar-web/core 与一个角色定义，不部署 React 编辑器、导出面板和编辑辅助功能。core 与 web 可脱离 Studio 使用有[官方 README](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-web/README.md)支持。

### 已核查成本

- web 预创建 SVG 节点，每帧更新属性；不是每帧重新挂载整个 DOM。播放状态驱动 requestAnimationFrame，暂停/停止可撤销回调。路径与颜色仍每帧写入，JS 几何、字符串分配、浏览器绘制均有成本。[web 源码](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-web/src/index.ts)
- 几何支持不同成本的主形体；附加节点要逐帧投影及求轮廓。简单脸不必启用复杂形体或附加节点。[geometry](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-core/src/geometry.ts)
- 当前 scene 调用未传 includeWire:false，geometry 默认生成 wirePaths，而 web 的 paint 不消费线框。实际复用时可先关闭这项无用计算；收益须实测，不预报百分比。[scene](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-core/src/scene.ts)、[geometry](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-core/src/geometry.ts)、[web](https://github.com/smontlouis/bible-strong-avatar-lab/blob/main/packages/avatar-web/src/index.ts)

### 建议部署约束与验收

单角色、固定外观、仅必要视线/眨眼/嘴形；先以实际屏幕分辨率、稳定30fps为基线，再评估60fps。六个状态代表可选配置，不意味着同时渲染六个角色。WebView候选需锁定运行时与资源，处理后台暂停、不可见停止绘制；不能把GPU存在当作JS计算自动获加速。降低像素数主要影响绘制/合成，不一定降低固定采样的几何计算成本。

对相同画面分别测：表情单独运行；表情+AIUI摄像头/ASR/TTS；再加scrcpy；最后HDMI。这样区分动画抖动与投屏编码/传输延迟。每档至少观察30分钟，候选通过后补2小时持续运行与断网/重连/频繁切换。

记录帧间隔P95/P99、CPU/内存趋势、温度/降频、状态到画面延迟与音频中断。30fps周期约33.3ms，动画CPU工作宜留明显余量；具体门槛在原型测量后确定，不把仅JS函数耗时当作完整显示时间。原生Canvas也需要同样验收，但可直接绘制少量几何并复用缓冲，避免通用三维投影与SVG字符串链路。

推荐仍保留原生Canvas正式基线；如果用户需要Studio导出结果原样播放，再单独做精简WebView原型，以测量决定是否采用，不因静态分析直接重写或部署运行时。


## 实施落点：本地三维投影播放器（2026-11-06）

用户明确要求按 Bible Strong 的三维曲面投影方法实现，并以 logs/Expressions/l.jpg 为基础脸。因此本次实施选择 WebView 加本地 JS/SVG，替代此前原生 Canvas 基线；Android 外壳只管理生命周期和本地资源。实现不依赖上游代码、素材或运行时，不带编辑器，也不声明兼容其导出文件。

几何点位于三维椭球面，采用单位四元数旋转、法向可见性裁剪和透视投影。眼睛用固定少量圆角轮廓点，嘴部为曲面上的有厚度曲线；不计算编辑线框与附加部件。接口及开发工具见 [显示接口](display-interface.md)、[显示程序](../display/README.md)。独立参数支持六状态、眨眼、注视、连续中断和循环。

本次已在RK上安装开发APK，确认Android12、WebView95.0.4638.74、1920×1080。真实C++离线端点收到持续presentation.applied回执；一次5秒采样记录151次绘制提交。此计数不是屏幕扫描帧率，也不是压力测试。此前三种选型讨论仍作为历史分析，不能将本次实现描述为已使用Canvas或上游avatar-web。
