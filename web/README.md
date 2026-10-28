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

## 阶段四语音对话（开发中）

网页和 C++ 共用 `config/local.json`，也可用 `python3 web/server.py --config PATH` 指定同一配置。首次复制 `config/example.json`，填写 `llm.base_url`、`model`、`api_key`，将 `llm.enabled` 设为 true 后重启面板。真实密钥仅留在被忽略的本地文件中，`--check-config` 和启动日志只显示密钥是否配置，不打印密钥。未配置时保持原手动联调能力，不请求模型。

`agent.name` 默认 MICO；在 ASR Final 中匹配“你好＋名字”“Hi＋名字”“Hello＋名字”，忽略英文大小写、空格和常用标点。唤醒句仅唤醒/打断，整句剩余文字不作为提问；15 秒内下一条非空 Final 才作为问题，超时回到等待唤醒。Partial 只用于观察；文字空闲 Final 默认 700ms，由 `asr.text_idle_ms` 调整，这不是音频静默时长。回答期间普通 Final 不打断、不排队，包含唤醒短语的 Final 才取消旧轮次。

C++ ModelClient 使用 HTTPS、证书和主机名校验，通过 OpenAI 兼容协议流式接收文字；AgentRuntime 在句号、问号、感叹号、换行等完整边界入队，每次仅提交一句 TTS，已归属的播放 BEGIN/COMPLETED 驱动后续句。模型首句生成后可先播，后文继续生成，不逐 token 覆盖板端，也没有声称板端支持一次请求持续追加文字。Web 只显示事件，不负责对话策略。

**首版播放限制：** 初始化、断线、stop、打断或无法归属的播放回调均可能进入 unknown。由于当前播放器回调没有请求 ID，不能用 stop ACK、合成结束或固定等待时间证明播放空闲。联调时，先实际确认扬声器已静音，再点击“确认设备已静音 / 播放空闲”，然后重新唤醒、另说问题。该操作丢弃尚未提交的回答，不恢复旧队列；忙时拒绝确认。它是人工观察入口，不是协议级可靠栅栏。打断后自动无缝恢复播报仍待明确固件关联/停止语义，不能把本实现宣称为完整自然对话验收通过。

流式文字和最终回答显示在 LLM 区域；页面刷新可恢复当前模型文字与对话状态。当前不接收工具调用，结构化代码/JSON 输出停止播报；队列最多 32 句、单句最多 4000 UTF-8 字节、回答最多 32KiB，历史最多 6 轮且序列化不超过 32KiB。请求总时限默认 60 秒，播放器起播等待 10 秒、完成等待 120 秒；超时不自动重发。思考过程 `reasoning_content` 不播报。

离线端到端验证：`ctest --test-dir build-gcc12 -R agent_dialogue --output-on-failure`。测试使用临时本机 TLS/SSE 模型和模拟板端，不访问百炼、不触发真实播报。
