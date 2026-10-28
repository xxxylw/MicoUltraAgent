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
- 画面下方显示全部有效人脸 ID、最新 VAD faceId、原始 VAD 状态及匹配结果。绿框为检测人脸，黄框为最近 2 秒内 VAD faceId 唯一匹配的人脸；不是持续发声判定。无匹配、数据过期、连接中断或旧控制连接代次不高亮。刷新快照保留 VAD 的实际年龄，不把旧语音当成新事件。该功能仅用于阶段三诊断，不控制头部，也不补出板端未检测的人脸。
- 右侧：ASR Partial 原地更新；Final 按会话去重，显示板端结束或本地 500ms 空闲结束。刷新恢复最近最多 100 条结果/状态记录。
- 手动播报：Enter 发送并清空输入框，Shift+Enter 换行，中文输入法选字不触发发送；HTTP 提交失败且尚未输入新文字时恢复原文。发送文字或 stop，经原 C++ 客户端执行，显示命令提交、ACK 和合成状态。它们不能证明真正起播/播完。
- “听到起播”“听到结束”“用户插话”记录人工观察标记，包含人工反应和网页请求延迟，不代表精确声学测量。
- LLM 区域明确标记未接入，不生成固定或模拟回答。

## 数据与实现

AiuiClient → AiuiEventDispatcher → 本地 StdioBridge → Python → 浏览器。

C++ 标准输出为本地 IPC 包：4 字节大端 JSON 长度、4 字节大端 JPEG 长度、UTF-8 JSON、可选 JPEG 原始字节。标准输入接收每行一个 JSON 的手动命令。板端二进制协议保持不变。输出队列限制为 128 项/约 12MiB；图像最多约 10fps 且输出繁忙时跳过，优先控制事件，避免慢网页阻塞板端 ACK。

Python 连续消费管道，内存只保留最新图像及按条数/字节双重限制的事件记录。页面通过 SSE 接收状态、通过 HTTP 刷新图像和提交命令。图像未写入日志，原始方向与识别文字均来自实机。

当前日志固定为 `logs/stage3-web-runtime.jsonl`（C++ 诊断）和 `logs/stage3-web-runtime-events.jsonl`（人脸/ASR/TTS/人工标记）。每类最多 5MiB × 4 个文件（当前文件加 .1/.2/.3），合计最多约 40MiB；跨重启继续轮转，不新增时间戳文件。旧版已有的时间戳日志保留，不自动删除。日志可能包含识别文字，均被 Git 忽略。

缓存策略：

| 数据 | 上限 | 满时行为 |
| --- | --- | --- |
| JPEG | 最新 1 帧，单帧不超过 8MiB | 新帧覆盖旧帧，不录制视频 |
| 服务端事件 | 512 条且 JSON 载荷不超过 2MiB | 丢弃最旧事件，慢浏览器恢复快照 |
| 服务端历史 | 100 条且 JSON 载荷不超过 1MiB | 丢弃最旧记录 |
| 浏览器 | 100 条对话、80 条时间线、最新画面 | 移除最旧记录并释放旧图像 Object URL |
| 每类日志写队列 | 128 条且不超过 1MiB，单条不超过 256KiB | 不阻塞接收线程，计数并丢弃新日志 |

日志由独立后台线程轮转，C++ stderr 由独立读取线程持续消费，避免磁盘慢时阻塞板端 I/O。`/api/state` 的 `storage` 提供队列长度、日志丢弃/写入错误计数与容量上限。字节限制按 UTF-8 序列化载荷计算，不包含 Python 对象开销。

网页对话不是长期数据库，服务重启后内存历史清空；需要追溯时查看尚未被轮转覆盖的 JSONL。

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

此检查需要面板已连接真实摄像头。它验证真实 JPEG 显示、桌面/390px 布局、模拟 Partial/Final 去重与文本转义、模拟 SVG 人脸框坐标与过期清除、断连按钮禁用。TTS/stop 请求在浏览器内拦截，不向真实板子播报。截图默认输出到 `/tmp/micoultra-web-checks/`，不提交仓库。

## 刷新恢复与稳定性

JPEG 通过原生 img 显示，SVG 叠加人脸框，不逐帧重建 Canvas 或创建 ImageBitmap。每次图像请求/解码最多等待约 1.8 秒，错误和重复帧响应也及时释放；刷新调度放在 finally，临时失败后自动继续。独立 250ms 检查负责清除超过 1.5 秒的旧画面，避免请求卡住时一直显示 LIVE。

后台标签暂停图像轮询并关闭事件连接，返回前台后重连获取快照。事件通道有心跳，超过 6.5 秒无事件会重新连接；HTTP 命令等待上限 4 秒，命令反馈等待上限 10 秒，不自动重放播报。

可复现的挂起恢复回归（须与其他浏览器测试顺序执行，避免切换前台触发后台暂停）：

```bash
python3 web/test_stream_recovery.py
```

该测试在隔离 Chrome 中挂起一次 JPEG 请求，验证图像自动恢复，再持续检查 Object URL 最多 2 个、DOM 记录有界和帧进度。它不代表已完成数小时真实浏览器稳定性验收。
