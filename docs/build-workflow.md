# 构建、验证与重启

更新日期：2026-10-30。所有命令从 MICOUltraAgent 仓库根目录运行。当前统一使用 build/default、build/native；旧构建目录仅作为归档保留。

## 普通构建

```bash
bash scripts/bootstrap-deps.sh
cmake -S . -B build/default \
  -DCMAKE_CXX_COMPILER=/usr/bin/g++-12 \
  -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build/default --parallel 2
ctest --test-dir build/default --output-on-failure
```

普通构建支持语音、模型、工具与模拟 RobotExecutor，不链接原生机器人 SDK。修改 .cpp 或头文件后必须重新 build；保存源码不会改变正在运行的程序。

## 原生机器人构建

```bash
bash scripts/bootstrap-robot-sdk.sh
cmake --build build/native --parallel 2
ctest --test-dir build/native --output-on-failure
```

依赖脚本离线校验 vendor/ 后配置 build/native，直接链接 vendor/rdk 与 vendor/amr 的预编译库；不再编译 AMR SDK 或访问相邻仓库。库版本与二进制分发见 [分发指南](distribution.md)。原生构建不等于已启用运动；本机 robot.mode 默认禁用。

## 运行与检查

```bash
./build/default/micoultra-agent --help
./build/default/micoultra-agent --config config/example.json --check-config
./build/default/micoultra-agent --config config/example.json --offline --run-for-ms 1000
python3 web/server.py
```

Web 默认使用 build/default/micoultra-agent。需要原生 SDK 时明确指定：

```bash
python3 web/server.py --executable build/native/micoultra-agent
```

配置与密钥继续放在被忽略的 config/local.json；服务重启才重新读取配置。源码和构建输出目录迁移不改变现有配置文件。

## 定向验证

根 CMake 构建业务库和应用；tests/CMakeLists.txt 定义测试目标。测试可执行文件在 build/default/tests/ 或 build/native/tests/ 中，推荐通过 CTest 调用，不硬编码测试二进制位置：

```bash
ctest --test-dir build/default -R '^(agent_dialogue|web_panel)$' --output-on-failure
ctest --test-dir build/native -R '^(robot_executor|tools)$' --output-on-failure
```

这些自动测试使用本机模拟服务，不调用真实模型或驱动真实机器人。可选浏览器检查需要本地面板与隔离 Chrome 调试端口：

```bash
/usr/bin/python3 tests/test_browser.py --debug-port 9227 --skip-screenshots
/usr/bin/python3 tests/test_stream_recovery.py
```

## 更新运行中的 Web

构建不会替换已经运行的进程。先查看当前面板并正常退出，然后启动需要的构建版本：

```bash
ps -eo pid,args | rg 'web/server.py|micoultra-agent'
```

对已核对的面板 PID 发送 SIGTERM，等待其子进程退出后再启动，保持单一板端客户端。不要将 Python 面板进程与 C++ 子进程当成两套可独立并行的板端客户端。

重新打开 http://127.0.0.1:8765/，按启动提示确认播放空闲后再唤醒。更新静态页面后需刷新浏览器。

## 旧构建与本机工具故障

CMake 缓存包含绝对路径，不能移动旧目录后直接继续构建。迁移后使用新路径重新 configure；build/legacy 下的旧产物仅供回溯。历史验证记录保留原始路径。

本机曾发生编译器/汇编器或链接工具自身崩溃。遇到明确的 internal compiler error 或工具 Segmentation fault 时，可使用此前通过的方式固定 CPU、串行并关闭调试信息：

```bash
taskset -c 8 cmake --build build/default --parallel 1 -- \
  'CXX_FLAGS=-g0 -std=c++20 -Wall -Wextra -Wpedantic -Wconversion'
```

原生版将上述路径替换为 build/native。普通源码错误应直接修复，不能当成环境故障；构建失败后不能拿旧程序的测试结果宣称新代码通过。


## 日常增量编译

依赖已随 vendor 提供：RDK、AMR、OpenSSL、zlib 使用预编译库，日常 build 直接链接，不编译这些库的源码。Boost、JSON、fmt、spdlog 等以头文件方式使用，会随受影响的项目编译单元处理，因此修改公共头文件仍可能使多个业务文件重新编译。

修改代码后直接运行 cmake --build build/native --parallel 2（普通版用 build/default）。不必删除 build、重新引导依赖或拉取 SDK。首次构建、编译选项变更或依赖升级会增加工作量；只有后续明确引入源码形式的第三方 CMake target 才涉及第三方源码编译。

### 2026-11-02：知识库版本的本机构建

本机 GCC 12 在多个编译单元末尾持续出现 internal compiler error / Segmentation fault，固定 CPU、串行和关闭调试信息后仍复现。另建 GCC 11 原生构建目录，不覆盖旧产物：

```bash
cmake -S . -B build/native-gcc11 \
  -DCMAKE_CXX_COMPILER=/usr/bin/g++-11 -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=ON -DMICO_WITH_RDK=ON -DMICO_WITH_AMR=ON
cmake --build build/native-gcc11 --parallel 2
python3 web/server.py --executable build/native-gcc11/micoultra-agent
```

这不是依赖升级；仍链接同一 vendor 原生 SDK。知识库版 Web 使用上述程序，修改后按该目录增量构建和重启。不要用尚未成功构建的 build/native 旧程序读取新增配置。


## RK表情构建与回归（2026-11-06）

Android开发APK独立于CMake，运行 bash scripts/build-expression-apk.sh；SDK与JDK路径、独立安装与scrcpy命令见[显示程序](../display/README.md)。APK仅打包本地几何播放器，不打包上游编辑器。

本次C++采用build/native-gcc11，固定CPU2、串行并用 -g0 -O0 避开本机编译器内部崩溃，最终构建成功。完整21项回归通过；收尾的显示接口/故障隔离、动画和对话四项定向回归通过。可用 ctest --test-dir build/native-gcc11 -R 'presentation_facts|expression_engine|display_transport|agent_dialogue' --output-on-failure 复核，不连接真实模型或运动设备。
