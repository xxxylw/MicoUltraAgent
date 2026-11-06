# 阶段四：流式对话实现与验证

2026-10-29。状态：进行中，C++/Web、真实百炼文本链路和可信上下文已实现并验证；新增只读工具循环，本机验证结果见文末。真实百炼 Function Calling、物理分句播报、打断后自动恢复和 RK 表情尚未验收。

## 本次范围

新增两个对外业务类：ModelClient 和 AgentRuntime。前者封装 HTTPS/OpenAI 兼容 SSE 协议、超时和取消，后者拥有唤醒、对话轮次、历史、短句队列和播放状态。复用 AiuiClient、IoContextRunner、dispatcher 和 StdioBridge，不额外新增唤醒控制器或播报控制器。RK DisplayClient/ExpressionRenderer、本地知识库、工具与实体动作不在本次软件路径中，不将网页状态标签算作六状态 RK 动画通过。

统一配置扩展 agent/asr/llm，沿用现有 board/video/timeouts/logging；实际配置文件为被忽略的 config/local.json。默认 LLM 禁用，密钥留空。用户填真实 Base URL、模型及 API Key 后再启用；启动日志及 --check-config 不回显密钥或 URL。HTTPS 使用环境已安装的 OpenSSL 3.0.2、Boost.Beast 1.74.0，保留 C++20 与共享 Asio executor。ca_file 仅扩展信任根，不关闭 TLS 或主机名校验。

## 已确定的交互规则

- 只有 ASR Final 参与决策；空闲也需唤醒。
- 名字可配置，默认 MICO；匹配“你好/Hi/Hello＋名字”，忽略英文大小写、空格和常用标点。
- 含唤醒短语的 Final 唤醒或打断后，携带系统 prompt 请求模型生成招呼，不提取后半句作为提问（2026-10-28 用户更新）。
- 模型招呼播报完成后等待下一条非空 Final 提问，默认等待 15 秒；普通 Final 不打断回答。
- 文字空闲阈值默认 700ms，可配置；板端 ls 仍可提前结束。文字空闲不是声学静默，超时 Final 后同会话迟到修正仍被忽略。
- 打断作废 turn_id、取消模型连接、清空短句和模型缓冲、发 stop；旧模型回调不再发布或入队。
- 一次正常回答按完整短句逐个播放，只有当前正常流程的 BEGIN 后 COMPLETED 才推进，不依据合成完成或协议 ACK。

## 播放边界与待完成部分

当前 EVENT_TTS 没有可靠请求关联，既有固件 stop 可能不返回 COMPLETED。初始化/重连/中断后保持 unknown，旧回调不得自动释放新队列。联调提供人工 confirm_idle：操作者实际确认静音且无外部播放后清除 unknown，清空积压，不恢复旧回答。它不是严格的协议级停止栅栏；尚不能保证确认后任意迟到固件回调的归属。首版不以固定 sleep 伪造此保证。真正打断后无缝恢复，需要后续核实任务关联/停止完成协议或更换具有明确任务生命周期的播放路径。

首次实机请先人工确认空闲，再说“你好 MICO”，另说问题。打断后重新确认空闲和唤醒。讯飞后端 NLP 仅作为诊断，AgentRuntime 不调用其回答；尚须现场确认板端不会自行播报导致竞争。

## 离线验证

新增 agent_dialogue：真实 C++ IPC、临时本机 TLS/SSE 服务与模拟板端组合验证任意字节分片/UTF-8、SSE CRLF、注释、usage 空 choices、正常结束、首句早于全文完成、单句串行、只有唤醒 Final 取消、Partial/普通 Final 不取消、迟到模型/播放结果不恢复旧句、HTTP 错误不泄密、截断流、超时及 TLS 主机名校验。既有 ASR 协议测试按 700ms 更新，CLI 测试验证统一配置和密钥脱敏。

真实百炼未调用：本地配置未填凭据。未测实际首 token、首句起播/句间间隔、停止声学延迟；不能用本机模拟服务代替实机验收。多人检测、视频断流恢复等阶段三遗留项独立保留。

## 官方接口依据

