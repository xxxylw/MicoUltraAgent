# 修改 C++ 后怎样构建和验证

本文对应当前已有的 `build-gcc12` 构建目录，Web 默认启动其中的 `micoultra-agent`。本文最初用于让用户自行构建 TTS 空格扩展。随后用户授权助手完成提问附图功能的构建、测试与重启；最新验证结果以 stage4-validation.md 为准，以下步骤仍适用于后续自行修改。

## 这次修改与预期结果

修改位置：`src/agent_runtime.cpp` 的 `SpeechText()`，在自动播报提交前清理每句话首尾、汉字左右的 ASCII 空格和 Tab。网页文字与模型历史保留原文；英文词间、分隔数字之间和英文标识符内部的空格保留。

| 模型原文 | 预期 TTS 文本 |
| --- | --- |
| 我现在能看到 1 个人。 | 我现在能看到1个人。 |
| 你好 我是 Mico | 你好我是Mico |
| 现在是 2026 年 10 月 29 日 | 现在是2026年10月29日 |
| 时间 15:30 | 时间15:30 |
| Hello world | Hello world |
| 版本 1.2.3，编号 AB 12，数字 1 2 | 版本1.2.3，编号AB 12，数字1 2 |

`tests/test_agent_dialogue.py` 新增了姓名、日期、时间和英文混合的载荷回归，并更新了编号前空格的预期。上述是空格规则预期；对应集成用例的最新验证结果见 stage4-validation.md。

## 1. 查看改动

```bash
cd ~/workspace/MICOUltraAgent
git diff -- src/agent_runtime.cpp tests/test_agent_dialogue.py
```

`.cpp` 是源码，保存文件不会改变现有可执行程序。`git diff` 查看本地未提交修改，不执行构建。

## 2. 增量构建

```bash
cmake --build build-gcc12 --parallel 2
```

CMake 会使用该目录已记录的编译器和依赖配置，编译有变化的 C++ 文件，更新 `micoultra_core` 静态库，再链接 `build-gcc12/micoultra-agent` 以及相关测试程序。日志通常依次出现 `Building CXX object`、`Linking`、`Built target micoultra-agent`；最后所有目标完成且命令返回 0 才表示本次构建成功。中间出现一个 `Built target` 不代表后续目标也一定成功。

这次只改已有源码和 Python 测试，使用上述命令即可。已有目录不必删除，依赖也不必重新下载。

首次创建构建目录时才需要先生成构建配置：

```bash
cmake -S . -B build-gcc12 \
  -DCMAKE_CXX_COMPILER=/usr/bin/g++-12 \
  -DCMAKE_BUILD_TYPE=Debug \
  -DBUILD_TESTING=ON
```

`-S .` 指源码目录，`-B build-gcc12` 指构建目录；`cmake --build` 才负责调用编译和链接。当前 Web 默认使用 `build-gcc12`，不要只更新另一个 `build/` 目录却继续运行旧程序。

## 3. 运行相关测试

构建成功后执行：

```bash
ctest --test-dir build-gcc12 -R '^agent_dialogue$' --output-on-failure
```

该测试组用真实 C++ 程序、本机模拟模型及模拟板端，检查实际发给 TTS 的字符串；不请求真实百炼，不向实体扬声器播报。预期显示 `100% tests passed`。若失败，保留完整输出，尤其是第一处 `FAIL` 或 `ERROR`。

需要验证整个工程时可执行：

```bash
ctest --test-dir build-gcc12 --output-on-failure
```

新增源码文件通常还要加入 `CMakeLists.txt`；本次没有新增 C++ 文件。Python 测试本身不用 C++ 编译，但它测试的是已构建的程序，所以先 build 再 test。

## 4. 重启 Web 和 C++ 子进程

构建不会自动更新已经运行的进程。若 Web 在自己的终端前台运行，按 Ctrl+C，等待退出，再启动：

```bash
python3 web/server.py --executable build-gcc12/micoultra-agent
```

如果旧服务是之前由助手启动的，先查看进程：

```bash
ps -eo pid,args | rg 'web/server.py|micoultra-agent'
```

确认对应项目的 `python3 web/server.py` PID 后，用 `kill -TERM 面板PID` 停止面板；不要把这行中的中文当成真实 PID。正常退出会一起关闭它拥有的 C++ 子进程。确认旧面板停止后再运行启动命令，保持一个板端客户端。

打开或刷新 http://127.0.0.1:8765/ 。重连后先按原流程确认设备静音/播放空闲，再唤醒 Mico 并提问。关闭浏览器页面不会停止后台服务。

## 5. 查看实际输入并确认听感

```bash
rg '"event":"speech.submitted"' logs/stage3-web-runtime.jsonl | tail -10
```

`model.done.text` 是模型原文；`speech.submitted.text` 是实际提交给 TTS 的文字。两者可不同，但只应涉及上述空格整理。听感仍需现场确认，测试通过只证明软件提交载荷符合预期。

确认构建、测试和现场结果后，再记录验证结果并保存本地提交。

## 当前机器的构建故障处理

本机此前出现过 GCC/汇编器的内部崩溃。如果遇到的是 `internal compiler error` 或编译工具自身的 Segmentation fault，可用此前成功过的方式重试：

```bash
taskset -c 8 cmake --build build-gcc12 --parallel 1 -- \
  'CXX_FLAGS=-g0 -std=c++20 -Wall -Wextra -Wpedantic -Wconversion'
```

这里固定本次构建 CPU、串行编译并关闭本次调试信息；不会修改系统编译器，也不代表已经查明崩溃根因。普通 `error:`（如类型错误、缺少符号）应先按代码错误排查，不能把所有编译失败归为环境问题。构建失败后不要用旧程序的测试结果当成本次修改通过。
