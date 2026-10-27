# 阶段三联调面板

在仓库根目录启动：

```bash
cmake --build build-gcc12 --parallel 2
python3 web/server.py
```

打开 <http://127.0.0.1:8765/>。Python 只依赖标准库，不需要 npm 或 pip 安装。

启动前退出其他连接板子的 C++ 程序和 Python 探针。服务只监听本机回环地址，并启动唯一的 `micoultra-agent --web-stdio` 子进程；多个浏览器页面共享它，不会各自连接板子。关闭网页不会停止服务，终端 Ctrl+C 会停止网页服务和子进程。

板端地址或程序路径变化时：

```bash
python3 web/server.py --host 10.42.0.50 --port 8765 \
  --executable build-gcc12/micoultra-agent
```

`--board-port`、`--video-port` 分别配置板端控制和图像端口。`--offline` 用于无板端环境检查页面，不生成假数据。

## 页面内容

- 左侧：真实 JPEG 连续画面、最新人脸框、track_id 与中心偏差。保持原图方向，不镜像；超过 500ms 的人脸结果不画框，超过 1.5 秒的图像清除。
- 图像没有可用的板端帧号，叠框只采用同一视频连接代次且接收时间相差不超过 350ms 的最近检测结果。不是严格逐帧对齐，快速移动时仍可能出现偏差。
- 右侧：ASR Partial 原地更新；Final 按会话去重，显示板端结束或本地 500ms 空闲结束。刷新恢复最近最多 100 条结果/状态记录。
- 手动播报：发送文字或 stop，经原 C++ 客户端执行，显示命令提交、ACK 和合成状态。它们不能证明真正起播/播完。
- “听到起播”“听到结束”“用户插话”记录人工观察标记，包含人工反应和网页请求延迟，不代表精确声学测量。
- LLM 区域明确标记未接入，不生成固定或模拟回答。

## 数据与实现

AiuiClient → AiuiEventDispatcher → 本地 StdioBridge → Python → 浏览器。

C++ 标准输出为本地 IPC 包：4 字节大端 JSON 长度、4 字节大端 JPEG 长度、UTF-8 JSON、可选 JPEG 原始字节。标准输入接收每行一个 JSON 的手动命令。板端二进制协议保持不变。输出队列限制为 128 项/约 12MiB；图像最多约 10fps 且输出繁忙时跳过，优先控制事件，避免慢网页阻塞板端 ACK。

Python 连续消费管道，内存只保留最新图像及有界事件记录。页面通过 SSE 接收状态、通过 HTTP 刷新图像和提交命令。图像未写入日志，原始方向与识别文字均来自实机。

日志位于 `logs/stage3-web-日期-时间.jsonl`（C++ 诊断）及同名 `-events.jsonl`（完整人脸/ASR/TTS/人工标记）。可能包含识别文字，均被 Git 忽略。

## 自动验证

```bash
ctest --test-dir build-gcc12 --output-on-failure
```

web_panel 使用本机模拟板端验证真实 C++ IPC、HTTP/SSE、图像字节、ASR、人脸、TTS/stop 单次命令、非法输入和断连。模拟图像只验证字节传输，不是摄像头验收。

可选浏览器测试需要 `websockets` Python 包和隔离的 Chrome 调试实例：

```bash
google-chrome --headless=new --no-sandbox --disable-gpu \
  --remote-debugging-port=9227 --user-data-dir=/tmp/micoultra-web-test about:blank
# 另一个终端，使用已安装 websockets 的 Python：
python3 web/test_browser.py --debug-port 9227
```

此检查需要面板已连接真实摄像头。它验证真实 JPEG 显示、桌面/390px 布局、模拟 Partial/Final 去重与文本转义、模拟人脸框坐标与过期清除、断连按钮禁用。TTS/stop 请求在浏览器内拦截，不向真实板子播报。截图默认输出到 `/tmp/micoultra-web-checks/`，不提交仓库。