- [百炼首次调用](https://help.aliyun.com/zh/model-studio/first-api-call-to-qwen)
- [百炼流式输出](https://help.aliyun.com/en/model-studio/stream)：stream=true，choices[0].delta.content，SSE data: [DONE]。
- [地域与接入域名](https://help.aliyun.com/zh/model-studio/beijing-access-information)：Base URL/API Key/模型地域匹配；地址使用用户控制台提供的真实值。

本次结果：CMake/GCC 12 构建通过，全套 CTest 9/9 通过；最终空回答处理修改后，受影响的 aiui_protocol、cli_contract、web_panel、agent_dialogue 4/4 再次通过，其中 agent_dialogue 包含 6 个 HTTPS/对话用例。隔离 Chrome 确认真实 1432×1228 JPEG、模拟双脸匹配、流式文字展示/转义、取消后的旧轮次屏蔽、原有手动命令和断连行为均通过；390px 无横向溢出，JavaScript 异常为 0。新版面板已运行，实际配置 llm.enabled=false、asr.text_idle_ms=700，未请求真实百炼或自动播报。

## 2026-10-28：真实百炼连通测试

用户填写 config/local.json 的密钥并选择 qwen3.8-flash 后，通过链接现有 micoultra_core 的临时 C++ 程序直接调用 ModelClient。首次失败为 model_tls_failed：base_url 仍是 YOUR_WORKSPACE 示例域名，独立无鉴权 TLS 探测确认主机名不匹配，未关闭证书校验。仅将本地 base_url 改为官方支持的 https://dashscope.aliyuncs.com/compatible-mode/v1，保留用户模型和密钥后重试成功。

测试输入为一句简短 API 连通确认，返回“已收到 MICOUltra 的 API 连通测试。”；收到 3 个非空正文增量，首个正文约 1347ms，完整结束约 1501ms。该数据是一次请求的软件时间样本，不是延迟基线或声学测量。未连接板端、未触发 TTS。真实 C++ HTTPS/SSE 百炼链路本次通过，语音问答与分句播报仍待实机；运行中的面板不热加载配置，需重启才读取新模型配置。密钥未输出或提交。

## 2026-10-28：统一语音对话网页

用户要求重启服务并完整呈现对话，已重新加载真实百炼配置，当前 enabled=true、model=qwen3.8-flash，控制/视觉均连接。新增 agent.input 诊断区分唤醒、问题、回答中忽略、未唤醒；新增 model.cancelled 保留中断前文字到有界历史。正常回答完成后清除当前取消缓冲，避免下一次唤醒错误标记上一条已完成回答为取消。模型完成更新生成状态，不等同于播放完成。

网页统一流式气泡、名字、用户输入归属、播报和取消标签，刷新时恢复历史及当前回答且不重复插入。原始空 ASR 不占对话气泡。人工播放空闲确认移到独立提示，手动测试折叠；不改变当前 unknown 的限制，不凭网页按钮声明已实现自动停止完成反馈。

本次构建通过；agent_dialogue（6 用例）与 web_storage 通过。隔离 Chrome 检查真实 JPEG、单条气泡增量/转义、取消文字保留、旧结果屏蔽、快照恢复/去重、输入归属标签、双脸匹配模拟及 390px 无溢出通过，无 JavaScript 异常。页面标题变化同步更新 web_panel 静态页检查，最终结果另记。浏览器模拟播报请求仍被拦截，不作为实机对话播报证据。

最终 web_panel 复测通过（1/1），web_storage 复测通过（1/1）；服务保持运行，用户刷新即可加载统一对话页面。

## 2026-10-28：左右聊天气泡与未唤醒提示

用户截图没有模型回复，本次检查对应日志中的“你好啊”“你好”“你在吗你”均为 agent.input kind=ignored_asleep，没有触发上位机模型请求；不据此判断百炼失败，也不自动放宽既定“你好/Hi/Hello＋名字”的 Final 匹配规则。网页补明确的未唤醒提示，并按用户要求改为用户右侧绿色气泡、MICO 左侧白色气泡，带双方文字头像和指向箭头，手动播报保留单独标记。

隔离 Chrome 验证左右实际位置与 flex 对齐、头像、单气泡流式更新、转义、取消保留、快照恢复去重、人脸匹配和 390px 无横向溢出通过，JavaScript 异常为 0。截图 synthetic-chat-layout.png 为浏览器模拟数据，只用于布局检查，不作为实际千问回答证据。静态资源刷新生效，无需重启。

## 2026-10-28：用户指定唤醒别名

用户现场 ASR 将 MICO 识别为 miko 或 Michael，因此统一配置新增 agent.wake_aliases，并在 example/local 中设为 ["miko", "Michael"]。名字与别名共用“你好 / Hi / Hello”前缀、大小写/空格/标点归一化及 Final 限制；唤醒整句仍不作为问题，普通 Partial 不打断。别名可随用户修改名字一起调整，不新增控制类。网页唤醒提示显示已配置别名。

构建通过，cli_contract / agent_dialogue 2/2 通过（后者 7 个集成用例），新增用例验证四种大小写/前缀组合仅唤醒不请求模型；已有打断用例改用 Michael Final，验证取消和旧回复隔离仍通过。面板重启加载配置。

## 2026-10-28：修复完整 Agent 请求与唤醒回复

现场报 model_http_error。复现发现 messages.insert(begin, {{role,system},{content,prompt}} 命中 nlohmann JSON 的 initializer_list 插入重载，生成两个数组项，而非一条 system 对象。向百炼复现获得 HTTP 400 / invalid_parameter_error，message 为“message must be json_object.”。这是上位机消息构造错误，不是已确认的密钥/额度问题；此前 ModelClient 独立 smoke 通过不能证明 Agent 请求正确。现改为显式 messages=array()、push_back 单个 system 对象，再追加历史及 user 对象。

用户最新要求唤醒就得到模型回复：Wake Final 取消旧轮次后以规范化“你好，配置名字。”请求模型，始终带配置的 system_prompt；不把唤醒句后半段作为问题。招呼流式生成并串行播报，完成后开始等待下一句问题。每次模型请求使用独立 turn_id，避免招呼与后续回答合并成一个气泡。所有可听招呼仍来自模型，未添加固定 TTS 回复。网页保留招呼完成快照，并避免下一轮将上一条已播完回答错误标为停止。

模型 HTTP 失败事件现在保留数值状态码（如 model_http_401），网页分别提示 400 参数、401 鉴权、403 权限、429 限流/额度；不输出响应体、密钥或鉴权头。

agent_dialogue 本机服务增加消息结构校验，验证 system 对象和实际 prompt，七个用例涵盖别名招呼、招呼结束后提问、仅 Final 唤醒打断、旧结果隔离、TLS、超时和 HTTP 错误；与 web_panel 2/2 通过。另用真实 C++ AgentRuntime＋实际百炼＋本机模拟板端验证“你好mico”：qwen3.8-flash 返回“你好！有什么我可以帮你的吗？”，两句模拟播放完成后进入 listening。未对真实扬声器播报；自动停止恢复的既有限制仍保留。

最终重启后，隔离 Chrome 回归通过：真实摄像头、左右气泡、流式文字、取消保留、历史恢复、人脸匹配模拟及 390px 布局正常，JavaScript 异常为 0。模型 HTTP 状态和唤醒提示已加载到现场面板。


### 2026-10-28：上下文注入与 prompt 集中维护

已实现 ConversationContext，归 AgentRuntime 所有：稳定身份/用户 prompt 与公共事实规则集中在一个版本化入口；每次请求计算可信日期、时间、星期、时区和控制连接/播放快照，作为独立 system 消息。unknown 不提升成已完成。历史按完整对话轮次和字节双重限制；取消、失败及无法确认播放的轮次不进入历史，旧轮次不能提交新轮次。知识片段支持来源与版本，仅作为有界参考消息，本次没有实现检索器或工具执行循环。

统一配置新增 context.time_zone/history_turns/history_bytes，本地及示例默认 Asia/Shanghai/6/32768。时区依赖主机 tzdata，进程启动时固定，改动需重启。prompt 的公共规则在 src/conversation_context.cpp，用户人设仍在 agent.system_prompt；context.snapshot 与 /api/state.context 仅提供事实和规则版本。

验证：GCC 12 构建通过，最终 CTest 12/12 通过，包括上海跨午夜/星期、UTC、纽约夏令时、稳定前缀、参考片段角色、历史整轮淘汰、超大单轮丢弃、取消/迟到提交、配置拒绝和既有 HTTPS/SSE/打断回归。web_panel 曾暴露已有异步测试竞态：本地提交结果先于模拟板端收到命令，现等待实际接收后断言，不修改产品命令语义。

真实百炼验证：使用 config/local.json 的模型及凭据，经实际 C++ AgentRuntime/ConversationContext/ModelClient 与模拟板端完成招呼和日期问答。注入事实为 2026-10-28、星期三、Asia/Shanghai；模型返回“今天是 2026 年 10 月 28 日，星期三。”未使用物理板端播放。Web 已重启加载新版，HTTP /api/state 返回 200，Agent 名称 Mico。现场语音与播放恢复仍按原待验项保留，不以此次模型验证替代硬件验收。

## 2026-10-29：只读工具循环与 Web 过程记录

新增 tools.hpp/.cpp，将工具名称、说明、参数 schema、校验与执行函数绑定。首批只提供 get_device_status、get_playback_status、get_current_time，数据来自本地连接/播放快照与主机时钟，不包含实体运动或外部检索。

ModelClient 支持流式 tool_calls 按 index 合并；验证完整结束、调用 ID、类型和大小后交给 AgentRuntime。后者按同一 turn_id 多步查询，串行分发每批，为全部调用回填结果；默认最多 3 次尝试，超额、未知、非法参数及处理失败均有明确错误。单工具结果限制 8192 字节，本轮工具交换限制 64KiB。工具读取同步但不阻塞，未引入外部 I/O 工具或单工具异步超时。

查询阶段文字不进入 TTS 或聊天正文，查询结束后用无工具请求生成最终流式回答。唤醒招呼保持直接流式。共享 llm.timeout_ms 整轮生成截止时间，续轮不延长；取消与断连隔离旧流。短期历史只保留完整播报后的最终问答，不跨轮保留旧工具快照。Web 有界时间线/历史显示步骤、工具开始和结果。

验证记录：原有协议、线程、CLI、Web 和通信测试通过；新增对话用例覆盖任意 TLS/SSE 分片下的工具参数组装、同批多调用、多步查询、完整 call_id 关系、非法参数、未知工具、预算耗尽、整轮截止时间及取消后旧调用隔离。上下文测试补充同轮跨午夜刷新事实与过期续轮拒绝；工具测试覆盖 unknown 如实保留、空/残缺/非对象参数、禁用工具和处理失败。最终命令和结果追加于本节末。

构建期间 GCC 11/12 曾在不同头文件位置内部崩溃，汇编器也曾崩溃；本次在 build-gcc12 固定 CPU 8、单线程并关闭本次编译调试信息后构建成功，不据此确认根因，也未修改系统编译器或源码依赖。验证命令使用正常本机权限以允许回环 TCP/TLS。

真实百炼 Function Calling 冒烟测试未执行：自动审批拒绝向外部模型发送测试问题及模拟设备状态，要求用户明确授权。没有改用网页或其他通道绕过。真实物理语音与播放仍待验收，本机模拟结果不替代实机结论。

最终验证：构建完成；全套 13 个 CTest 组均已通过验证（全套回归后修正新增测试对上一轮招呼的等待竞态，agent_dialogue 定向复测通过）。最后补充工具异常/结果上限及整数索引检查后再次构建，tools/agent_dialogue 2/2 通过，后者含 13 个集成用例。node --check web/app.js 和 git diff --check 通过。未将测试同步问题改成产品行为变化。

Web 已重启至本次 build-gcc12/micoultra-agent，/api/state HTTP 200，control=handshake_ack、faces=connected 均 ready=true；生效配置启用三个只读工具，每轮最多 3 次调用。重启后的 playback=unknown 按原约束保留，需现场确认静音后操作人工空闲确认。本次没有向真实板端注入测试问句或主动触发播报。

## 2026-10-29：六项可观测状态工具

新增 get_face_observation、get_agent_status、get_connection_statistics，默认启用共六项；配置仍保留每轮 3 次调用预算。run 将现有 FaceFrame post 给 AgentRuntime，后者只保留当前视觉连接的最新帧，断开/换代清除；没有改变板端协议或控制动作。

人脸查询返回当前代次、数据年龄、新鲜度、检测数量及最多 8 张详情（跟踪 ID、框、归一化偏差、原始板端标记），不带图片。超过 500ms、无数据、断连或代次不符返回 stale/unavailable，检测数量为 null；仅新鲜空帧返回 0。跟踪 ID 不代表身份或说话人。Agent 工具返回对话/生成/队列/工具步数/运行时长；通信工具读取现有 AiuiClient 进程累计统计，不把计数当作实时连接诊断。

扩展数据只在执行工具时组装，不进入常规 system 事实；时间工具改为明确字段白名单。测试覆盖新鲜单脸/零脸、500ms 过期、无帧、断连、错误代次、未来时间和详情截断；真实 C++＋模拟板端＋本机 TLS/SSE 集成验证三项新增工具的结果与消息回填，检查通信计数、Agent 生成状态、人脸订阅以及时间结果不夹带其他状态。

验证命令：taskset -c 8 cmake --build build-gcc12 --parallel 1 -- 'CXX_FLAGS=-g0 -std=c++20 -Wall -Wextra -Wpedantic -Wconversion' 构建通过；ctest --test-dir build-gcc12 --output-on-failure 为 13/13 通过，其中 agent_dialogue 含 14 个集成用例。git diff --check 通过。生效 local.json 默认启用六项工具；未修改用户私密配置。本轮没有调用真实百炼或注入真实板端测试语音，模型选用/表述及真实语音问答效果仍待现场验收。

## 2026-10-29：工具标记误播修复与最多两轮查询

用户截图显示 `<tool_call>/<function=get_video_observation>` 被当作答案播报。现场 turn_id=10 的有界日志显示先有 planning=true 的 step 1，再有 planning=false 的 step 2，没有 tool.started/tool.result，随后 model.delta/model.done 包含该 XML。因此本次并未执行该函数；它是模型普通正文，且函数名不在已注册清单中。

通过真实 C++＋本机 TLS/SSE＋模拟板端构造同样文本，连开标签都跨增量拆分。修复前回归明确失败：test_tool_markup_is_never_spoken_or_shown_as_answer 检测到最终答案含 `<tool_call`。根因是无调用的初次回答被丢弃后额外请求一份最终答案，同时输出检查只挡 JSON/代码而未拦截 XML。修复后启用工具的每个响应先缓存，完整结束且无原生调用就是最终答案，不重新生成；结构化正文发布前拦截，最多一次协议纠正，不从伪调用文字执行函数。

按本次用户明确要求，首次收到原生调用后入队一次“我看看。”，通过 agent.notice 单独显示，不写入最终答案或模型历史；提示与结果共享原串行播放队列，等待播放完成而非合成 ACK。它是对原“所有语音来自模型”约定的一项用户指定例外。提示播完但模型尚未结束时回到 thinking。普通无调用答案不说查询提示。

新增 tools.max_rounds_per_turn，默认 2、仅接受 1 或 2。一轮是一次模型回复中的整批调用，和 max_calls_per_turn 的总调用尝试数分别计数；两轮后保留工具描述、强制 tool_choice=none，只生成结果说明。最多两轮查询加一次最终响应，另最多一次格式纠正；整轮时间上限保持不续期。

最终 GCC 12 构建通过；ctest --test-dir build-gcc12 --output-on-failure 为 13/13 通过（agent_dialogue 含 19 个用例）。新增覆盖无调用不重生成、一轮查询提示和最终答案串行、两轮与单调用预算独立、分片 XML 被纠正、重复 XML 终止且不显示/播报；既有超时/取消/TLS/串行播放回归通过。node --check web/app.js、Python 语法和 git diff --check 通过。无临时调试日志或正文到函数的解析兜底。后续模型协议回归须保留这种非标准正文样本，不能只测正确 tool_calls。

本次没有请求真实百炼或向实体板端注入测试语音，现场模型选择与提示/播报体验仍待用户验证；既有 stop 后 unknown 的限制没有放宽。

新版 Web 已重启，/api/state 正常响应，control/faces 均 ready=true；本地生效配置显示 max_rounds_per_turn=2。用户配置 prompt 未包含截图里的工具 XML 标记；没有修改私密配置。旧现场日志保留，网页需刷新以加载 agent.notice 展示逻辑。

## 2026-10-29：人数回答中的数字空格

用户反馈“能看到 1 个人”听感生涩。现场 turn_id=6 的 model.done 明确为“我现在能看到 1 个人。”，数字两侧各一个 ASCII 空格。分句规则不按空格切分；将原文按两段 SSE 重放后，真实 C++ 发送至模拟板端的 TTS text 同样保留两个空格，回归先明确失败。证据确认模型文字带空格且上位机原样传递，没有证据确认发音人的韵律只由这两个空格导致。

修正在 AgentRuntime::Pump 提交点执行 SpeechText：仅去掉汉字与 ASCII 数字相邻的空格/Tab，原句实际提交为“我现在能看到1个人。”；网页正文和模型历史保持原文。英文词间、数字之间及英文标识符空格保留，小数/版本号的内部格式不变。没有统一转换数字读法，没有修改发音人、音量、语速或板端配置。新增 speech.submitted 事件记录真实命令 ID 和提交字符串，避免下次只能从模型文字推测播放输入。

新增真实 IPC/模拟板端回归验证空格清理、显示原文保留、实际提交诊断，以及混合英文、小数、版本号、编号和分隔数字。构建和最终测试结果附后；本次未向实体设备主动发送测试语音，也没有进行录音或声学 A/B，不宣称听感已验收。

最终验证：GCC 12 增量构建通过；ctest --test-dir build-gcc12 -R '^agent_dialogue$' --output-on-failure 1/1 通过，其中 21 个对话集成用例均通过，包含原始空格回放、混合格式与既有工具/取消/串行播放。Python 语法与 git diff --check 通过。没有追加无关硬件或外部模型测试。

## 2026-10-29：更多空格样本，等待用户亲自构建

对照现有日志样本：“你好！我是 Mico。”、“现在是 2026 年 10 月 29 日星期四，下午 3 点 27 分左右（上海时间）。”和人数回答。最新源码将 TTS 清理范围从汉字/数字之间扩大到句首句尾、汉字之间及汉字/英文之间的空格或 Tab。保留英文词间、分隔数字间的空格及数字内部格式；显示/记忆原文不变。

更新混合英文/编号用例预期，新增姓名、日期、时间和句首尾空格用例。仅 git diff --check 与 Python 语法检查通过；根据用户明确要求，没有执行 build、CTest 或 Web 重启，因此不宣称此次 C++ 修改已编译/运行通过，工作区改动待用户验证后再提交。完整手动步骤见 build-workflow.md。

## 2026-10-29：提问附图与开关

用户要求将提问当时的画面送给有视觉能力的模型，并选择由助手完成 build、测试及 Web 重启。新增默认关闭的 vision 配置（enabled/max_frame_age_ms/max_image_bytes）和 Web 复选框；本地 set_vision 只影响后续问题，不持久化配置，不自动请求模型。开启后 Runtime 在 ASR Final 入口冻结最近 JPEG 指针，AgentRuntime 检查视频连接、epoch、新鲜度与大小后编码。默认 1500ms/512KiB，不支持或缺失则明确标记未附图并继续文字问题。

ImageFrame 沿用 epoch 并增加 steady_clock 接收时间。图片缓存仅在开启时保留一个有界副本；图片回调不发事件，避免嵌套分发或逐帧 post 大字节缓冲。问题 messages 采用 user.content 的 text/image_url 数组及 JPEG data URL；同一问题的工具续轮固定同图。ConversationContext 的历史 pending 仍保留纯文字，图片不进入应用日志或长期历史；vision.snapshot 仅含元数据。没有相机/音频严格同步或模型身份识别能力的新增声明，详见 vision-input.md。

验证：GCC 12 构建成功。全套回归中其他 12 组均通过；新增“同轮固定图片”用例最初复用了视频协议 ID 并未等待 Web 10fps 限流，修正为唯一 ID 与明确等待后，agent_dialogue 定向复测 1/1 通过（28 个集成用例）。覆盖默认纯文本、开启后 Base64 与合成 JPEG 字节一致、过期/超限省略、重新开启需新帧、提问后新图不替换续轮原图、快照/历史不含 Base64；上下文、CLI 和 Web 布尔命令测试均通过。此前待验证的中文/英文姓名及日期空格扩展也已随本次对话回归通过。

隔离 Chrome 用 /usr/bin/python3 web/test_browser.py --debug-port 9227 --skip-screenshots 检查：复选框提交布尔值、状态回显、既有流式气泡/转义/取消/恢复、人脸叠框、390px 布局均通过，JS 异常 0。浏览器 POST 命令全被拦截，没有启用真实上传；截图已禁用。使用的两张 2×2 单色 JPEG 为合成测试资产，不是现场摄像头画面。Python/JS 语法及 git diff --check 通过。

新版 Web 已运行，HTTP /api/state 正常，语音/视频 ready=true，生效 vision.enabled=false、max_frame_age_ms=1500、max_image_bytes=524288；未改用户私密配置或主动调用真实百炼，未将真实摄像头图像发给模型。实际模型接受图片及识别效果仍待用户勾选后现场验收。开关旁明确说明发送至模型，旧 stop 后 unknown 的人工空闲确认限制保留。

## 2026-10-29：回答后连续追问

用户反馈“聊两句就结束，需要重新唤醒”。原 Pump 只在唤醒招呼后调用 WaitForQuestion，普通问题回答完成后 Emit(idle, answer_completed) 且 waiting_=false。用真实 C++＋本机模拟模型/板端重现，新增测试先失败于 phase=idle 而不是 listening。原因是上位机状态转换，并非百炼上下文长度或单问题两轮工具预算。

修改为每次完整回答实际播完后提交历史，统一进入 WaitForQuestion；沿用 agent.wake_timeout_ms（当前 15000ms）并从最后一句 COMPLETED 后重新计时。下一条有效 Final 可直接提问，StartModel 取消等待定时器并按新问题重置工具预算。停止、断连及模型失败继续结束等待；PlaybackUnknown 明确清除 waiting_ 和定时器，防止错误后继续接收追问或超时回调覆盖 error。Web 在 answer_completed 的 listening 状态保留完成回答快照，提示可直接追问。

GCC 12 增量构建通过；ctest --test-dir build-gcc12 -R '^(agent_dialogue|web_panel)$' --output-on-failure 为 2/2 通过，agent_dialogue 共 30 个集成用例。新用例验证无再次唤醒的下一问、完整历史承接、超时后忽略普通 Final，以及播放 unknown 后不保持等待。Python/JS 语法和 git diff --check 通过。未请求真实百炼或发送实体播报测试语音。重启前用户的附图偏好为开启，将恢复同一运行时偏好，不修改私密配置；该设置命令本身不触发图片提交。

## 2026-10-29：从自动附图改为按需图片工具

用户反馈每次回答夹带图片理解，要求普通问题只按文字回答，视觉问题由工具按需提供图片。新增本机回归先确认旧实现开启 vision 后连“介绍一下你的功能”的首请求也包含 image_url。修改中央 prompt 为 mico-context-v5：聚焦当前请求，问候/聊天/时间等不请求图片、不附加人员/场景/外观描述；需要视觉证据才调用 get_camera_image，不根据旧视觉历史猜测当前画面。

已移除 ConversationContext::Begin 的图片参数和自动 user.image_url 路径。每个问题首请求恒为文字；提问快照只留本地，图片工具成功执行后才编码，并在对应 tool_call_id 的 tool.content 中返回 text/image_url 数组。ToolSpec.returns_image 标记工具结果需由 AgentRuntime 提供本轮图片，read 仅返回安全元数据。摄像头权限关闭时不发布该工具，并在执行入口复核；非法参数/未启用/预算耗尽/无图均不发图片。重复调用只给 already_provided，当前交换最多一个图片块；图片后的下一问仍不带旧图。

vision 开关含义改为“允许模型按需查看摄像头”，默认配置仍关闭；本次用户原权限为开启，构建期间先关闭旧服务的自动附图，重启新版后恢复开启为工具权限。配置未写入私密文件。已有图像新鲜度/大小、单问题两轮与调用数预算、连续追问规则保持。Context 将非图片工具交换限为 64KiB，另只允许一个有界 JPEG Data URI；诊断与历史不含图片。

最终 GCC 12 构建通过，ctest --test-dir build-gcc12 --output-on-failure 为 13/13 通过，agent_dialogue 共 34 个用例。新增/更新覆盖开启权限但普通问题无图、首请求纯文本、图片在工具结果中可解码、关闭权限或非法参数不发图、重复调用不重复添加、跨问题不保留、换帧仍使用问题快照，以及原过期/超限和连续对话回归。Context 单测补充拒绝多个图片块。

隔离 Chrome 的 web/test_browser.py --skip-screenshots 通过：权限开关布尔命令和图片工具状态、聊天恢复/转义/取消、人脸叠框及 390px 布局正常，JS 异常 0。POST 命令全部拦截，禁用截图，没有向模型提交实机测试语音或真实摄像头测试图片。/api/state 正常，语音和视频 ready=true，视觉工具权限已按原偏好恢复 true。实际百炼对工具图片结果的接受与按需选用行为仍待现场验收，协议依据见 vision-input.md。

## 2026-10-29：移除 Web 摄像头权限开关

移除复选框、set_vision 命令及 AgentRuntime::SetVision；vision.enabled 启动配置默认 true，视频通道和工具启用清单仍参与可用性检查。普通问题首请求保持纯文字，只有 get_camera_image 成功调用才提供本题图片。CLI 图片交付保持独立，纯语音启动仍可使用。

GCC 12 构建通过，CTest 13/13 全部通过（含 34 个对话用例），覆盖默认提供工具、无调用不上传、部署配置禁用、重启清除快照以及移除命令的拒绝行为。隔离 Chrome 检查通过：开关不存在、图片状态正常、390px 布局无溢出、JS 异常 0。浏览器 POST 全部拦截并禁用截图，未进行真实云端模型图片测试。

Web 已重启，实机语音和视频连接正常，预览 1432×1228；模型的实际按需视觉回答仍待用户现场验证。

### 2026-10-29：机器人第一视角提示词

系统策略更新为 mico-context-v6：以机器人自身第一视角交流，默认一至三句，不反复自我介绍；保留原有视觉按需调用、工具事实和动作确认规则。双臂轮式定位由用户确认；官网材料支持 MICO 基于 Enlight 的平台定位，以及 Ultra 的移动操作、自适应力控与视觉协同。未引入未经确认的 Ultra 负载、速度或续航参数。

资料：[MICO 产品页](https://www.flexiv.cn/product/robot-system)、[MICO Ultra 工博会应用](https://www.flexiv.cn/news/CIIF2026)。产品页参数表列出 Core/Armor/Plus，未将其参数套用到 Ultra。

面向交流的人设摘要：你是非夕 MICO Ultra 双臂轮式机器人，昵称 Mico。以“我”的第一视角交流，友好自然，通常用一至三句直接回答，不反复自我介绍。只在需要视觉证据时调用摄像头工具；实时状态以工具为准，尚未接入的动作如实说明，不假装已经执行。

验证：GCC 12 构建通过，上下文/UTC/DST/对话四组回归全部通过（对话 34 用例）；Web 已重启加载新版。未向云端发起额外测试请求，第一视角与口语听感待现场体验。

### 2026-10-29：提示词配置与“米可”唤醒

将上述人设写入默认、示例和本机 agent.system_prompt，移除 ConversationContext 中重复的人设描述，保留原生工具调用、视觉和事实约束。默认别名加入“米可”，本机及示例保留原别名并追加“米可”。模拟对话用例增加“你好米可”；实际 Web 重启后状态含“米可”，语音与视频 ready=true。此项是上位机 ASR 文本唤醒规则，未修改板端固件或其声学唤醒配置。

本次 GCC 12 构建与全部 13 组 CTest 通过（含“你好米可”模拟唤醒回归）。未发起真实云端测试对话，现场识别与听感由用户体验确认。


## 2026-10-30：打断后自动接续播报

用户实测旧播报能停止，但新招呼只在聊天框出现。现场 turn 23→25 显示旧轮次取消后 playback=unknown、requires_idle_confirmation=true，新招呼两句积压，无 speech.submitted。单用例先复现失败：等待第二次 start 超时，队列保留一句。

现在唤醒打断本程序已提交的播报后，取消旧模型与队列，发送 stop，并允许新轮次 start 自动替换播放器内容，不再要求人工确认。此处使用已实测的 start 覆盖行为，不将 stop 的 ACK 当成声学静音证明，也不使用固定延时。新 start 提交前的旧事件，以及新 BEGIN 前的 COMPLETED/进度事件均忽略；新 BEGIN 后恢复原有串行短句队列。再次打断待提交的替换仍保留替换资格。初始化、重连、手动播报、超时和未知外部播放继续保留原有人工确认/错误行为。

协议限制：EVENT_TTS 没有任务 ID，旧 BEGIN 在新 start 后才到达，或旧 COMPLETED 在新 BEGIN 后才到达，仍无法可靠区分。本次自动接续依赖当前单客户端、无其他播报源和板端正常回调顺序；不宣称解决任意乱序的严格任务关联。实机需确认打断后新招呼能完整播放、旧尾句不恢复，以及接着提问仍正常。AEC 按用户现场确认通过，不重复要求验收。

验证：GCC 12 构建成功，全套 CTest 13/13 通过（对话 35 用例）；最终补充取消时清理替换标记后再次构建，打断恢复两用例及模型失败用例 3/3 通过。git diff --check 通过。Web 已重启加载新版，HTTP 状态正常、语音和视频 ready=true。未主动发送真实模型请求或实体测试播报，声学衔接待用户现场确认。


## 2026-10-30：结束对话工具

新增默认启用的 `end_conversation`，参数为空对象。模型根据“再见”“退下吧”“先这样”等完整语境调用；仅引用、解释告别词不应触发。工具只返回本轮安排成功，AgentRuntime 在参数校验与预算检查通过后设置本轮待退出标记，并强制下一模型步骤生成最终告别语。单独调用此工具不播“我看看。”，不触发机械动作。

最后一句告别语收到播放 COMPLETED 后才退出等待提问，取消等待计时器，发布 idle/conversation_ended。此后普通 Final 仅记为 ignored_asleep，必须再次唤醒才能对话。告别过程中被唤醒打断、模型失败、停止或断线时，原轮次的待退出状态失效。非法或禁用调用不改变对话状态。播放中普通话语仍遵循现有忽略规则，结束工具只在已接受的问题中由模型调用。

默认配置、示例与本机配置已启用工具；Web 显示“本次对话已结束，需要时请重新唤醒”，保留告别气泡。未请求真实百炼，模型在真实中文口语下选用工具的效果待现场验证。

同时只读回放当前服务快照中的 6 条完整回复，隔离 Chrome 渲染 6 条、缺失 0；尚未复现用户报告的偶发有 TTS 无文字，不能据此宣称修复。需继续区分实时显示和切页/刷新恢复路径。

验证：GCC 12 构建成功。首次全套回归其他 12 组通过，对话组超过原 45 秒时限；单独检查发现模拟模型在 tool_choice=none 分支未生成告别语，修正夹具并将扩充后的组时限调至 60 秒后，对话组全部 38 用例通过（41.74 秒），新增三个用例也独立通过。隔离 Chrome 验证告别气泡/结束提示及原有聊天恢复、转义、取消和 390px 布局通过，JS 异常为 0；POST 命令拦截且截图禁用。Python/JS 语法和 git diff --check 通过。Web 已重启，语音/视频 ready=true，本机未显式配置 tools，已通过 --check-config 确认生效默认清单包含 end_conversation；实际模型选用与告别听感待用户现场体验。


### 2026-10-30：Mico 本体第一视角语气

默认、示例与本机 agent.system_prompt 统一称呼为 Mico，产品名写作 Mico Ultra。明确以机器人本体第一视角使用“我”，语气友好、好奇、平和、略带俏皮，短句口语交流，避免客服套话、汇报口吻和反复询问需要什么帮助；沿用工具事实和未接动作不得假装执行的约束。

验证：GCC 12 构建通过，上下文、UTC、DST、CLI 四组回归全部通过；本机配置确认使用新版 Mico 提示词。已重启 Web 加载配置，未额外请求真实模型，口语听感待用户现场体验。


## 2026-10-30：机器人执行层接入

AgentRuntime 注入可选 RobotExecutor，新增六个机器人工具；动作请求只产生本机会话的待确认对象，用户后续明确 Final 确认后才能提交一次。主机反馈轮次禁用工具，避免模型在确认回复时再次请求执行。直接“停止机器人/停止任务”可在播报中触发机械停止；语音回应使用原有替换播报路径，不因停播回到人工确认。任务终态独立于对话取消，活动会话可播报结果，退出对话后不自行唤醒。

完整范围、RDK/AMR 互锁和验收见 [执行层实施与验收](robot-executor-implementation.md)。原生全套 CTest 14/14 通过（45 个对话用例）；本机 Web 已使用 build-native，robot.mode=disabled。没有发送真实云端测试问题或实体运动命令。


### 2026-10-30：工具注册表去除业务标记

删除 ToolSpec 的 returns_image、ends_conversation、robot_action 和只读专用 read；改为通用 execute 完成回调与 available 能力过滤。工具 handler 通过 ToolContext 调用宿主能力，AgentRuntime 统一处理批次与结果，保留目标确认、告别播报及本轮图片状态的所有权。模型专用多模态内容和诊断 JSON 分开；取消轮次的迟到结果不续接对话，重复完成只交付一次。

验证：普通版增量构建及 CTest 16/16 通过（含完整离线对话回归）；原生版增量构建及 tools、robot_executor、cli_contract、runtime_distribution、web_panel 5/5 通过。新增自定义延后工具单测覆盖注册即可接入、重复完成、取消、无效参数、异常与能力不可用。构建日志没有第三方源码编译，vendor 内容未改动。Web 已加载新原生程序，state 与视频帧接口均 HTTP 200。机器人保持禁用，本次没有实机运动验证；阶段仍沿用阶段四，现场验收项保持待确认。


### 2026-10-30：可配置 TTS 音色、音量和语速

新增 tts.vcn、tts.volume、tts.speed 配置及严格类型/范围校验；AiuiClient::Speak 在每次 start 的 content.parameters 中传入所选参数，自动回复和手动播报共用。示例与本机配置设置聆小糖 x5_lingxiaotang_flow、音量 40、语速 60，修改配置后重启即可，不必重新编译；机器人仍禁用。

验证：原生版增量构建成功，CTest 16/16 通过。新增测试覆盖配置边界/非法输入和真实协议帧中的 parameters 内容；vendor 库没有重新编译。Web 已加载新程序，控制就绪、状态与视频帧 HTTP 200；短句实机合成开始/结束均 error=0。音色是否实际采用及音量/语速听感仍待用户确认：聆小糖的极速链路支持条件见 [接口核查记录](aiui-interface-research.md#2026-10-30tts-发音人与语速参数)。未调整板端 APPID、链路或固件，未执行机器人动作；阶段验收状态不变。

## 2026-11-03：普通回答和工具续答提前提交首句

复现：新增 test_streaming_with_tools_starts_before_model_completion，使用真实 C++ 与本地 TLS/SSE、模拟板端；模型发出“第一句。”后在事件门等待，修改前 1 秒内没有 start，测试失败，模型仍 generating、队列为空。取消按 enabled_tools 全文缓存后，同一用例通过；模型仍未完成时首句已提交，后续句子等待播放结束。该结果证明主机不再等待模型全文，不是现场首声音频延迟的测量。

新增工具结果续轮流式、正文后工具/工具后正文混合拒绝、迟到工具取消测试；保留伪工具标记纠正、轮次取消、串行播放和机器人确认回归。正常工具夹具按新的互斥约定不输出正文，另用专门异常夹具覆盖混合输出。修正测试导入时命令行参数插入位置，使定向用例可正确运行。

本次结果：GCC 11 原生增量构建成功，17 项功能/集成 CTest 全部通过，其中 agent_dialogue 51 个用例通过（53.59 秒），总计 68.35 秒；vendor 未变更，未重复执行已有超时记录的 vendor_integrity。六个定向流式/异常回归亦通过。git diff --check 通过。

Web 已重启加载 build/native-gcc11/micoultra-agent，/api/state HTTP 200 且 alive=true。但当时 control/faces 均 connect_timeout，ADB 设备列表为空，主机未出现此前的板端有线网络接口；未确认本轮实体语音、视频或云端首声延迟。保持重连，需重新接通板端网络后现场体验。重启初始播放状态为 unknown，确认实际静音后可按面板流程确认空闲再唤醒。

## 2026-11-03：重连后复用旧气泡导致新播报文字不在底部

用户再次报告有 TTS 但 Web 缺文字。现场最新启动中的 speech.submitted 对应正文在 model.delta/model.done 和 Python 事件日志里均存在。隔离 Chrome 最小复现：旧页面已有 model/3 气泡及后续用户消息；服务重启快照的当前 turn 回到 1，但页面保留 messageNodes；新回复再次使用 turn 3，更新的是旧位置的气泡，底部最后一条仍为新唤醒。断言“最新气泡为正在播报的新回复”失败，输出顺序为 [新回复, 旧后续问题, 新唤醒]。这证明一条具体显示缺陷，不代表所有未显示现象都只有此原因。

修正为每次 web.snapshot 按服务端有界历史重新构建聊天和时间线，清理 DOM 与气泡索引，再恢复当前部分模型文本。最小复现改为 [新唤醒, 新回复]，断言通过。正式浏览器回归新增服务重启 turn 复用、重连恢复半句后继续 delta 追加，均通过；原有聊天布局、取消、转义、完成快照恢复及移动布局通过，JS 异常为 0。只改静态 JS，用户刷新页面加载即可，不重启板端或 Web。

本轮 thinking=true 实机记录：两次“退下吧”都完成 end_conversation，最终 conversation_ended；后续普通话语 ignored_asleep。第一轮 ASR Final 168325ms、首工具分片 170883ms、告别首字 174658ms、TTS 174659ms、播放 BEGIN 174939ms，首声事件延迟 6.614 秒；第二轮对应 191624/192919/194523/194595/194941ms，延迟 3.317 秒。第二轮工具调用于 193013ms 完整执行，续答思考首事件在 193567ms，正文在 194523ms。首声以板端 BEGIN 为证据，非外部声学测量。配置仍为 thinking=true，未再调整模型或退出逻辑。

### 2026-11-04：六麦与聆小糖基线确认，语速调整

用户明确确认更换声音与升级AIUIService成功。六麦原始日志、APK校验及ASR现场反馈见接口核查记录；当前不再沿用“四麦下ASR未恢复/音色身份未确认”的历史状态。按用户要求主机tts.volume显式20、tts.speed显式60，vcn保持x5_lingxiaotang_flow；可提交示例同步该非敏感设置，本机凭据配置继续Git忽略。只需重启Web，无需改SDK、升级板端或重新编译。新的语速听感尚待使用确认；六麦基线下AEC、插话、上位机完整对话及后续RK/执行层验收不能据此标记完成。当前状态和推进顺序见current-status.md。

### 2026-11-04：现场基础对话与播放验收通过

用户确认当前Web端到端对话与六麦基础播放/AEC/插话/停止恢复清单均通过。证据类型为用户现场反馈，未据此新增量化延迟或多条件测试结论；多人目标关联、长期稳定性和RK显示仍待推进。当前播报为LLM流式文字切完整短句、逐句TTS start、按板端播放COMPLETED推进队列，不使用同一TTS会话持续追加文本。后续任务见current-status.md。

## 2026-11-06：表情接口与三维投影首版

按用户最新要求，角色参考logs/Expressions/l.jpg，方法参考Bible Strong Avatar Lab。已实现C++ DisplayClient、AgentRuntime六状态映射、独立Android开发APK及本地JS/SVG三维曲面投影。WebSocket使用全量快照、epoch/sequence、4秒有效期、应用回执与重连；显示通信不控制任务或语音，端口占用不终止主程序。

离线测试覆盖36组有序状态切换、重复状态不重启、15分钟后眨眼、三维深度/背面裁剪、注视释放、旧epoch/序号拒收和真实WebSocket鉴权/回执超时。浏览器验证六状态与运行时重启、过期、暂停恢复；真实对话fixture补充提交不等于speaking、BEGIN才切speaking和回答后listening的断言。

网络ADB已安装独立com.flexiv.mico.expression包；RK回读LubanCat-4/Android12/WebView95/1920×1080。基础脸可见，C++离线端点到RK应用回执通过；5秒窗口提交151帧。未替换厂家AIUI服务，未启用或驱动机器人；未宣称真实语音同步、长期稳定性、完整并发负载或HDMI验收通过。完整接口、构建和验证命令见display-interface.md及../display/README.md。

最终开发APK在RK上逐一切换六状态并保存截图（build/expression-rk），随后5秒采样提交150帧；截图采集本身会增加帧间隔，因此不将截图阶段最大间隔当纯渲染性能。官方scrcpy v5.0.1镜像已在电脑打开并确认窗口可见（1280×720，Mico RK Expression Preview）；结束测试后RK留在明确标识的离线idle预览，限时C++离线服务已退出，未修改本机真实对话配置。原完整21项回归通过，故障隔离/参数收尾后的4项定向回归和隔离浏览器检查均通过。

### 2026-11-06：说话幅度变化

按用户要求，将固定正弦嘴形改为有界随机节拍包络，变化峰值、开合时长与短暂停顿，保留连续过渡和时间采样可重复性。幅度上下限与40节拍变化/连续性测试通过；隔离浏览器检查通过，APK已更新到RK并完成六状态检查，投屏切至speaking供观察。当前不采样麦克风或TTS PCM，不宣称音频同步口型。

### 2026-11-06：一个状态的多个expression

用户指定以avatars.bible-strong.app中Animations下的expression为参考。已核对在线发布数据，idle采用00→08，listening采用10→01→19，thinking采用08→16→14→17→05；保持时间分别5200/2300/2300ms，每步500ms过渡。几何参数按现有Mico脸独立适配，代码不引入上游运行时。

本地引擎增加共享expression库、steps时间轴、循环与步骤诊断显示。单元验证每个步骤及三个循环、循环边界连续、中途error打断、重复状态不重启、缺失引用/非法时长拒收；原说话随机嘴形测试保留并通过。浏览器渲染、状态过期及重连检查通过。最终APK已在RK上完成三个状态全部10个步骤的实际时间检查与截图（build/expression-rk）；5秒采样提交150帧，当前留在idle循环预览。首次长截图检查的调试连接中断，应用无异常日志；关闭CDP客户端协议ping后完整复测通过，不将首次中断记作通过。

### 2026-11-06：恢复投屏与真实语音联调入口

用户反馈投屏断开并要求启动Web。实测ADB offline，投屏/Web/Agent进程均未运行；网口enp0s31f6为NO-CARRIER、共享地址缺失，RK三端口不可达。用户重新插好网线并确认供电后，恢复MICOUltra-Shared及ADB。启用私有display配置，保持模型凭据及robot.mode=disabled；Web以build/native-gcc11程序真实连接19199/9090，RK切换到真实表情端点。验证控制/视频ready、Web健康、摄像头HTTP200、投屏窗口可见。

Web与投屏改由独立systemd用户临时服务持有，异常退出可重试；投屏脚本增加有界TCP ADB重连。运行环境的链路失败已有明确红/绿检查，未人为拔线重复中断用户语音联调。启动后的unknown播放状态保留，须实际静音后人工确认；本次不代替用户宣称语音交互与物理声画同步已验收。

### 2026-11-06：expression随机切换间隔与代码交接

按用户要求，idle/listening/thinking的切换起点间隔改为3000～10000ms随机采样，包含500ms过渡；顺序不变，每轮新取值。采用有界随机时间块和可重现种子，随机访问与24小时采样不依赖此前帧数。测试覆盖范围、跨轮变化、连续边界、重复状态不重启、随机访问可重复性、缓存上限及非法区间拒收；保留固定时长定义兼容测试。新增display-code-map.md，说明电脑源码、Android外壳、RK APK/Assets以及接口归属。

本次单元与浏览器检查通过，APK已更新到RK真实联网模式。只读采样观察到idle当前间隔9556ms，5秒内remaining减少约5000ms且步骤未被心跳重置，提交150帧。Web和投屏服务保持active，未重启语音Agent。


### 2026-11-06：idle九项随机与thinking随机起点

用户要求idle从9个可复用expression中抽取，thinking从skeptical-left或skeptical-right随机开始，并打开手选状态调试界面。实现selectionMode=shuffle和startExpressions；idle逐轮打乱并避免相邻重复，thinking旋转既有循环。3～10秒间隔及500ms过渡保持，speaking随机嘴形保持。

单元检查覆盖九项候选的首项采样、每轮覆盖、无相邻重复、左右两种thinking起点、跨状态连续与旧固定顺序兼容；浏览器及RK基本检查通过。最终APK已在RK进入preview=true，手选按钮可见，idle实际候选数为9；本次5秒采样提交151帧。Web与投屏服务继续运行，表情当前为用户要求的离线调试模式。


### 2026-11-06：idle与working表情分池

按用户授权分配9个可复用预设，idle使用6项轻松/好奇表情，working使用5项注视/专注/思考表情，attentive-left及glance-down重叠。两者按各自池逐轮打乱，避免相邻重复，3～10秒间隔包含500ms过渡。working接入同一时间轴，不改变Agent真实任务状态判定或thinking随机起点。

单元检查扩展到working的固定定义兼容、随机时长、轮次覆盖、连续打断与缓存约束，并核对两池并集覆盖9项、交集为2项。浏览器与RK检查通过，APK已更新；RK回读working候选5项，本次当前间隔7777ms，5秒提交150帧。调试预览停在working，Web语音服务继续运行；按钮预览不触发机器人动作。
