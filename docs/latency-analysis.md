# 语音响应时延核查

2026-11-03。保留 OpenAI 兼容协议。以下为日志中的板端事件时刻，不是外部麦克风测得的声学时刻。

## 本次现场记录

以进程启动后的 turn 5（ASR 文本为“介绍一下肥西”）为例，ASR Final 与模型步骤一均在 181128ms：

| 节点 | 相对 ASR Final | 说明 |
| --- | --- | --- |
| 完整工具调用开始执行 | 12273ms | search_knowledge；同时提交一次“我看看。” |
| 工具结果返回 | 12274ms | 本地检索约 1ms |
| 模型步骤二开始 | 12275ms | 回填检索结果 |
| 第一个正文增量 | 13937ms | 步骤二后 1662ms |
| 首个回答句子提交 TTS | 14339ms | 首段正文后 402ms |
| 首句播放 BEGIN | 14785ms | TTS 提交后 446ms |
| 模型全文完成 | 15397ms | 首句提交比全文完成早 1058ms |

主要等待发生在步骤一到完整工具调用之间。旧日志没有该步骤的 HTTP 首响应、reasoning_content 或工具首分片时刻，因此不能把 12.273 秒全部归因为模型思考、网络或参数生成。

turn 4（“你是谁”）无工具调用：首个正文在请求后 2073ms，首句提交在 2752ms，全文结束在 2756ms，播放 BEGIN 在 3446ms。回答包含多处逗号，但只有末尾一个句号，所以首句提交接近全文完成。当前分句仅使用句号、问号、感叹号、换行及既有英文句边界，逗号不切分；不是任意标点都会触发 TTS。没有把分句改成逐词或逗号切片，以免增加合成间隙和打断名称/数字。

## 已核对的流式链路

C++ model.delta 与 Python 事件日志的时间差保持稳定，未见攒全文后才通过 IPC。隔离 Chrome 在 model.done 之前显示“第一句。”，停顿后追加“第二句。”，浏览器检查通过、JS 异常为 0。新增真实 C++ -> IPC -> HTTP SSE 回归，模型在第一句后等待时，HTTP 客户端已经收到第一段；未复现 Web 必须等待全文的缺陷。不使用模拟通过结果替代用户现有页面的所有现场表现。

## 思考开关与后续观测

[百炼深度思考文档](https://docs.bailian.console.aliyun.com/zh/model-studio/deep-thinking)说明 qwen3.8-flash 默认开启思考；[兼容接口参数](https://help.aliyun.com/zh/model-studio/qwen-api-via-openai-chat-completions)提供 enable_thinking。此前本项目未发送此字段，因此存在思考阶段等待的可能。

新增可选 llm.enable_thinking（严格布尔值）：未配置时不发该字段、沿用服务商默认；本地语音和示例配置显式设为 false。只应对支持该参数的模型设置。不读取或播报模型思考正文。

新增 model.timing，按 turn_id/step 记录 headers、first_event、first_reasoning、first_tool_fragment、first_content 的 request_ms，均相对该次请求的 steady_clock 起点。每类里程碑每次请求最多一条，不记录思考内容、工具参数、密钥或 URL。结合已有 speech.submitted/playback.event，可继续判断等待发生于服务响应、思考、工具分片、句子生成还是板端合成。

计划用相同问题、模型与工具定义做默认思考/关闭思考的两次低量云端对比；自动审批因外发本地提示词及工具定义缺少明确授权而拒绝，尚未执行。已请求用户确认；当前不能报告云端提速数值或宣称现场卡顿已消失。

## 验证结果

GCC 11 原生构建成功，CLI 11 个用例通过；三个定向对话/SSE/观测回归通过。全套功能/集成检查中的其他 16 项通过，新增观测测试首次全组运行发现读取旧用例追加日志，按当前用例日志起点修正后整个 agent_dialogue 54 个用例通过（55.71 秒）。隔离 Chrome 浏览器检查通过并已关闭，未主动向真实板端播报或请求云端模型。vendor 未变更，未重复其已有超时记录的完整性扫描。

Web 已重启加载新程序和 llm.enable_thinking=false；HTTP 200，control/faces 均 ready=true。等待下一轮用户真实语音以核对实际收益，当前不能宣称现场时延已降至某个数值。
