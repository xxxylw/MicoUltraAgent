# 依赖与分发

更新日期：2026-10-30。所有项目第三方库均保存在 vendor/，可随项目离线交付。不依赖相邻仓库、.deps 缓存、Python 虚拟环境、在线包管理器或系统开发包。

## 依赖内容

| 目录 | 版本 | 形式 |
| --- | --- | --- |
| vendor/boost | 1.74.0 | 头文件 |
| vendor/json | 3.10.5 | 头文件 |
| vendor/fmt | 8.1.1 | header-only |
| vendor/spdlog | 1.9.2 | header-only，使用同一份 fmt |
| vendor/openssl | 3.0.2，Ubuntu 包补丁版本见 manifest | 头文件、libssl.a、libcrypto.a |
| vendor/zlib | 1.2.11，Ubuntu 包补丁版本见 manifest | 头文件、libz.a |
| vendor/asio | 1.18.1 | AMR 的 standalone Asio 头文件 |
| vendor/eigen | 3.4.0 | RDK 公共模型接口需要的头文件 |
| vendor/rdk | 2.1 | 公开头文件、libflexiv_rdk.a、匹配的原生 .so 依赖 |
| vendor/amr | 1.0.0 | 公开头文件、libflexiv_amr.a |

RDK 与 AMR 不含 SDK 实现 src/。JSON 等 header-only 库本身需要通过头文件提供实现。每个包都有 VERSION 与 LICENSE，来源、固定提交及构建配置记录在 vendor/manifest.json。SDK 原生共享依赖使用随包匹配版本，不能只替换其中一部分。

当前预编译包面向 Ubuntu 22.04 x86_64/aarch64，目标系统仍需匹配的 glibc、libstdc++、libgcc 与 Linux loader。真实 HTTPS 使用系统 CA 证书。编译需要 CMake 和 C++ 编译器，自动测试另需 Python 3 与 OpenSSL 命令行工具；这些工具和基础系统运行时不是项目第三方库。

## 离线构建

```bash
bash scripts/bootstrap-deps.sh
cmake -S . -B build/default -DCMAKE_CXX_COMPILER=/usr/bin/g++-12 \
  -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build/default --parallel 2
ctest --test-dir build/default --output-on-failure

bash scripts/bootstrap-robot-sdk.sh
cmake --build build/native --parallel 2
ctest --test-dir build/native --output-on-failure
```

bootstrap-deps.sh 只校验 vendor/ 的版本与 SHA256；bootstrap-robot-sdk.sh 在校验后打开两个 SDK 构建开关，不下载或编译 SDK。生产构建可直接 CMake configure 并关闭 BUILD_TESTING，不需要 Python。

CMake 中的 imported target 使用 vendor 内的相对布局，不通过 find_package 寻找项目库，也不接受工作区外的 SDK 覆盖路径。Threads 等系统基础接口仍由工具链提供。

## 运行包（不含业务源码）

```bash
cmake --install build/native --prefix build/distribution/native-linux-x86_64
```

生成的 CLI 运行包包含：

```text
native-linux-x86_64/
├── bin/micoultra-agent
├── lib/                       # RDK 所需原生共享库
├── config/example.json
└── share/micoultra/vendor/     # 依赖版本、来源与许可证
```

运行包不安装业务 src/、公共开发头文件、静态开发库或本机 config/local.json。应用的运行库路径使用 $ORIGIN，相对于程序查找 lib/，无需设置指向开发机的 LD_LIBRARY_PATH。完整的项目编译包仍需携带 vendor/；如果只交付运行包则无需携带头文件。

以上为 CLI 运行包；Web 联调服务仍在项目 web/ 中，可通过 --executable 指定该运行包的程序。完整 Web 产品安装与 systemd 部署另行整理，不混入当前依赖迁移。

## 校验与更新

```bash
python3 scripts/verify-vendor.py
```

校验覆盖每个有效载荷文件的 SHA256，并拒绝缺失、额外、损坏、版本不匹配或越界路径。CMake 也检查必需文件和版本，缺少 vendor 包时直接失败，不悄悄使用系统或其他仓库的库。

vendor 中的二进制已从 Git 忽略规则中豁免，随项目提交；不要把 .git、构建目录、虚拟环境或私密配置一起复制进去。旧 .deps 与 build/legacy 仅作本机历史缓存，不属于分发必需内容。

依赖更新是显式维护操作：保留来源与版本，替换完整匹配包，更新 SHA256SUMS，再完成两种构建、原生链接、离线回归和目录迁移验证。完整许可证位于各包及 vendor/licenses、vendor/rdk/licenses；本项目自身的授权方式没有在本次操作中变更。

## 本次验证

- 普通构建与全套 CTest 16/16 通过，包含 45 个对话用例、新增 vendor 完整性和运行包迁移回归。
- 原生 RDK/AMR 构建成功；robot_executor、cli_contract、web_panel、vendor_integrity、runtime_distribution 5/5 通过。
- 仅将 CMakeLists.txt、src、include、internal、config/example.json 与 vendor 复制到 /tmp 的独立目录，关闭测试后重新完成原生构建。该目录没有 .deps、相邻 SDK 仓库或虚拟环境；编译/链接参数没有原工作区路径。
- 从该独立构建安装 CLI 包，移到带空格的新目录后，清除 LD_LIBRARY_PATH/LD_PRELOAD，帮助、配置检查、离线运行和 ldd 均通过。RDK 共享库从包内 lib 加载，OpenSSL/zlib/fmt 无额外系统共享库依赖；未发起真实模型请求或运动。
- 运行包不含业务 src、静态开发库或本机配置。已生成 build/distribution/micoultra-agent-linux-x86_64.tar.gz（约 13MiB），验证摘要在同目录 verification.json。
- 这些是本机独立目录与运行包迁移验证，尚未在另一台物理机器验收。

