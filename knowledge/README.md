# Mico 本地知识库

这里保存可直接回答问题的本地事实。知识内容、来源记录和维护说明分别管理；正文不依赖外部网页，不包含超链接。来源名称用于追溯，不要求模型打开网站。

## 目录

```text
knowledge/
  README.md                         范围与内容索引
  MAINTENANCE.md                    编写、核查与更新流程
  CHANGELOG.md                      资料变更记录
  sources/
    registry.md                     来源台账及已提取事实
  content/                          唯一运行检索区
    company/flexiv-company.md        公司背景
    products/enlight-arm.md          单臂介绍与参数
    products/mico-product-family.md  系列关系
    project/mico-ultra-build.md       本机身份、结构与未知项
    applications/mico-ultra-demonstration.md  官方案例
```

## 适用范围

收录非夕公司、Enlight 单臂、MICO 系列、本项目 Mico Ultra 与官方应用案例。产品参数、项目确认和展会案例分别陈述，不能互相推导。本机整机参数未知时直接说明尚未确认；静态资料不能证明设备当前连接、工具权限或动作能力。

## 使用方式

配置 knowledge.directory 为 knowledge，启动后递归读取 content 内的 Markdown。维护文件与来源台账不参与检索；也可直接配置内容目录。修改后重启服务。每条返回标题、相对内容路径、来源名称、核查版本、权威类型及正文。

目录组织借鉴 GitHub 上 MkDocs 的按主题分区、GraphRAG 的内容与配置分离方式，仅保留当前小型语料需要的层次。没有引入站点生成器或向量数据库。
