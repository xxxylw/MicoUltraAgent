# 文件组织

2026-10-30。项目命名空间和公共 include 前缀仍为 `flexiv::micoultra` 与 `micoultra/`。

| 路径 | 内容 |
| --- | --- |
| CMakeLists.txt | 核心库、应用程序、依赖和 SDK 构建开关；通过 add_subdirectory(tests) 引入测试 |
| src/ | C++ 实现，应用入口 src/main.cpp；子目录对应内部协议与 Web IPC 实现 |
| include/micoultra/ | 公共模块头文件，由 micoultra_core 向调用方公开 |
| internal/ | 私有头文件；只供核心实现和确有需要的测试使用，不公开传播 |
| tests/ | tests/CMakeLists.txt、C++/Python 测试、fixtures 与手动浏览器回归；不依赖当前工作目录 |
| scripts/ | 依赖引导脚本、硬件探针等辅助工具 |
| config/ | 示例 JSON；本机私密配置继续被 Git 忽略 |
| web/ | 页面、样式、JavaScript、本地 Python 服务与日志实现 |
| display/ | 本地三维投影/SVG播放器、角色参数、Android外壳及独立部署说明 |
| docs/ | 架构、构建、开发阶段、实施及验收记录 |
| vendor/ | 纳入版本管理的固定第三方头文件、SDK 二进制、运行依赖、版本、许可证和校验清单 |
| .deps/ | 可再生开发工具缓存；C++依赖仍用vendor，Android SDK与scrcpy仅作本地构建/投屏工具，不随应用分发 |
| build/default/ | 不链接机器人 SDK 的普通构建 |
| build/native/ | 启用 RDK/AMR SDK 的原生构建 |
| build/legacy/ | 迁移前的构建归档，包括旧 AMR SDK 中间产物；CMake 缓存含旧绝对路径，不应继续构建 |

vendor/ 同时容纳头文件库和预编译 SDK 包；RDK/AMR 不携带实现源码。有独立使用示例时才建立 examples/，不预先建立空目录。当前没有替项目选择开源协议，因此没有新增 LICENSE。

## 双端代码与远端仓库

远端为私有仓库 [xxxylw/MicoUltraAgent](https://github.com/xxxylw/MicoUltraAgent)，默认分支main。一个仓库管理上位机与RK端，按运行位置区分源码，同一次协议变更可以包含两端实现与验证记录。现有根CMake、脚本和文档路径继续使用。

```text
MICOUltraAgent/
├── src/、include/、internal/    # 上位机：C++ Agent、设备连接、显示通信
├── web/                        # 上位机：语音/视频联调面板
├── display/
│   ├── renderer/               # RK：本地JS/SVG三维投影、动画、角色参数
│   ├── android/                # RK：Android Manifest和Java WebView外壳
│   └── README.md               # APK构建、安装、投屏与联调
├── config/example.json         # 共享配置样例
├── knowledge/                  # 上位机知识库
├── tests/                      # C++、协议、浏览器及RK检查
├── scripts/                    # 上位机构建、APK构建、部署辅助与投屏
├── docs/                       # 跨端协议、架构、当前状态与验收
└── vendor/                     # 当前固定离线依赖及许可证
```

| 内容 | 版本管理方式 |
| --- | --- |
| Agent、Web、RK渲染器、Android外壳 | 同一main分支，按功能提交，可一起修改和回退 |
| 跨端接口 | display-interface.md及DisplayClient公开头文件；RK只消费语义快照 |
| 第三方依赖 | 当前vendor固定包、manifest和校验清单随仓库保留 |
| 电脑配置与设备地址/令牌 | config/local.json留在部署机器，仓库保存example.json |
| RK已安装程序 | APK是部署结果，源码入口是display/；包名com.flexiv.mico.expression |
| 上位机程序与APK制品 | build目录生成；正式交付使用同一Git提交构建并在Release分别附文件 |
| 原始日志、SDK构建工具、调试签名 | logs、.deps、build保持本机忽略，源码推送范围由.gitignore控制 |

新机器获取与构建入口：

```bash
git clone https://github.com/xxxylw/MicoUltraAgent.git MICOUltraAgent
cd MICOUltraAgent
```

上位机按[构建工作流](build-workflow.md)编译C++并启动Web；RK APK按[显示程序](../display/README.md)构建和安装。同一仓库不要求两端部署在同一机器，也不要求每次APK参数修改都重启上位机。

发布时用同一个Git tag/commit标识一套兼容版本，并分别记录协议版本、上位机运行包和APK版本。厂商AIUI/ControlService保持外部设备基线，当前仓库维护自己的Agent与表情APK；设备原始系统镜像和厂商安装包沿既有资料库管理。

## 本次迁移

- apps/main.cpp → src/main.cpp。
- src/aiui/channel.hpp、protocol.hpp → internal/aiui/。
- src/web/stdio_bridge.hpp → internal/web/。
- src/aiui_event_logger.hpp → internal/aiui_event_logger.hpp。
- web 下的四个测试脚本移到 tests/；HTTP 联调测试改名为 test_web_server.py。
- 根 CMake 的测试定义移到 tests/CMakeLists.txt，测试可执行文件位于对应构建目录的 tests/ 下；应用程序仍在构建目录根部。
- Web 默认程序为 build/default/micoultra-agent；使用原生版时显式传 --executable build/native/micoultra-agent。

新的构建目录重新配置，不移动或直接修改旧 CMakeCache.txt 来冒充可用构建。历史阶段记录中保留当时的目录和命令；当前操作以 [构建工作流](build-workflow.md) 为准。


## 验证记录

- build/default 全新配置和构建成功，CTest 14/14 通过（含 45 个对话用例）。
- build/amr-sdk 全新构建与安装成功；build/native 全新构建成功，robot_executor、cli_contract、web_panel 三组关键回归通过，确认 SDK 运行库与子进程路径正常。
- 两个迁移后的浏览器脚本均通过：聊天/任务/人脸与移动布局检查无 JS 异常；挂起一条图像请求后恢复，随后 15 秒帧号继续增长 103，Object URL 峰值 2。
- Python/Bash 语法、git diff --check 与 Markdown 本地链接检查通过；活动源码和使用说明中未残留旧目录引用，历史验证记录除外。
- Web 已使用 build/native/micoultra-agent 重启，语音与视觉 ready=true。机器人控制继续禁用，没有发起实机运动。
- 迁移前的 build、build-gcc12、build-native、build-amr-sdk、build-tools-gcc11 产物已保留在 build/legacy 对应目录；没有复用这些目录中的缓存构建新程序。
