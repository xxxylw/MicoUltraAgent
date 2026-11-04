# 本地知识库

2026-11-02。第一版由独立 C++ `KnowledgeBase` 和 `search_knowledge` 工具组成，不使用向量数据库。首批资料为非夕公司、Enlight、MICO 系列、本项目 Mico Ultra 结构及官方演示，来源核查见 [资料记录](knowledge-sources.md)。

## 调用路径

用户问产品或公司问题 → 模型调用 `search_knowledge({"query":"Mico Ultra 双臂结构"})` → ToolContext → KnowledgeBase 独立工作线程 → 带来源的 tool 结果 → 模型回答。日常聊天无需查库。运行入口创建模块并注入 AgentRuntime；工具不直接读盘，资料不提升为 system 指令。

检索在本地执行；命中的资料会随本轮工具结果发往已配置的云端模型。工具结果保留标题、source、revision、authority 和原文片段，日志/Web 也能看到来源。检索本身不访问互联网、不执行机器人动作，静态产品资料不证明设备当前状态。

## 资料与配置

`knowledge/content/` 下按 company、products、project、applications 分类，每个 Markdown 文件为一个短知识条目，格式：

```markdown
# 条目标题
source: 非夕官方公司介绍
revision: checked-2026-11-02
authority: official
keywords: 非夕 Flexiv 公司 company

经来源核查后的简要事实。
```

`authority` 为 `official` 或 `project`。本机两只 Enlight 组成双臂轮式 Mico Ultra 的结构来自用户确认，使用来源名称“项目负责人确认：Mico Ultra 整机结构”，不伪装成官网规格。ENLIGHT L 单臂参数与本机整机参数分别说明；本机未知参数明确保留未知。

在配置中设置 `"knowledge":{"directory":"knowledge"}`，并在 `tools.enabled` 中加入 `search_knowledge`。目录相对进程工作目录解析，也可使用绝对路径。Web 从仓库根目录启动即可；独立安装包把资料安装到前缀的 knowledge/，从该前缀运行或设置绝对目录。目录为空字符串时禁用模块，空目录不向模型暴露工具。配置或资料修改后重启服务。

## 检索和边界

启动时读盘建立不可变索引；最多 64 个文件、合计 256KiB，每条正文最多 3500 字节，拒绝符号链接和缺失来源的文件。首版人工按主题拆短条目，不自动索引整个 docs 或聊天记录。递归扫描 content 分类目录，拒绝符号链接；目录最多 64 个，嵌套最多 8 层。

查询长度最多 256 UTF-8 字节。英文按单词、中文按相邻双字检索，标题和关键词加权，最多返回 3 条，片段数组合计不超过 6000 字节。没有命中时返回 `no_match` 和空列表；不靠全文兜底强行回答。冲突资料可以同时返回，保留各自来源并提示不要合并成一个未经证实的结论。此方法适合小语料，不承诺语义同义词召回；用关键词补充常见别名，资料扩大后再评估向量检索。

搜索采用单工作线程，最多 4 个待交付请求；结果回共享 Asio executor，并再次检查轮次有效性。旧轮次结果不能续接新对话，关闭时排空工作，不阻塞语音网络回调。实时连接、动作清单和执行结果仍由对应运行工具提供。

## 验证

`knowledge_base` 测试覆盖公司中文问题、英文 Enlight、项目结构优先命中、未知参数范围、无关问题无命中、来源与长度上限、异步工具分发、取消、并发上限、冲突和坏资料。`agent_dialogue` 新增真实 C++ 检索到 tool 消息再续接本机 TLS 模拟模型的测试，不访问云端或执行实机动作。

手动检索：

```bash
build/native-gcc11/tests/knowledge_base_test knowledge 'Mico Ultra 双臂结构'
```

语音试问：“非夕是什么公司？”“你的两只机械臂是什么？”“Enlight 和 Mico Ultra 是什么关系？”“你有多长续航？”最后一个问题应说明本机续航未确认。

本次结果：GCC 11 原生构建成功，17 项功能/集成回归全部通过；Web 启动确认加载 5 个条目，语音与视频均连接。GCC 12 的本机内部崩溃及替代构建命令见 [构建说明](build-workflow.md)。真实云端模型与语音问答仍待现场确认，不用模拟模型结果代替。

## 2026-11-04：知识目录整理

knowledge/README.md 为入口，MAINTENANCE.md 记录维护规则，sources/registry.md 保存提取后的来源事实，CHANGELOG.md 记录变更。加载器优先读取配置目录中的 content，维护文件不参与检索；直接配置内容目录及旧式平铺语料仍可用。条目 ID 改为相对于内容根目录的路径，避免分类下同名文件混淆。知识库内不保留超链接，来源字段使用可读名称。
