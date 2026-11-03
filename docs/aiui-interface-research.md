# AIUI 接口核查记录

日期：2026-10-23。本文记录官方文档依据，后续实机结果见 README。

## 主要来源

[多模态交互套件开发手册](https://aiui-doc.xf-yun.com/project-2/doc-398/)，页面标注更新于 2025-06-03。

核查时浏览器读取超时，随后通过 curl 获取完整 HTML。因本地证书链问题，公开页面读取使用了 `-k`；未提交凭据或用户数据。

## 文档支持的能力

- UARTService 双向转发 AIUIService 结果和上位机命令；AIUIService 负责唤醒、端点检测、离线命令词与云端通信。
- UART1 参数为 115200、8N1、无流控；socket 端口为 19199。
- 消息包含二进制帧、消息 ID、小端长度、校验和、ACK 与重试。AIUI 结果为 GZIP 压缩的 UTF-8 JSON，不能直接发送裸 JSON。
- `aiui_event` 包含 eventType、arg1、arg2、info 与 result。`sub_filter` 支持 `iat`、`nlp`、`asr`、`tpp`；增量识别与终态字段需结合固件确认。
- AIUIProductDemo 可选，`{"type":"aiui_cfg","content":{"launch_demo":false}}` 可关闭其启动。这是持久配置，会重启服务，不应每轮发送。
- 关闭演示应用不代表停止 AIUIService 或关闭云端 NLP。事件过滤只控制结果上报，纯 ASR 能力链需针对实际版本确认。
- 外部文本 TTS 支持 `start`、`pause`、`resume`、`stop`。逻辑消息如 `{"type":"tts","content":{"action":"start","text":"Hello"}}`，传输前需封装协议帧。
- `tts_event` 中 eventType 0 表示合成开始，1 表示合成结束并带错误码；不能直接当作扬声器播放完成。
- stop 可用于软件取消，但自然插话仍需实测 AEC、唤醒、端点、播放及过期模型输出处理。
- 9080 端口向上位机输出板端音频：16 kHz、16 bit、单声道及 VAD 0/1/2/3；不是已确认的 PCM 播放输入口。

补充来源：[AIUI 参数配置](https://aiui-doc.xf-yun.com/project-1/doc-13/)、[识别与控制协议](https://aiui-doc.xf-yun.com/project-1/doc-367/)、[流式识别](https://aiui-doc.xf-yun.com/project-1/doc-28/)。

## 架构判断

板子可以提供唤醒、ASR、TTS，上位机管理模型、知识检索、会话和机器人工具；模型与索引不需要运行在板上。

口述动作名称先映射到允许的 plan，保存精确参数并请求确认，执行前复核状态。识别和执行请求都需要去重。模型不能生成任意控制代码，也不能自行声明可信的用户确认。

Flexiv 接口由主任务另行核查，参考 [RDK 2.1 Robot 文档](https://www.flexiv.cn/software/rdk/api/v2.1/classflexiv_1_1rdk_1_1_robot.html)，实际代码按安装版本适配。

## 待验证项

确认设备与手册对应关系、ASR/TTS 授权及联网要求、离线发音人、音频接线与电平、头部控制接口、RDK 配置、允许调用的 plan 和 MICOUltra 权威资料。

## 2026-10-27：本套件的 AEC 与回采依据

已读取用户提供的 doc395/396/397/398 正文。其中 [平台功能使用手册](https://aiui-doc.xf-yun.com/project-2/doc-397/)第 2.2 节“USB声卡回采接入”明确说明回采接线、功放后与扬声器相同信号的接入、增益/失真/时延检查和声卡第 3、4 位拨码增益调整。[白皮书](https://aiui-doc.xf-yun.com/project-2/doc-395/)列回声消除 -25dB 为标配，且配件包含回采线；这不证明现场接线与效果已合格。

四份文档正文中未找到当前 socket 可直接使用的 AEC 开关或 channel_filter 设置办法。具体证据、图片及后续核查方法见 [套件 AEC 文档核查](aiui-aec-research.md)。优先按本套件 USB 声卡回采说明核对实物，不直接沿用其他 RK 板型配置。


## 2026-10-30：TTS 发音人与语速参数

依据[本套件开发手册](https://aiui-doc.xf-yun.com/project-2/doc-398/)“文本合成”命令，content.parameters 为可选合成参数对象；[主动合成说明](https://aiui-doc.xf-yun.com/project-1/doc-23/)列出 vcn、speed、volume、pitch。C++ Speak 现将配置的 vcn（非空时）、speed、volume 以字符串值放入该对象，所有自动回答与手动播报共用入口；stop 消息不携带合成参数。

用户指定聆小糖（x5_lingxiaotang_flow）、volume=40、speed=60，写入示例与被忽略的本机配置。[发音人列表](https://aiui-doc.xf-yun.com/project-1/doc-93/)说明聆小糖仅在极速超拟人交互链路支持，并需在平台激活；[SDK 配置](https://aiui-doc.xf-yun.com/project-1/doc-13/)说明极速超拟人链路需 6.8.xxx 及以上。本项目历史实机记录为 6.6.0001.0046，故仅传参不能保证支持该音色，未自动修改板端 APPID、链路或升级固件。


本次短句实机检查：Web 手动播报收到 HTTP 202，随后板端上报 synthesis_started 与 synthesis_ended（error=0）。这证明本次请求成功合成，不证明固件实际采用指定音色或精确执行各参数；聆小糖音色、音量和语速的听感仍待用户确认。Web 控制通道就绪，状态与视频帧 HTTP 200；未修改板端持久配置或执行机器人动作。


### 2026-10-30：聆小糖听感核查与参数调整

用户反馈音色不符，vcn 复核为 x5_lingxiaotang_flow 无拼写差异；本机与示例配置改为 speed=50、volume=30，重启 Web 加载，无需编译。只读 ADB 回查 /sdcard/AIUI/cfg/aiui.cfg：tts.engine_type=cloud，tts.voice_name=x4_lingxiaoying_em_v2（聆小樱），tts.play_mode=sdk；global.scene=main，未显式配置 global.aiui_ver=3，audioparams 未指定发音人。APK 版本为 AIUIService 1.1.0.e2afabc4、UARTService 1.27.e2afabc4，不能将 APK 版本当作 SDK 版本；历史 SDK 记录仍为 6.6.0001.0046。

这是当前板端默认配置的证据，不证明每次主动 TTS 实际采用的音色。官方聆小糖仅支持极速链路，SDK 6.8+ 且 global.aiui_ver=3 的要求见[链路配置说明](https://aiui-doc.xf-yun.com/project-1/doc-798/)；版本/链路/激活兼容性尚待核实，不能根据 ACK 或合成 error=0 宣称聆小糖切换成功。近期 logcat 未找到可用的实际 vcn 记录，因此未复现并锁定音色不符的唯一原因，未试改 voice_name 别名或自动升级服务。

验证：--check-config 回读新参数正确；现有本地协议集成测试 IntegrationTests.test_tts_parameters 通过，证明参数进入 content.parameters。新参数短句实机返回 synthesis_started/synthesis_ended error=0，控制通道就绪；听感仍待现场确认。未修改板端 APPID、链路、默认音色或固件，机器人保持禁用。


### 2026-10-30：板端 SDK 升级准备（等待适配安装包）

用户授权升级板端并验证聆小糖。通过 ADB 回读现有 AIUIService APK，从 arm64-v8a 和 armeabi-v7a 的 libaiui.so 均提取到 SDK 版本 6.6.0001.0046，确认此前历史版本仍在使用；主板 ro.product.model=LubanCat-4，主要 ABI=arm64-v8a。APK 版本分别为 AIUIService 1.1.0.e2afabc4、UARTService 1.27.e2afabc4、ControlService 1.29.e2afabc4、AIUILauncher 1.4.e2afabc4。

升级前备份在 logs/board-upgrade-20261030-172428/：四个服务 APK（含 pm path 记录的安装路径）、/sdcard/AIUI/cfg 与 /sdcard/AIUI/mmsp/cfg。8 个备份文件已生成 SHA256 清单，APK ZIP 完整性校验通过。备份目录权限 0700、文件权限 0600，并由 .gitignore 排除；包含私密配置，不应提交或公开分发。此备份不等同完整设备镜像或应用私有数据备份，尚未验证回退安装。

检查本机 workspace/Applications/Downloads/Documents 与板端 /sdcard 未找到新版 APK。核查官方套件/SDK说明，并下载 [RK3588S 套件手册](https://aiui-doc.xf-yun.com/project-1/doc-817/)公开附件，只含规格书、使用手册、白皮书三个 DOCX，不包含升级软件。官方 [新版套件说明](https://aiui-doc.xf-yun.com/project-1/doc-816/)注明旧版升级 2.5.1 时涉及语义字段不兼容和新 APPID；不能将套件应用版本、APK versionName 与 AIUI SDK 版本混为一谈。

当前缺少厂家为本套件提供的、包含 SDK 6.8+ 的签名服务升级包及兼容说明；若要求迁移应用，还需可用的极速链路 APPID/凭据和聆小糖激活配置。已向用户询问下载链接或本地包路径。本次未执行安装、卸载、板端配置写入或服务重启，未宣称完成升级或完成升级后音色测试。Web/状态与视频接口均 HTTP 200，控制和视频通道 ready。

取得升级包后的验收顺序：核对来源/哈希、包名/签名、ABI、SDK版本、配套服务和回退办法；按厂家流程备份补充数据并安装；配置与云端应用匹配的极速链路；重启回读实际 SDK 和配置；验证握手、ASR终态、人脸/JPEG、TTS与播放起止、stop/覆盖及插话；使用 x5_lingxiaotang_flow、speed=50、volume=30 测试，并结合实际引擎参数或音频参考和现场听感确认音色，不能仅凭合成 error=0 判断成功。


### 2026-10-30：补充公开 SDK 下载渠道

继续检索发现公开 Maven Central 构件 cn.xfyun.aiui:AIUI:6.8.0003.0011；直接请求官方仓库元数据确认 latest/release 均为该版本，更新时间字段为 20260324055418。公开地址：https://repo.maven.apache.org/maven2/cn/xfyun/aiui/AIUI/6.8.0003.0011/AIUI-6.8.0003.0011.aar 。此前“缺少适配套件安装包”的结论不能被理解为“SDK 无公开下载渠道”。

已下载到 logs/board-upgrade-20261030-172428/candidates/AIUI-6.8.0003.0011.aar，9,410,948 字节，SHA256=f205e01e1b21ffce60c29592fc9c3df5e028a185195f2b1d48560b801cd8874e。ZIP 完整性通过，包含 arm64-v8a/armeabi-v7a 的 libaiui.so 与 libvtn_mic1.so，从 arm64 库提取到 SDK 版本 6.8.0003.0011；包内没有 APK。这是 Android 集成用 AAR，不是已适配本套件的 AIUIService/UARTService 升级安装包。

公开示例仓库 https://github.com/IflytekAIUI/DemoCode 的完整递归文件清单中未找到 AIUIService、UARTService 或 APK/AAR；仅发现示例中的旧 libaiui.so。公开二进制分发与完整引擎源码开放应区分，不能根据示例仓库或 Maven 元数据的许可证就推断板端服务及全部引擎源码可用。当前尚未拿到本套件可重建的服务源码/签名或兼容的升级 APK，因此未替换库、重签服务、安装 AAR 或修改板端。SDK 候选包已取得，板端升级和新音色验证仍待服务集成条件满足。


### 2026-10-30：板端登录配置与完整服务包入口补充

再次只读检查当前 /sdcard/AIUI/cfg/aiui.cfg：login 对象仅有 encrypt_login 字段，没有明文 appid/key/api_secret。本次未输出或解密该字段，不据此推断原应用归属；此前无法从明文读取 APPID 的原因应明确为加密登录配置，而非没有应用登录信息。切换自有应用需使用厂家支持的配置导入/替换流程，确认加密登录与明文登录的处理方式，不盲目混配。

[官方评估板软件包说明](https://aiui-doc.xf-yun.com/project-1/doc-33/)明确完整包 bin 目录包含 AIUIService、UARTService 等服务和安装脚本，sample 包含部分服务示例源码；因此不能断言 AIUIService 无网络下载渠道。应在 AIUI 控制台资源下载中核查完整评估板/套件软件包及版本，当前已下载的 Maven AAR 不包含这些 APK，仍未取得并验证适用于当前 RK3588S 多模态板且含 SDK 6.8+ 的完整服务包。

云端接入依据：[本套件使用手册](https://aiui-doc.xf-yun.com/project-1/doc-817/)提供回读配置、修改登录信息、推送并重启流程；[应用发布说明](https://aiui-doc.xf-yun.com/project-1/doc-4/)区分 main_box 测试环境与 main 已发布环境。用于聆小糖的新应用还必须与板端极速链路相匹配；用户自行创建云端应用不等于旧 SDK 自动升级。本次未写入板端配置或替换应用。


### 2026-10-30：用户下载的 Linux SDK 包兼容性核查

实际文件 /home/qiruihuang/Downloads/Linux_aiui6.8.0003.0011_abb0f3b1.zip（16,174,106 字节），SHA256=c7d81784c87b39820dacfd34b03f35fc342afbcdf5f790dc8da218801906082d。ZIP 完整性通过，共 69 项；README 明确为 Linux SDK，libs/x64/libaiui.so 的 ELF machine=62（x86-64），libs/x86/libaiui.so 的 machine=3（i386）；不含 ARM 库或 APK。文件未解压到 vendor 或推送板端，未执行示例程序。

ADB 回读当前板端为 LubanCat-4，Android 12、API 32、arm64-v8a。这一 Linux x86/x64 SDK 与板端 Android ARM64 不兼容，不能用于替换当前 AIUIService 内的库或作为服务升级包。它可以作为 Ubuntu 上位机接入讯飞的开发材料，但属于另一条集成路线，不能据此宣称板端升级完成。继续板端方案需要适配 RK3588S 多模态套件、包含 SDK 6.8+ 的 Android AIUIService APK 及配套服务版本说明；普通 Android AAR 同样不是可直接安装的服务包。


### 2026-10-30：用户下载的 Android SDK 包核查

Android_aiui6.8.0003.0011_abb0f3b1.zip（14,665,272 字节），SHA256=d8b3476f99affd6f91fe1b9a9177fed616b128a593d17034c7a293059c55acf5；ZIP 完整性通过，共 438 项。包含 AIUI.jar、arm64-v8a（ELF machine=183）与 armeabi-v7a 的 libaiui.so，从两份库均提取到版本 6.8.0003.0011。系统、架构与目标 SDK 主版本匹配，但它仍是集成开发包。

包内没有 APK、AIUIService/UARTService/MMSP 工程或安装脚本；示例为 AIUIChatDemo、AIUISimpleDemo、CppAIUIDemo，Android manifest 的包名为 com.iflytek.aiui.demo.chat，不能当作现有 com.iflytek.aiuiservice 的更新。ChatService 属于示例聊天服务，不是套件 AIUIService。此次未运行示例、替换板端库或修改凭据；SDK 开发材料已齐，仍需适配的服务 APK 或可重建现有服务的源码与构建/签名条件。后续不应再要求用户重复下载普通 Linux/Android SDK，应明确获取多模态套件服务升级包。


### 2026-10-30：AIUIService/UARTService 公开下载专项搜索

再次按 APK 名称、Android 包名检索公开网页；通过 GitHub API 检查 IflytekAIUI 账户仓库，aiui_framework 完整目录无服务/APK，releases 为空；DemoCode 先前完整目录核查同样未发现服务安装包。检索结果不足以证明安装包从未公开，仅能报告未找到可验证且适配本板 SDK 6.8+ 的公开直链。

官方 [平台使用手册](https://aiui-doc.xf-yun.com/project-2/doc-397/)指向[语雀多模态 Demo 下载](https://www.yuque.com/iflyaiui/zzoolv/xk9rpv)。网页正文经公开 markdown 导出可读，列 TcpDemo_1.4.0、AndroidSocketVideoDemo、串口工具、socket Python/Java demo 等附件；未列 AIUIService/UARTService 升级 APK。尝试获取 TcpDemo_1.4.0 与串口工具附件均返回“登录 · 语雀”的 HTML（非 ZIP），未绕过登录，未声称核查了附件内部文件。官方文档的完整评估板包包含服务 APK，仅说明产品包内容，不能据此保证当前用户控制台的普通 Android 资源下载有适配的完整套件服务包；需以实际下载条目或厂家包验证。没有安装或修改板端。

### 2026-11-03：厂家 mic4 1.3.0 升级包核查

厂家提供 `/home/qiruihuang/Downloads/mic4_1.3.0.fcacca0d.zip`，SHA256 为 `64cd43175051be66b0b51097adc59c3b691a69079be77bfebe5aa13f8c1f8d01`，ZIP CRC 完整性检查通过。包内有 AIUIService 1.3.0、UARTService 1.27（文件名注明 Lubancat4）、ControlService 1.29（文件名注明 mic43588）、AIUILauncher 1.4、TcpSampleDemo 和安装/卸载脚本。AIUIService 的 ARM64 与 ARMv7 libaiui.so 均含版本串 `6.8.0002.0042`，满足极速链路的 SDK 主版本要求；这不是已经实机运行的版本。

已通过公开 Markdown 导出读取[厂家版本说明](https://www.yuque.com/aiui/robot/mvzdvdeh7vxqqhp9)：机器人多模态对应 mic4_1.3.0.fcacca0d 等版本，支持切换声学降噪/语音唤醒模式、极速链路及最高三人；页面前提为 Windows 电脑连接 3588s 调试线。包内另有 Linux shell 脚本，但尚未执行或验证其效果。

新包四个服务 META-INF/CERT.RSA 中证书的 DER SHA256 均为 `2d370c21f5dfd553d2a796314b70925fb38adeef90864c920bbbbb12887d3522`；10 月 30 日旧备份对应四个服务均为 `2ce358bbab1a879fb52ac6f04312fa872a019755441b22e9854436c0469690b3`。这是证书提取比较，并非完整 APK 签名验证；常规覆盖更新可能因签名不同失败，需核对当前包、系统安装位置及迁移方式。

卸载脚本会删除系统服务目录、卸载服务并删除整个 `/sdcard/AIUI`；安装脚本包含 root、remount、写系统目录、删除 `/data/app_version` 和重启，未提供保留配置的完整迁移保证。不能直接执行一键卸载；先补充当前备份及回退检查，保留加密登录、AIUI/mmsp 配置并确认资源兼容。新 ZIP 的 AIUI 目录没有现有登录配置；音色激活与云端应用匹配仍须验证。SDK 达到 6.8 不等于聆小糖或 speed 已实机生效。

结论：此前缺失的套件服务升级包已取得，具备进入升级准备的材料；实际升级前仍需核对当前板端安装状态、处理签名迁移、确认云端极速链路与音色授权。尚未安装、卸载、写板端配置或重启设备。REA 已确认 ZIP 身份；APK 声明分析受缺少 JADX provider 限制，未宣称完成 manifest 或完整签名校验。

### 2026-11-03：实机尝试升级与回退

用户授权使用厂家 mic4 ZIP 升级。USB ADB 序列号 f4967f5c66e13427，Android 12 LubanCat-4；adb root 与 remount 成功。先保存完整 /sdcard/AIUI、四个 APK、设备信息，额外保存服务私有数据和系统 Launcher，目录 logs/board-backup-20261103-110841/，由 Git 忽略。私有 tar 原始流含六条 Android tar 提示，已去除提示生成 private-data-clean.tar，主机解析确认 47 条目；恢复普通文件/目录，Android 管理的 lib 链接不覆盖。

逐项卸载旧核心服务后，安装新 UARTService 被 Android 拒绝：`INSTALL_FAILED_SHARED_USER_INCOMPATIBLE: Package com.iflytek.aiui.devboard.uartservice has no signatures that match those in shared user android.uid.system`。这不是 Linux 脚本或 USB 问题；使用 Windows BAT 同样不能绕过 Android shared UID 签名要求。未绕过系统签名校验、未刷系统镜像。新包资源及新 SDK 未部署。

已立即恢复原 AIUIService、UARTService、ControlService 和系统 Launcher，恢复四个服务私有数据及 SELinux 标签，重新启动 Launcher。AIUI/cfg 与 AIUI/mmsp/cfg 和升级前快照逐字节一致；四个服务进程均运行，AIUIService 版本 1.1.0.e2afabc4，10.42.0.50:19199 TCP 可连接。真实 ASR/TTS、视频及音色未完成本轮验收，不能把 TCP 可连接等同于整机验收。新增文件已重新纳入 sha256.json；操作结果见 upgrade-commands.log。

下一步需厂家提供与当前系统平台证书兼容的服务包，或说明该包要求的配套系统镜像及官方迁移/回退流程。此前“签名不同可能需要卸载重装”的判断不足：实机确认还存在 android.uid.system 的平台签名限制，不能通过普通卸载重装解决。

### 2026-11-03：厂家 LubanCat 重签包 `(2)` 升级成功

用户提供 Downloads/MICOUltra_Materials 下两个候选并授权尝试升级。通过 REA open_binary 确认 ZIP 身份；`mic4_1.3.0.fcacca0d(1).zip` 的 SHA256 为 `64cd43175051be66b0b51097adc59c3b691a69079be77bfebe5aa13f8c1f8d01`，与先前失败包完全相同，不重复安装。`mic4_1.3.0.fcacca0d(2).zip` 的 SHA256 为 `af6a8fa125964f052649adf906d04c3d9e1e4fd7192006cf21e07a68c197692f`；两个 ZIP CRC 检查均通过。

`(2)` 中 APK 文件名为 Lunbancat/lunbancat，五个 APK 的 META-INF 证书 DER SHA256 均为 `2ce358bbab1a879fb52ac6f04312fa872a019755441b22e9854436c0469690b3`，与本次从设备新拉取的旧 APK 证书一致。此证书比较不是完整离线签名验证；实际安装通过 Android 签名校验。内置 ARM64/ARMv7 libaiui.so 版本为 6.8.0002.0042。Android 二进制 manifest 解析确认真实包名、版本、sharedUserId=android.uid.system；JADX provider 未配置，未声称完成反编译。

USB ADB 最初为空，但网络 ADB `10.42.0.50:5555` 可连接；核对 ro.serialno=f4967f5c66e13427、LubanCat-4、Android 12。升级前停止原 Web 和服务，保存新备份 `logs/board-upgrade-20261103-160710-lubancat2/`：完整 AIUI 目录、五个旧 APK、私有数据和原系统 Launcher；私有 tar 以相对路径创建，主机解析 48 条目通过，APK ZIP 校验通过。初始 87 个文件约 569MB，目录 0700、Git 忽略，后续检查记录已补入 SHA256 清单。

| 组件 | 升级后实际版本 | 更新方式 |
| --- | --- | --- |
| AIUIService | 1.3.0.fcacca0d | adb install -r -g，保留数据 |
| UARTService | 1.27.fcacca0d | adb install -r -g，保留数据 |
| ControlService | 1.29.fcacca0d | adb install -r -g，保留数据 |
| AIUILauncher | 1.4.fcacca0d | 普通覆盖被 persistent 系统应用限制拒绝；remount 后替换已备份的 /system/app/AIUILauncher/AIUILauncher.apk，设置 root:root/0644、restorecon，哈希核验后重启 |
| TcpSampleDemo | 保留旧版 | 新包 targetSdk=21 低于旧版 26，Android 拒绝覆盖；未为可选调试示例卸载或清空数据 |

未运行一键卸载、不删除 /sdcard/AIUI、不刷 Android 系统镜像。重启后四个实际安装 APK 的设备端 SHA256 与 `(2)` 候选逐一匹配；四个服务进程均运行。AIUI/cfg 与 AIUI/mmsp/cfg 在安装后、重启后均和备份逐字节一致。读取正在运行的 AIUIService PID 1563 的 maps，拉取实际映射的 lib/arm64/libaiui.so，确认 SDK 6.8.0002.0042，证据见 running-sdk.json；这次已经是实际运行版本。

Web 已恢复，control/faces 均 ready=true，HTTP 状态及真实 JPEG 均 200。通过现有 Web 手动播报“板端服务升级检查。”，HTTP 202，合成开始/结束均 error=0；板端播放 BEGIN/COMPLETED 记录见本次原生日志。未调用云端大模型或机器人动作，实际听感、ASR、打断及新音色仍需现场验收。

保持原云端登录与链路：global.scene=main，未显式设置 global.aiui_ver，tts.voice_name=x4_lingxiaoying_em_v2、engine_type=cloud、play_mode=sdk。新版 SDK 条件已满足，但尚未配置并验证极速链路或聆小糖激活，不能把安装成功等同于聆小糖已生效。

### 2026-11-03：自有应用极速链路接入及音量调整

用户提供 AIUI 应用凭据并要求继续配置。凭据仅保存在 Git 忽略的 logs/aiui-speed-login.json（0600）和目标板配置，不在文档/日志摘要中回显。切换前再次保存 AIUI/MMSP 配置，备份为 logs/speed-link-20261103-163235/，目录 0700。

按官方配置格式将 login 整体替换为 appid/key/api_secret，不与旧 encrypt_login 混配；global.scene=main_box、global.aiui_ver="3"，header.prot_interact_mode=oneshot，tts.voice_name 与 tts.vcn 均指定 x5_lingxiaotang_flow，其余硬件、录音与多模态设置保留。写入哈希核验后重启，回读字段与预期一致。

Web 已恢复语音/视频连接。测试文本“你好，我是米可。这是聆小糖音色测试。”提交至播放 BEGIN 551ms，合成开始/结束均 error=0，并收到播放完成事件；本次验证使用新应用配置和极速链路，未请求百炼大模型或机器人动作。用户确认听到声音，但不能确认音色变化，反馈声音偏大；因此不宣称聆小糖音色已通过听感验收。

本地主机配置此前无 tts 段，实际使用默认 speed=50、volume=50 且未显式传 vcn。根据用户反馈，新设 tts.vcn=x5_lingxiaotang_flow、tts.volume=20，speed 保持 50；重启 Web 后 --check-config 核对一致。第二次测试“我把声音调小了，现在这个音量合适吗？”合成起止均 error=0，提交至播放开始约 655ms。音量舒适度、音色身份、ASR/打断及连续对话待用户现场确认。thinking 配置未改。

官方依据：[极速链路配置](https://aiui-doc.xf-yun.com/project-1/doc-798/)、[通用登录配置](https://aiui-doc.xf-yun.com/project-1/doc-13/)、[发音人及激活说明](https://aiui-doc.xf-yun.com/project-1/doc-93/)。当前测试环境为 main_box，后续是否切 main 需与平台发布状态匹配，不能直接覆盖。

### 2026-11-03：极速链路后有 VAD 无 ASR，语音通道验证恢复

用户报告说话无文字。现场 Web/control/faces 正常，日志连续出现 VAD BEGIN/END，但 faceId 均为 -1，ASR Partial/Final 为 0；不是仅浏览器漏显示。只读 Android 日志未找到明确鉴权/识别错误，不能仅凭 TTS 成功断定麦克风识别已通过。

诊断证据在 logs/asr-diagnosis-20261103/（0700、Git 忽略，含私密配置，勿提交）：

1. 单一 TCP 探针发送官方 CMD_WAKEUP=7，观察到 EVENT_WAKEUP=4、EVENT_STATE=3/arg1=3，现场用户说“123”仍未收到 IAT。探针约30秒，随后恢复 Web。
2. 从厂家 factory_test 的 16k/16bit/8ch 固定样本抽取能量最高的第4路，使用 CMD_WRITE=2 分片写入单声道、CMD_STOP_WRITE=3 结束，收到预期“你叫什么名字？”的 sub=iat（ls=true），并有服务端连接和语义结果；总计199个 ACK。说明当前应用和极速云端 ASR 可工作，故障范围缩小为真实拾音到 SDK 写入路径。不是用模拟模型替代硬件测试。
3. 静态核查 `(2)` AIUIService APK（SHA256=d37f80a1f3ffff6c7b89ff05c599bc155be722da8b5f3d440bd90d5e5b75ef28）。REA 的 JADX provider 未配置，使用官方下载的 JADX 1.5.6 CLI 在 /tmp 只读分析 DEX；全量反编译报告9处错误，再用 simple 模式核对 MMSPProcess。该类根据 mCaeMode 选择 MMSP 或 VTN 音频，另有 mAudioEnable/mIsWakeUp 门控；语音通道-1与原 mmsp 模式门控组合不一致。不得把不完整反编译伪代码当作完整源码。
4. 备份 before-voice-mode.cfg 后，仅改 mmsp.cae_mode=ivw、mmsp.wakeup_mode=keep_wake 并重启。用户再次说话，真实日志出现 Final“123123”“123123”“你好你好。”，均 final_reason=board_ls；用户明确确认“ASR文字出现了”。回读配置及 control/faces TCP 连接正常，但当时未验证新鲜视频帧；连接成功不代表视频可用。由固定样本与现场前后对照确认语音路径恢复，多模态故障的具体原因尚未定位。

最终保留语音拾音与 SDK 持续唤醒配置，由上位机原有“你好米可”等规则决定是否进入模型对话；不是移除上位机唤醒。后续核查确认该配置会停掉 Web 所依赖的多模态视频输出，不能宣称视频保留；当前 VAD 不用于证明多人说话人与人脸关联已通过。极速链路、应用凭据、聆小糖、音量20和 thinking=true 均保留；没有改 C++ ASR 解析、声卡、通道映射或SDK。

Web 重启后仍须在确认实际静音时按“确认设备空闲”，再做语音对话；本次只验证拾音与ASR恢复，AEC、插话、多人与完整对话回归仍需现场。

### 2026-11-03：纯语音配置导致 Web 无视频

用户反馈 Web 无画面。连续两次实机检查：AIUIService 持有相机，设备 ACTIVE，两秒内 Frames produced 从 24078 增至 24139；同期间 /frame.jpg 均 HTTP 503（无新鲜图像），faces TCP ready=true 但 faces 数据为空。相机采集正常，TCP 连接状态不等于有图像输出。

静态核查当前 APK 的 AvCae：isMMSPEnable() 仅在 cae_mode=mmsp 或 wakeup_mode=mmsp 时为真；onCameraFrame 在该条件为真时才调用 mmpEngine.writeVideo。Web 视频发送依赖多模态引擎的人脸/画面回调。因此先前 ivw + keep_wake 配置同时关闭了这条多模态图像处理路径，导致 Web 无视频；先前“视频保留”的结论撤回。静态证据结合当前现场现象定位，尚未恢复模式做前后视频复测；也不能据此解释切模式之前的 ASR 故障。本轮只读诊断，未改板端配置或重启服务。

### 2026-11-03：恢复多模态并验证视频

按用户要求，保存当前配置到 logs/asr-diagnosis-20261103/before-restore-mmsp.cfg，仅将 cae_mode 与 wakeup_mode 恢复为原来的 mmsp；其他字段保持不变，写入回读一致后重启板子并恢复 Web。实机 /frame.jpg 返回 HTTP 200、有效 JPEG（73984 字节），faces.frame 返回 1432×1228 图像及 track_id=0、wakeup=true 的人脸元数据，control/faces 均 ready=true。此项前后对照证实纯语音模式导致 Web 视频输出中断，恢复多模态后视频恢复。多模态 ASR、AEC 和完整对话仍待重新验证。

### 2026-11-03：多模态下无 ASR 的进一步定位

恢复 mmsp 后现场再次复现：人脸 wakeup=true，SDK EVENT_WAKEUP 后 STATE arg1=3，但真实讲话仅出现 face_id=-1 的 VAD，无 ASR。用户按提示说完测试语后仍无识别结果。升级前配置与当前配置对比，多模态与录音字段未变；差异为登录、aiui_ver=3、scene=main_box、header.oneshot 和 TTS 发音人。当前 APK 内置 mmsp.cfg 的 cae/vad 段与保留配置一致。

只读监听独立诊断音频口，不改配置、不保存原始录音：9080 在20秒窗口返回667帧 channel=0/status=0，PCM峰值68，无该通道VAD边界；9070另一个5秒窗口返回原始channel=100的251帧及VTN channel=-1的158帧，原始八路峰值为3455/3341/2851/2816/3424/3408/7/7。两窗口并非同步采样，用户回复的测试讲话时刻与音频窗口不能严格对齐，不应据此断言说话时多模态输出始终静音。

结合前次同一新版SDK下外部PCM识别成功、ivw模式真实识别成功，故障集中于多模态音频处理到SDK输入的路径；尚不能区分新版Service/算法资源回归、硬件通道适配或新应用/极速参数组合。没有进行旧版Service或旧应用配置的受控A/B，不能宣称SDK升级是已证实根因。板端保持多模态，Web视频正常；下一步需受控单变量对照或厂商核查实际输入/输出通道。

### 2026-11-03：对照应用 SDK 6.8.0003.0011 官方 sample

按用户要求读取 Downloads/Android_aiui6.8.0003.0011_abb0f3b1.zip，选取 AIUISimpleDemo、CppAIUIDemo 与 assets/cfg/aiui_phone.cfg，在 Git 忽略的 logs/sdk-sample-review-20261103/ 做只读对照。未安装 APK、替换 SDK 或覆盖板端配置。该下载包版本 6.8.0003.0011 与实际运行的 6.8.0002.0042 不同。

- 初始化：sample 配置 scene=main_box、aiui_ver=3、speech.interact_mode=continuous、header.prot_interact_mode=oneshot，与当前关键配置一致。CppAIUIDemo 配置注释明确 header 协议模式与 speech 交互模式无关联，因此不能把这两个值并存当作错误。
- 音频入口：Android RapidInteractDemoActivity2 在 startVoiceNlp 中先唤醒，再 CMD_START_RECORD 使用内部录音。板端 Service 则由 ALSA/多模态前端采集并 CMD_WRITE 外部音频；speech.audio_captor=none 和 SDK vad_enable=0 本身不证明错误，前提是前端正确提供音频及分句边界。不能直接移植手机录音配置覆盖硬件配置。
- 外部写入：CppAIUIDemo/src/demo.cpp 的 writeAudioFromLocal 使用 CMD_WRITE/data_type=audio，1280字节对应40ms，结束 CMD_STOP_WRITE。先前硬件诊断采用1600字节/50ms、同样的唤醒/写入/停止时序，并成功返回固定样本 ASR，与该协议一致。厂商 MMSPProcess 的静态实现也在前端VAD段内发送 CMD_WRITE、结束发 CMD_STOP_WRITE；实际多模态是否进入这些分支仍待动态确认。
- 结果：Android sample 处理 EVENT_RESULT/sub=iat，经 cnt_id 取出文本，按 text.ws[].cw[].w、ls、pgs/rpl/rg 合并。我们的 C++ 从厂商 TCP 封装的 content.result 读取同样的 text 字段并处理增量替换；两种传输外壳不同。当前日志无 protocol.payload_error，同一解析器在纯语音模式已显示正确ASR，尚无证据说明当前无文本由 C++ 解析错误造成；不因此宣称所有SDK边界格式均覆盖。

结论：sample 未揭示上位机漏发 CMD_START_RECORD 或关键极速参数冲突。优先排查厂商 Service 多模态前端到 CMD_WRITE 的实际音频和分段，而不是继续无依据切换上位机协议或整体套用手机sample。仍不能排除新版Service/算法资源或应用配置的兼容问题。

### 2026-11-03：SDK 内置录音实机对照成功

按用户要求，基于 Android_aiui6.8.0003.0011_abb0f3b1.zip 构建独立临时 Android 诊断程序 com.flexiv.mico.sdkdiagnostic，直接 AIUIAgent.createAgent → CMD_WAKEUP → CMD_START_RECORD，按 EVENT_RESULT/sub=iat/cnt_id 读取结果。使用包内 AIUI.jar、ARM64 libaiui.so 及资源，沿用同一应用凭据；以官方手机 sample 配置为基础，speech.audio_captor=system，SDK 本地VAD启用，TTS play_mode=user。未替换厂商 APK 或 libaiui.so。下载和解包工具仅放 /tmp；诊断源码、签名、含凭据APK和日志仅保存在 logs/sdk-builtin-recorder-20261103/（0700、Git忽略）。

厂商 Service 会拦截 CMD_START_RECORD/STOP_RECORD（22/23）并转换为 MMSPProcess.enableSwitch，故现有TCP通道不能等同直接测试SDK内部录音。初次 force-stop 被守护进程重新拉起，不能作为有效隔离样本；随后临时 disable-user AIUIService、UARTService 和 AIUILauncher，确认 AIUIService/UARTService 进程停止，再重启独立测试。persistent launcher 进程仍存在，但被禁用的厂商录音服务不再被拉起。

有效测试进程 PID2555：17:32:39 内置录音启动，SDK记录 input device USB-Audio - AIUI-USB-MC；云端连接、唤醒、工作态及开始录音回调均到达。用户按提示讲话并回复“我说了”；17:33:14.823 收到 ls=true 的“123123我是米可。”，之后另收到“123123123”“123123”等最终识别。事件原文与摘要见 builtin-recorder-events.txt、builtin-full-private-log.txt、result-summary.json；不能把重复终态日志当作独立语句数量。该库实际版本字符串6.8.0003.0011，SHA256=e8525b471b125d9c5fedd0c6aa9666be022453d8175f1988117a9f57d7552ed0。

测试结束，诊断进程已停止、临时应用卸载成功；三个厂商包全部重新启用并显式启动原服务组件。回读 aiui.cfg 与测试前 restore-mmsp.cfg 逐字段一致，保持 mmsp/mmsp；厂商进程恢复。Web control/faces ready=true，/frame.jpg 200 且为有效 JPEG（78746字节），人脸元数据再次到达。未把内置录音永久替换为产品拾音方式。

结论：同板麦克风、同应用和下载包中的 SDK 可完成真实实时ASR；结合此前板端6.8.0002.0042外部PCM/ivw成功，优先调查厂商多模态音频接入。但独立样本同时改变录音前端、VAD配置和SDK小版本，不能据此完全排除6.8.0002.0042版本差异，也不能宣称多模态根因已修复。后续需核查多模态分句内实际CMD_WRITE、音频有效性、CMD_STOP_WRITE，必要时做同SDK版本的进一步对照。

### 2026-11-03：新旧厂商 Service 写入逻辑与示例入口

只读分析升级前备份 AIUIService（APK SHA256=e31762b7fc81df5375f1d095c72208dc97cbb00ef2ba900daf117ca0cfc55c81，内含SDK6.6.0001.0046），其 MMSPProcess 位于 service 包；新版位于 cae 包。两版 processMultiMMSPAudio 都按唤醒、音频通道及前端VAD起止门控，段内调用 AIUIMessage(2)/CMD_WRITE、结束调用 AIUIMessage(3)/CMD_STOP_WRITE。新版增加门控检查及cbmparams构造，人脸状态数据结构也有变化，但未发现可仅凭静态代码证明的漏写或漏停止。当前配置显式auto_lower_rank=false，新旧默认值差异本身不能直接解释本次故障。分析使用JADX simple模式，伪代码不是厂家原始源码；证据仅用于定位，未修改APK。

官方示例入口：多模态套件平台功能使用手册 https://aiui-doc.xf-yun.com/project-2/doc-397/ 的客户集成部分链接三个上位机结果接收Demo https://www.yuque.com/iflyaiui/zzoolv/xk9rpv；识别语义传输协议 https://aiui-doc.xf-yun.com/project-1/doc-367/ 提供aiui_msg及结果传输示例。本轮搜索摘要可核实入口，但页面正文直接访问失败，未宣称已下载或核查这三个Demo源码。本地SDK包CppAIUIDemo/src/demo.cpp的writeAudioFromLocal是直接写音频示例，Android RapidInteractDemoActivity2是内置录音示例，均不等同厂家多模态算法前端源码。厂家包内另有TcpSampleDemo APK，可用于独立UI比对，不应假称已完成该Demo现场测试。

### 2026-11-03：厂家 TcpSampleDemo 独立复现多模态无 ASR

用户授权对照，暂停本方 Web/C++ 客户端，启动板上已安装的厂家 com.aiui.demo.tcpsampledemo/.MainActivity（version1.0、targetSdk26，保留旧版示例APK），连接127.0.0.1。首次已连接但自动审批容量不足/超时使最终读取中断，Android日志缓冲被覆盖，该轮不作阴性结果证据。恢复Web后重新隔离测试，从Demo连接前持续保存logcat（UartAgentWrapper/MainActivity），避免快照漏失；重测用户确认已面向相机讲话。

有效持续日志保存在 logs/vendor-tcp-demo-20261103/continuous-logcat.txt，摘要 repeat-result-summary.json（Git忽略、私密诊断目录）。收到参数回读事件8、唤醒事件4、状态事件3及多条sub=vad，faceId=-1，含讲话开始/结束；截至用户确认后的统计有11条VAD、0条sub=iat。设备状态明确实际SDK6.8.0002.0042、Service1.3.0.fcacca0d、cae_mode=multi_mode、wakeup_mode=mmsp，audio/video/mmsp/engine状态码均0；不把这些状态码当作ASR通过。

结论：厂家客户端绕过本方C++/Web仍复现“有VAD、无ASR”，本方显示/解析不是唯一解释；故障集中到当前厂商Service、多模态音频前端/资源、配置及云端交互组合，具体根因尚未确认。该测试未替换SDK、APK或应用配置。结束后force-stop厂家Demo并恢复Web；与独立SDK内置录音成功的证据应区分，不宣称多模态故障已修复。

### 2026-11-03：单变量切换 aiui_ver=2

按用户明确要求，备份当前配置到 logs/aiui-ver2-20261103-182719/before.cfg，仅将 global.aiui_ver 从字符串3改为2，应用凭据、scene=main_box、header.oneshot、mmsp/mmsp、多模态/录音和TTS配置均未改。推送回读逐字段一致后重启板子，恢复原Web；control/faces ready，/frame.jpg返回200有效JPEG（73079字节）。已请用户进行现场讲话测试，ASR结果待确认；此处不预先宣称切换后修复或链路兼容通过。恢复版本3只需从该备份恢复对应字段并重启。

### 2026-11-03：aiui_ver=2 现场讲话仍无 ASR

用户确认已讲话但Web无文字。核查该次重启后的运行日志：收到12条VAD（6组status1/3，face_id均-1），ASR Partial/Final均0，protocol.payload_error为0，未见SDK EVENT_ERROR；最新人脸track_id=0、wakeup=true。已观察SDK唤醒及工作态事件。证据为 logs/aiui-ver2-20261103-182719/after-user-speech.json。

仅把aiui_ver从3改为2未恢复多模态识别；不能将此前问题仅归因于aiui_ver=3，也不能据此排除新应用其他配置、前端资源或服务兼容问题。按用户最近指定保持版本2，未擅自恢复3，未改变其他字段。多模态ASR仍未修复。

### 2026-11-03：用户再次重启后多模态复测

用户自行重启后复测。只读回查配置仍为aiui_ver=2、scene=main_box、cae_mode/wakeup_mode=mmsp；Web已自动重连，control/faces ready，真实JPEG200。用户按提示讲话并反馈Web无文字，日志仍有face_id=-1的VAD、人脸track_id=0/wakeup=true，无ASR结果。重启未恢复识别。本轮未修改配置或重启服务，证据与私密配置回读保存在 logs/multimodal-reboot-20261103-183644/，confirmed-result.json记录现场反馈。
