# RK Android 表情实现调研

调研日期：2026-11-06。本文是技术选型建议，未安装表情 APK，未进行本次板端性能、投屏或 HDMI 验证。Grokbot 的技术与来源辨析在后续章节补充。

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
