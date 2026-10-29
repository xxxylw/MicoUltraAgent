# 多步工具查询：源码核查与最小接入建议

2026-10-29。仅研究与方案，本次未实现工具代码，也未调用真实模型或板端。DeepSeek Harness 核查版本为 `f3803c96974ad4a94195fb97e5c637e9c2a3afe3`。

## DeepSeek Harness 实际做法

一个用户轮次 turn 可以包含多个模型步骤 step：模型返回工具调用，应用执行并保存结果，再请求模型；没有工具调用时通常结束。因此既能一次提出多个查询，也能读取第一个结果后决定第二个查询，不必预先写死查询顺序。

源码中 `step()` 在流完成后组装 assistant 消息、提取 tool-call：无调用返回 completed，有调用交给工具批处理器；若工具没有主动结束轮次，返回 null，让 `turn()` 继续下一 step。turn-stopping 扩展仍可注入后续消息，因此“无工具”不是整个框架唯一的终止条件。见 [agent.ts 第 344–400 行及 584–601 行](https://github.com/deepseek-ai/deepseek-harness/blob/f3803c96974ad4a94195fb97e5c637e9c2a3afe3/packages/core/agent-loop/src/agent.ts#L344-L400)。

流式数据同时送入消息组装器和 UI 帧事件；工具执行等流完整后开始。取消信号贯穿模型与工具；中断已展示文字可保留。这是通用 UI 行为，并非语音播报策略。见 [assistant-stream.ts](https://github.com/deepseek-ai/deepseek-harness/blob/f3803c96974ad4a94195fb97e5c637e9c2a3afe3/packages/core/agent-loop/src/assistant-stream.ts#L58-L72) 与 [agent.ts](https://github.com/deepseek-ai/deepseek-harness/blob/f3803c96974ad4a94195fb97e5c637e9c2a3afe3/packages/core/agent-loop/src/agent.ts#L494-L539)。

工具批次支持并发安全分类和独占屏障。并发上限默认 10，设 1 可串行；这不限制整个轮次的查询次数。README 明确指出没有内建 turn budget，需要生命周期扩展取消失控轮次。见 [批处理源码](https://github.com/deepseek-ai/deepseek-harness/blob/f3803c96974ad4a94195fb97e5c637e9c2a3afe3/packages/core/tools/src/batch.ts) 与 [配置和限制说明](https://github.com/deepseek-ai/deepseek-harness/blob/f3803c96974ad4a94195fb97e5c637e9c2a3afe3/packages/core/agent-loop/README.md)。

## 百炼协议依据

官方示例同样循环处理 assistant.tool_calls，将每个结果以 `role=tool`、对应 `tool_call_id` 回填，再调用模型，直到不再返回工具调用。流式参数需按 index 拼完整后解析；最终回答请求可用 `tool_choice=none` 禁用工具。当前模型系列在官方支持清单内，实际选定模型仍需集成验证。见 [百炼 Function Calling](https://help.aliyun.com/zh/model-studio/qwen-function-calling)。

## 本项目建议：借用循环，不移植框架

沿用 [现有设计](context-and-tools-design.md)，继续使用 C++、Asio、ModelClient、AgentRuntime 和 ConversationContext。无需引入 Node 运行时、插件系统、会话事件存储或并发工具调度器。

首版只提供本机真实可见的只读查询，可从 `get_device_status` 开始；需要区分查询目的时再增加 `get_face_status`。结果带采样时刻、来源、连接代次和数据年龄；人脸只代表检测结果，不据此断言身份或持续发声；播放器 unknown 如实返回。尚未接入的舵机/RDK 状态不暴露成可用工具。

```text
用户 Final，建立一个 turn_id
  → 模型提出查询
  → 校验完整调用，串行读取状态
  → 追加 assistant.tool_calls 与所有对应 tool 结果
  → 同一 turn_id 的下一 step，可再查询
  → 不需再查时生成答案，交给原有短句/TTS 队列
```

建议每轮最多 3 次实际工具执行、最多 4 次带工具模型请求，另允许 1 次禁用工具的收尾请求；整轮沿用 60 秒总截止时间，不能每个 step 重置总时限。预算耗尽时不执行更多工具，为该批所有调用回填明确错误，再禁用工具收尾。取消使旧轮次结果失效；串行本地状态读取无需阻塞工作线程，未来外部 I/O 再用异步超时。

语音场景需要额外约束：工具阶段正文先缓冲，不把“我先查一下”、参数或推理送入 TTS。有工具则执行并续轮；没有工具可直接使用缓冲答案，但会失去首字流式播报。若必须保留最终答案的完整流式播报，可让查询阶段决定结束后，再发一次无工具回答请求；多一次模型往返是明确的延迟代价。唤醒招呼本来不需要工具，继续直接流式回答。上述策略是本项目建议，不是 Harness 自带的语音能力。

最小代码范围：ModelClient 增加 tools/tool_choice 和完整调用事件；AgentRuntime 增加 step、预算、只读分发与回填；ConversationContext 保留同一轮的完整调用关系；Web 展示查询过程与最终正文。验收应覆盖分片、多调用、多步骤依赖、非法参数、预算耗尽及取消后旧结果隔离，并单独记录真实百炼与硬件结果。