最终检查：编译依赖文件未引用系统的 Boost/JSON/fmt/spdlog/OpenSSL/zlib/Asio/Eigen 头文件；Web 已以 vendor 原生程序重启，语音/视觉 ready=true，JPEG 预览 HTTP 200。Git 对 vendor 关闭行尾转换，保持校验字节不变；所有静态/共享库均纳入版本管理。


## 双端源码与发布

GitHub私有仓库xxxylw/MicoUltraAgent共同维护上位机和RK表情源码，目录分工见[双端代码组织](directory-layout.md#双端代码与远端仓库)。上位机运行包按本页cmake --install生成；RK独立APK由scripts/build-expression-apk.sh生成。所有产物以同一Git提交构建，可以在同一个Release下分别提供Linux运行包与APK，并记录display协议版本。

源码推送保留当前vendor离线依赖与完整提交历史。APK、构建目录、Android SDK、scrcpy工具、调试签名及运行日志继续留在忽略目录；机器私有配置由部署环境保管。发布产物另行生成和上传，不混入源码提交。


### 无界面启动的播放恢复

C++ Agent自身负责启动/语音重连恢复，不依赖Python Web、ADB、scrcpy或网页按钮。对于已核查的六麦厂家固件，在设备配置中设置tts.recovery=reset并启用LLM，Agent连接成功后清理旧播放器、等待引擎就绪，再接受唤醒。过程不发出测试语音，不补播旧回答；异常限频重试。复位会短暂重启语音/视频采集，部署健康检查应分别等待Agent就绪与新鲜图像。

当前仅验证ControlService1.29/UARTService1.27/六麦AIUIService1.3.0.fcacca0d（SDK6.8.0002.0042）。默认manual保护未核查固件；不能只复制reset配置就宣称另一种固件兼容。每套设备需要唯一控制者，避免厂家Demo或第二个Agent同时提交TTS。没有改变systemd安装尚待完善的状态；本次验证是进程重启及真实通信服务重启，不等同整机断电冷启动。依据见[播放恢复核查](aiui-playback-research.md#2026-11-06当前固件的启动自动恢复)。


## GitHub CI与Release

工作流在.github/workflows中。CI由push分支、pull_request及手动触发运行；单纯本地git commit不会调用GitHub。检查内容：Ubuntu22.04/GCC11的amd64与arm64原生RDK+AMR构建、21项CTest、Node语法、DEB提取运行、在一次性GitHub runner中实际安装及切换systemd服务、Android调试APK构建。不会连接开发RK、调用真实模型或驱动机器人。

Release由v* tag触发，要求tag等于v加VERSION；也可gh workflow run release.yml --ref 对应tag重试。构建与CI复用，全部通过后使用固定密钥签署非调试APK，检查公开证书指纹，再生成SHA256SUMS、release-manifest.json与INSTALL.md。产物全部准备好后才公开草稿Release，带连字符的版本标记prerelease。已公开版本不自动覆盖；构建失败不发布。

当前统一发布为v0.3.0-alpha.1，提供Ubuntu22.04 amd64/arm64 DEB与Android APK。VERSION管理双端版本，display/android/VERSION_CODE显式递增，显示协议仍为1；具体安装及回退见[安装说明](install.md)。DEB包含配套动态库和独立C++自启服务，以及互斥的Web维护服务；不需要先完成Web独立管理接口改造即可避免双Agent。

发布签名在GitHub Actions Secrets中加密保存：MICO_ANDROID_KEYSTORE_B64、MICO_ANDROID_STORE_PASSWORD、MICO_ANDROID_KEY_ALIAS。公开证书指纹保存在display/android/release-cert.sha256，不含私钥。本机私有备份位于被Git忽略的.deps/release-signing目录（目录0700、文件0600），应由设备维护者另行安全备份；重新生成不同密钥会破坏后续APK覆盖升级。不得把密钥、密码或本机config/local.json上传为Release附件。

本地构建示例：python3 scripts/package-linux.py --build build/native-gcc11；MICO_APK_MODE=release配合签名环境变量运行scripts/build-expression-apk.sh。生产发布使用Actions从对应提交构建的产物，本机验证产物不混入正式Release。GitHub工作流事件及Secrets依据[官方事件说明](https://docs.github.com/en/actions/reference/workflows-and-actions/events-that-trigger-workflows)与[Secrets说明](https://docs.github.com/en/actions/how-tos/write-workflows/choose-what-workflows-do/use-secrets)，APK签名依据[官方apksigner说明](https://developer.android.com/tools/apksigner)。


### ARM64构建

vendor同时包含linux-x86_64和linux-aarch64库，CMake根据CMAKE_SYSTEM_PROCESSOR选择；ARM64原生Ubuntu22.04同样使用GCC11并打开MICO_WITH_RDK/MICO_WITH_AMR。package-linux.py从构建缓存读取目标架构，分别生成amd64或arm64 DEB；DEB测试检查程序与每个配套共享库的ELF架构，防止混包。GitHub Linux矩阵使用ubuntu-22.04和ubuntu-22.04-arm，执行相同测试与安装检查，见[GitHub runner官方列表](https://docs.github.com/en/actions/reference/runners/github-hosted-runners)。依赖来源与ARM64构建参数记录在vendor/manifest.json；部署仍需实际ARM64硬件验收。
