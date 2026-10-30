# 按需调用摄像头图片工具

当前策略：每个新问题先只发送文字，模型判断需要视觉证据时调用 `get_camera_image`，下一次请求才通过工具结果提供一张 JPEG。已取消“开启后每个问题自动附图”的路径。

百炼支持 tool.content 的 text/image_url 内容数组及 Base64 Data URI，工具结果中的图片必须作为图片内容块，不能把 Base64 塞进普通 JSON 字符串。[官方 Function Calling 说明](https://help.aliyun.com/zh/model-studio/qwen-function-calling)。当前 qwen3.8-flash 支持图片输入，但实际账号的接口接受情况和识别效果仍须现场验证。[模型能力](https://platform.qianwenai.com/docs/developer-guides/getting-started/vision-models)。

## 问题与模型行为

- 问候、闲聊、日期、时间或普通知识问题：按文本和相关事实回答，不请求图片，不附加场景、外貌或人员描述。
- 物体、颜色、场景、可见文字等确需视觉的问题：调用 get_camera_image，基于工具返回的图片回答当前问题。
- 只问检测到几张人脸：也可使用 get_face_observation 的检测元数据，不能把跟踪 ID 解释为姓名或身份。
- 没有图片或工具不可用：明确无法确认画面，不从旧对话想象当前场景。

公共规则集中在 src/conversation_context.cpp 的 policy_，版本 mico-context-v5；用户人设仍在 agent.system_prompt。图片工具的说明、空对象参数 schema、校验与元数据查询位于 src/tools.cpp。工具 handler 通过注入的 ToolContext.camera_image 获取本轮图片，以 ToolResult.content 返回模型专用多模态内容；ToolResult.result 仅含可记录的元数据。

## 配置

Web 不再提供权限开关或 set_vision 命令，只显示本轮图片是否已提供。模型默认可以调用 get_camera_image；工具调用前不上传图片。

```json
"vision": {
  "enabled": true,
  "max_frame_age_ms": 1500,
  "max_image_bytes": 524288
}
```

vision.enabled 是启动配置，默认 true；不支持视觉的部署可设为 false。tools.enabled 仍需包含 get_camera_image（已加入默认与示例清单），视频通道关闭时不发布图片工具。

max_frame_age_ms 允许 100–5000，max_image_bytes 允许 1024–2097152。Web 自动接收本地图片供预览和快照；CLI 需要 --images on 或 video.receive_images=true 才能缓存图片。仅开启 vision 不改变 CLI 的图片交付设置，也不禁止纯语音运行。

## 数据流程

1. 开启权限时，AgentRuntime 只在本地缓存最新的一张有界 JPEG。
2. 收到问题的 ASR Final 时冻结最近图片，检查当前连接代次、帧龄和大小；无有效图片则记录 unavailable 原因。这个阶段不编码图片、不上传图片，首条 user.content 始终是文字。
3. 模型返回原生 get_camera_image 调用后，先校验工具、参数和预算。只在执行成功且本轮图片可用时进行 Base64 编码。
4. 对应 role=tool 消息包含 tool_call_id，content 数组包含 text 元数据和 image_url 图片。没有图片、非法参数、关闭权限或预算耗尽时只返回文本状态/错误。
5. 同一问题重复调用时返回 already_provided 元数据，不重复添加图片块；后续请求保留首次工具结果中的同一张图。当前模型上下文最多一个图像块，下一问题仍从纯文本开始。
6. 回答完整播完或被取消后释放本轮图片上下文，长期历史只保留文字问答。未调用工具的问题不会上传图片。

快照仍是收到 ASR Final 时最近已收到的帧，不是工具执行时持续采集，也不宣称与音频结束和相机曝光严格同步。同一问题中后来的实时画面不会替换快照。模型请求续轮可能重发同一个工具结果，属于同一问题的同图上下文，不是持续视频上传。

## 上限、日志和验证

工具共用单问题最多两轮和默认三次调用尝试；get_camera_image 不增加额外执行权限或外部 API。图片格式/大小和提问时新鲜度检查沿用原限制。ConversationContext 将工具交换限制为 64KiB 非图片内容加一张有界 JPEG Data URI，不因图片而放开普通工具文本上限。

vision.snapshot、tool.result、context.snapshot 只记录元数据，不包含图片/Base64；图片只出现在发送给模型的本轮工具消息中，不写应用日志或长期历史。关闭权限不会撤回已经发送的当前问题图片。

测试使用合成 2×2 JPEG 和本机模拟模型，检查开启权限但普通问题仍纯文本、首请求无图、工具结果可解码、关闭/非法参数不传图、重复调用不重复添加图片、换轮后不带旧图片及过期/超限处理。实际模型是否选择合适的工具以及回答是否自然仍需现场验收。
