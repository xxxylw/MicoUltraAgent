# MICOUltraAgent

MICOUltra 机器人头部的语音交互与动作调度项目。讯飞 AIUI 板负责拾音、唤醒、ASR 和 TTS；上位机负责 LLM 调用、本地知识检索、头部动作和 Flexiv RDK plan 执行。

更新日期：2026-11-06。当前版本由[VERSION](VERSION)管理。安装包与CI见[分发指南](docs/distribution.md#github-ci与releasev030-alpha1起)和[安装说明](docs/install.md)。阶段一、二已完成，基础实机通过；阶段三、四进行中；阶段六已开始 RDK/AMR 执行层，实机待验。百炼 C++ 流式调用、唤醒招呼和可信上下文已验证；已接入有界多步工具循环与六个只读状态工具、按需图片工具及结束对话工具，验证状态见阶段四记录。真实语音分句播报、打断自动接续已实现、待实机验收；RK 表情已实现独立 APK 与显示快照通道，真实语音同步和长期验收待完成；舵机驱动仍待接入。

当前硬件基线：厂家 LubanCat circle6 六麦版 AIUIService/ControlService 已安装，实际引擎为 `1.1.0_mic6_40x60_fcacca0d`，SDK 为 `6.8.0002.0042`，`aiui_ver=3`。用户已确认 ASR 恢复、聆小糖切换、Web完整对话及基础AEC/打断恢复成功；当前本机 TTS 音量 10、语速 60，RK 系统媒体音量 10/15。Web 已接回真实语音和视频，机器人动作仍禁用。最新验收边界及下一步见[当前基线与下一步](docs/current-status.md)。

项目约定：**代码与代码注释使用英文，README 和 docs 使用中文。**

TTS 发音人与合成参数通过配置文件的 tts 设置；修改后重启程序即可，无需重新编译。例如：

```json
"tts": {
  "vcn": "x5_lingxiaotang_flow",
  "volume": 10,
  "speed": 60,
  "recovery": "reset"
}
```

`recovery=reset` 在已核查的六麦厂家固件上启用启动/重连自动恢复，无需Web确认；会复位语音引擎并丢弃旧播报。省略时为兼容手动模式。不同固件需先验证，见[播放恢复核查](docs/aiui-playback-research.md#2026-11-06当前固件的启动自动恢复)。

vcn 为空时沿用板端默认发音人，speed/volume 为 0～100 的整数，未配置时为 50。聆小糖属于极速超拟人发音人，要求匹配的 SDK、服务链路和应用激活；上位机传参不代表板端已经支持该音色。详见 [TTS 参数核查](docs/aiui-interface-research.md#2026-10-30tts-发音人与语速参数)。

## 构建与运行

构建环境为 Ubuntu 22.04 amd64，需要 GCC、CMake；Python 3 用于依赖校验、测试与本地 Web。项目库的头文件、静态库和原生共享依赖均随 vendor/ 分发，构建不需要安装系统开发库或访问相邻仓库。

```bash
cd ~/workspace/MICOUltraAgent
bash scripts/bootstrap-deps.sh
cmake -S . -B build/default -DCMAKE_CXX_COMPILER=/usr/bin/g++-12 -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build/default --parallel 2
ctest --test-dir build/default --output-on-failure
```

依赖脚本离线校验 vendor/ 的版本和 SHA256，不下载依赖、不需要 sudo。固定版本、来源与分发方式见 [vendor 说明](vendor/README.md) 和 [分发指南](docs/distribution.md)。

```bash
./build/default/micoultra-agent --help
./build/default/micoultra-agent --config config/example.json --check-config
./build/default/micoultra-agent --config config/example.json --offline --run-for-ms 1000
./build/default/micoultra-agent --config config/example.json
```

最后一条持续运行，按 Ctrl+C 或发送 SIGTERM 退出。配置优先级为默认值、显式 JSON 文件、命令行覆盖。日志以 JSON Lines 输出到 stderr。host 当前接受 IPv4/IPv6 地址，不接受域名。不带 --offline 时默认连接板端，接收 ASR 与人脸数据；--images off 默认只交付人脸元数据，混合通道中的图像仍读取并 ACK 后丢弃。

修改已有 C++ 代码后的编译、测试与重启步骤见 [构建操作说明](docs/build-workflow.md)。

## 阶段三网页联调

```bash
python3 web/server.py
```

打开 http://127.0.0.1:8765/，显示真实摄像头、人脸框和 ASR Partial/Final，可手动播报与停止。启动前关闭其他板端客户端。默认使用本次已构建的 build/default/micoultra-agent；详见 [web/README](web/README.md)。基础画面、识别及出声已实机确认；阶段三其他能力仍在验证，见 [阶段三记录](docs/stage3-validation.md)。

## 阶段四对话开发

C++ 已接入可配置的百炼 HTTPS/SSE 流式客户端、唤醒/取消和短句队列，真实模型链路已验证，物理播放边界仍待验收。统一配置为 `config/local.json`（已忽略），从 `config/example.json` 复制并填写 Base URL、模型和密钥，将 `llm.enabled` 开启后运行 `python3 web/server.py`。`--check-config` 不打印密钥。详细交互、播放未知状态的人工确认和验证限制见 [web/README](web/README.md#阶段四语音对话开发中) 与[阶段四记录](docs/stage4-validation.md)。

## 按需视觉

系统提示词通过 `agent.system_prompt` 配置，默认以非夕 MICO Ultra 本体第一视角交流。唤醒别名包括“米可”，可说“你好米可”。

Web 不再提供摄像头权限开关，模型默认可按需调用摄像头工具。普通问题只发送文字；模型判断需要视觉证据并调用 get_camera_image 后，才通过工具结果提供提问时的 JPEG。同一问题保持同图，下一问题不带旧图片；图片不写入应用日志或长期历史。配置和验证边界见 [按需视觉说明](docs/vision-input.md)。

## 文档入口

- [开发实施指南](docs/development-guide.md)：实施顺序、阶段状态与验收条件。
- [C++ 架构设计](docs/cpp-architecture.md)：模块分工、线程、流式语音和动作规则。
- [阶段二运行与验证](docs/stage2-validation.md)：监听、TTS、图像开关、人脸偏差与测试结果。
- [接口核查记录](docs/aiui-interface-research.md)：讯飞官方能力依据和硬件待验证项。
- [说话人跟随](docs/speaker-following.md)：人脸数据、目标关联、头部朝向控制与验证计划。
- [状态与屏幕表情](docs/expression-presentation.md)：Agent/任务状态、呈现仲裁、RK 动画与显示通信。
- [开发约定](AGENTS.md)：后续代码生成入口。

产品参考：[头部交互需求](https://flexivrobotics.feishu.cn/docx/RYIPdBtcgo2Q9HxGAkpcqHBunEc)，本次读取 revision 341 的相关正文与表情表；嵌入多维表格尚未获读取权限。该文档仅作为状态与表情参考，不引入固定回复或命令处理规则。

## 版本管理

本目录是独立 Git 仓库，分支为 `main`，远端 `origin` 为私有仓库 [xxxylw/MicoUltraAgent](https://github.com/xxxylw/MicoUltraAgent)。上位机与 RK 源码放在同一个仓库，按运行端划分目录；具体分工见[双端代码组织](docs/directory-layout.md#双端代码与远端仓库)。提交身份为 `qiruihuang <qirui.huang@flexiv.com>`，仅作用于本仓库。

跟踪源码、vendor 固定依赖包、测试、示例配置、构建脚本和文档；忽略旧 .deps 缓存、构建产物、日志、Python 缓存与私密配置。每次完成并验证修改后，使用 `git status`、`git diff` 检查，再提交为本地开发检查点。本地提交保存开发检查点；使用 `git push origin main` 同步到远端。源码版本共同管理，上位机运行包和 RK APK 分别构建、部署。

## 目标行为

机器人结合背景 prompt 与本地资料回答问题，资料包括 MICOUltra 产品定位、功能、Flexiv 公司背景及演示说明。“产品定位”和实时空间定位分别处理，后者需要定位系统工具。

工具支持点头、摇头、状态查询和允许调用的 Flexiv plan。用户口述 plan 名称或别名后，上位机匹配真实名称，询问确认，复核机器人条件，再执行一次。反馈区分指令受理、开始、完成、停止、失败和状态未知。

事实回答、确认问题及状态解释由 LLM 生成，首次工具查询前按用户要求由程序播报一次“我看看。”，上位机提供真实状态并管理执行校验。AgentRuntime 合并状态，计算表情后通过 DisplayClient 交给 RK Android 端 ExpressionRenderer；表情不等待模型，也不意味着每次状态变化都出声。首版按 logs/Expressions/l.jpg 的黑底、白色圆角双眼和微笑脸，以 Android WebView 加载本地三维曲面投影/SVG 播放器，实现眨眼、注视与连续过渡。主要参考 [Bible Strong Avatar Lab](https://github.com/smontlouis/bible-strong-avatar-lab) 的角色、表情预设与动画序列分层，采用本项目自己的六状态映射与 Android 渲染；当前未引入其代码或运行时依赖。构建、APK安装和预览见 [显示程序](display/README.md)，协议见 [显示接口](docs/display-interface.md)。

表情协议仅使用 **idle、listening、thinking、speaking、working、error** 六种状态，内部任务与连接状态不扩展为新表情。实施顺序为阶段二接人脸数据、阶段三验证说话人关联、阶段四接屏幕表情、阶段六实现实体头部跟踪与动作仲裁、阶段七整机联调，详见实施指南。

本地检索可以配合云端 LLM，但发送给模型的资料片段会离开本机。密钥放在环境变量或被忽略的本地配置中。

## 运行架构

采用 C++20、CMake 和 Boost.Asio，命名空间为 `flexiv::micoultra`。参考 `workspace/flexiv_amr_sdk` 的 I/O runner、网络、编解码与业务解析分层，保留当前 Boost.Asio 依赖。

一份 `io_context` 由 `IoContextRunner` 的专用线程运行；各 I/O 模块共享执行上下文。会话状态在同一 executor 上修改；阻塞式模型调用、检索和 RDK 按需使用独立、有界的工作队列。RDK 线程独占机器人访问，核心不依赖 ROS。

第一版统一模块为 Runtime、IoContextRunner、AiuiClient、ModelClient、AgentRuntime、KnowledgeBase、RobotExecutor 和 DisplayClient。动作确认、短句队列与表情决策保留在 AgentRuntime 内部；知识库保留为独立模块。完整清单和接口归属见架构文档。

```mermaid
flowchart TD
    User[用户语音] --> Board[讯飞板：唤醒与 ASR]
    Board --> Link[AiuiClient]
    Link --> Agent[AgentRuntime]
    Agent --> Model[LLM API]
    Agent <--> Knowledge[KnowledgeBase：本地知识库]
    Model --> Agent
    Agent --> Executor[RobotExecutor：头部与 RDK]
    Executor --> Agent
    Agent --> Link
    Link --> Board
    Board --> Speaker[扬声器]
    Agent --> DisplayClient[DisplayClient]
    DisplayClient --> Display[RK ExpressionRenderer 与屏幕]
```

## 硬件验证记录

Ubuntu 通过 `enp0s31f6` 共享 Wi-Fi 网络，NetworkManager 配置名为 `MICOUltra-Shared`。电脑地址 `10.42.0.1/24`，DHCP 地址池 `10.42.0.10–254`。开发板 MAC 为 `06:87:28:6c:75:cc`，最近观察到的 IP 为 `10.42.0.50`。

开发板使用动态租约，重连通常沿用原地址，但尚未绑定固定租约。测试前重新检查，或使用 `--host` 指定实际地址。

Python 探针已验证：

- `10.42.0.50:19199` TCP 连接和协议握手 ACK。
- TTS 指令 ACK、合成开始、合成结束 `error:0`，且用户确认扬声器出声。
- `iat` 增量、`apd`、`rpl/rg` 修正及 `ls:true`，曾识别出完整的“你好”。
- 板子同时返回自身 `nlp` 回答，后续需明确回答路径，避免双重回复。
- 9090 人脸通道重试成功：JPEG 尺寸 1432×1228，持续收到 0x0b 元数据和有效人脸框、faceIndex、wakeup；说话人与跟踪 ID 的关联及机械跟随仍待验证，详见说话人跟随文档。

设备上报 AIUI `6.6.0001.0046`、`wakeup_mode:mmsp`，空闲时 `cae_mode:sleep`。ASR 前曾收到带人脸编号的 VAD 事件。单独出现 `server disconnected` 不足以证明断网，应结合唤醒和会话生命周期判断。

C++ 已读到真实人脸框和偏差，TTS 出声已由用户确认，ASR 最终结果已返回；用户确认识别与原话一致，且本次拔插后持续收数据；连接真正关闭后自动重连的离线测试已通过，详情见阶段二记录。2026-10-27 用户实机确认连续 TTS 会覆盖旧播报、stop 可使声音停止；曾观察插话时 ASR 混入设备播报内容，后续用户确认当前 AEC 及播放中识别基础体验正常；多条件和量化验证待补。可靠播放结束、TTS 文本流追加，以及关闭默认回答后的独立 ASR/TTS 仍待验证。

## Python 硬件探针（早期联调参照）

```bash
python scripts/aiui_probe.py --host 10.42.0.50 --seconds 60
python scripts/aiui_probe.py --host 10.42.0.50 --seconds 30 --tts 'Hello. This is a voice test.'
```

探针支持协议帧、TCP 分包、校验、握手重试、ACK、事件去重与 GZIP，打印原始事件，握手后只发送一次 TTS。它是早期联调工具，正式 C++ 客户端现已负责 ASR 最终文本合并及自动重连；同一板端一次只运行一个客户端。合成结束不直接代表扬声器播放结束。

## 目录

```text
MICOUltraAgent/
├── CMakeLists.txt
├── README.md
├── AGENTS.md
├── src/                    # C++ 实现与 main.cpp 入口
├── include/micoultra/      # 公共头文件
├── internal/               # 私有头文件：协议、Web IPC、事件日志
├── tests/                  # 测试 CMake、C++/Python 测试及样本
├── docs/                   # 设计、实施与验证记录
├── scripts/                # 依赖引导与硬件探针
├── config/                 # 示例与被忽略的本机配置
├── web/                    # 网页资源与本地面板服务
├── display/                # 本地三维表情播放器、角色配置与Android外壳
├── vendor/                 # 固定第三方头文件、SDK 二进制、版本和许可证
└── build/                  # 被忽略的普通、原生构建与旧产物归档
```

目录职责与迁移说明见 [文件组织](docs/directory-layout.md)。

## 待确认事项

确认板型、声卡、固件开发包、ASR/TTS 授权及联网要求、功放回采接线和关闭默认回答的方式。真实动作前需明确头部协议、限位、RDK 版本、机器人连接配置及允许执行的 plan。模型接入需确定服务商、模型和认证方式；知识问答需提供认可的产品与公司资料。


## RDK 程序与 AMR 导航

已接入 RobotExecutor 和六个机器人工具：状态、程序清单、站点清单、程序执行请求、站点导航请求及停止。动作先询问目标并等待用户明确确认，确认只消费一次；RDK 与 AMR 共享运动许可，准备/运行/停止期间互斥。导航不检查机械臂姿态，只复核任务与实际运动状态。

默认 `robot.mode=disabled`，不连接实机、不暴露机器人工具。先使用 simulated 模式验证；native 需要匹配的 SDK 和实际目标白名单。构建、配置、实施步骤和验收见 [执行层文档](docs/robot-executor-implementation.md)。


## 本地产品知识库

已实现独立 KnowledgeBase 和 search_knowledge 工具，首批资料位于 knowledge/content/，按公司、产品、项目和应用案例分类。knowledge/README.md 为入口，维护规范、来源台账与变更记录独立保存；知识正文直接收录事实，来源使用名称，不含超链接。覆盖非夕、Enlight、MICO 系列和本项目 Mico Ultra 双臂轮式结构，保留官方及项目确认来源。配置、更新方法和验证见 [知识库说明](docs/knowledge-base.md)，资料依据见 [来源核查](docs/knowledge-sources.md)。本地检索后只把命中片段送入本轮云端模型上下文。
