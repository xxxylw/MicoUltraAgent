# 提问时附带摄像头图片

当前实现通过百炼 OpenAI 兼容接口，将问题文字和一张 JPEG 放入同一条 user 消息。官方列出 qwen3.8-flash 支持图片输入；真实账号、接入地址和模型对本项目图片请求的结果仍需单独验收。[模型能力](https://platform.qianwenai.com/docs/developer-guides/getting-started/vision-models)、[图片 Base64 输入格式](https://help.aliyun.com/zh/model-studio/vision)。

## 开关与操作

默认关闭。Web 聊天区新增“提问时附带摄像头图片（发送至模型）”复选框，启用后先正常唤醒，等待招呼播完，再说问题。唤醒招呼不带图，普通 Partial 和未被处理的 Final 也不会提交图片。

复选框通过本地 set_vision 命令更新 C++ Agent 的偏好，不发起模型请求，不操作板端。它仅对后续新问题生效；当前问题已选定的快照保持不变。该运行时开关不自动写入 config/local.json，服务重启后恢复配置值。

启动默认值及边界由统一配置控制：

```json
"vision": {
  "enabled": false,
  "max_frame_age_ms": 1500,
  "max_image_bytes": 524288
}
```

max_frame_age_ms 允许 100–5000，max_image_bytes 允许 1024–2097152。CLI 中 enabled=true 会启用本地图片交付，要求视频通道开启；Web 本来就启用了图片交付。配置本身不验证任意模型是否支持图片，开启前应选用支持图片及所需工具调用的模型。

## 选帧与请求

1. 仅在开启时，AgentRuntime 接收并保留最新的一张有界 JPEG；校验板端格式、尺寸、字节数和 JPEG 起止标记，不做图像解码或身份识别。
2. Runtime 在收到 ASR Final 时冻结当时的最新图片指针，然后 post 对话处理；图片字节不随每次 post 深拷贝。
3. 只对真正提交的问题检查视频连接代次和图片年龄。默认超过 1.5 秒、无帧、断连、超限或格式不支持时不附图，继续发文字；question_image.attached=false 及原因会给模型和 Web。
4. 通过 Base64 data URL 将文字和图片组装为 user.content 数组：text 加 image_url，不需要把本机 HTTP 摄像头地址暴露给模型。
5. 同一问题的工具续轮、无工具收尾与一次格式纠正沿用同一图片；后续实时新帧不会替换该问题中的图。每次续轮请求仍包含同一图片，并非连续视频上传。

这是“收到 ASR Final 时最近已收到的帧”，不是音频结束时刻与相机曝光的严格同步帧；板端延迟、ASR 结束等待和网络都会影响其与现场动作的时间差。Web 显示提问时的帧龄和是否附图。

## 模块与存储

- AiuiClient 的 ImageFrame 增加 steady_clock 接收时间，沿用原 epoch。
- Runtime 为图片订阅一个不发事件的缓存更新回调；ASR 事件 post 时携带冻结的 shared_ptr。板端帧借用只在回调内有效，Agent 自己保存有界副本。
- AgentRuntime 负责开关、缓存、选帧与编码；只在提交问题时编码，未增加图像工作线程或新顶层模块。
- ConversationContext::Begin 将本轮图片放入 provider 消息；Continue 更新运行事实并保持该图片，Finish/取消释放本轮消息。长期历史仍只保存文字问答。
- ModelClient 沿用现有 HTTPS/SSE 传输多模态 messages，不另建上传接口。

图片不写入应用日志或长期对话历史；Web 原有预览与当前问题都需要内存中的图片。vision.snapshot 和 context.snapshot 只含尺寸、字节数、连接代次、帧龄和附图状态，不含 Base64。默认 512KiB 以内的副本与编码是有界 CPU 工作；该路径不 resize 或重新压缩 JPEG，过大的图片直接省略。新增的测试 JPEG 是本地生成的 2×2 单色合成图，不是现场摄像头画面。

开启后，图片会随问题发送给所配置的模型服务；后续工具回合也可能重发同一图。关闭只影响后续问题，已经发出的当前问题图片无法撤回。

## 验证边界

本机模拟测试检查开关、真实 JPEG 的 Base64 解码一致性、旧帧/超大帧省略、重新开启需新帧、同轮图片固定、文字历史不保留图片、Web 布尔命令和未启用时纯文本。测试结果见 stage4-validation.md。本机协议测试不能证明实际百炼账号已接受图片，或者模型看图结论正确；真实识别须用户开启后现场验证。
