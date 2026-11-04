# 当前基线与下一步

更新日期：2026-11-04。本页记录当前有效结论；历史排查过程保留在 aiui-interface-research.md，功能阶段见 development-guide.md。

## 已完成

| 项目 | 当前状态和依据 |
| --- | --- |
| 六麦适配 | 已安装厂家LubanCat circle6的AIUIService与ControlService，实际APK哈希匹配；运行模型mic6，nMicNum=6、nRefNum=2，SDK6.8.0002.0042 |
| 真实ASR | 用户明确确认六麦版ASR恢复，厂家原始日志收到最终IAT和有效faceID；仍可出现VTN的faceId=-1，不将每条VAD均非负作为通过条件 |
| 音色 | 用户确认聆小糖切换成功，上位机和板端发音人均x5_lingxiaotang_flow |
| 本机TTS参数 | volume=20、speed=60，配置检查通过；用户确认当前Web完整对话及播放测试通过 |
| 云端链路 | 板端aiui_ver=3、scene=main_box，既有AppID及凭据保留 |
| Web | 调试投屏及厂家Demo已关闭，Linux Web/C++连接10.42.0.50:19199及9090，使用build/native-gcc11/micoultra-agent |
| 知识库 | content分类、来源台账、维护和变更记录独立；离线回归通过，用户确认Web端知识检索问答通过 |
| Web完整对话 | 用户确认唤醒、提问、追问、知识检索、按需视觉和告别测试通过 |
| 六麦播放/AEC/打断 | 用户确认上一版测试清单第2项通过，包括播报中插话、stop和恢复；为现场功能确认，不代表多条件量化报告 |
| 资料归档 | workspace/project-resources/micoultra-agent保存原始circle6 ZIP及已提取APK；旧版本和现场备份保留，私密日志不提交Git |

## 已通过的现场清单

2026-11-04用户明确反馈上一版清单第1、2项均通过。该反馈作为现场验收依据，不伪造独立测量日志；不重复要求执行相同基础测试。断网恢复、30分钟运行、量化延迟及多人目标关联没有包含在这次通过范围内。

## 下一步顺序

1. **补延迟和稳定性基线。** 复用已有model.timing、speech.submitted、playback.event，统计ASR Final到模型首字/TTS提交/播放BEGIN；进行30分钟运行、网络断开恢复、进程重启验证。先记录现状再决定是否优化。
2. **实现RK屏幕表情。** 当前源码尚无DisplayClient或安卓ExpressionRenderer。按expression-presentation.md实现上位机状态快照与Android Canvas双眼微笑脸，先覆盖idle/listening/thinking/speaking/working/error六态、重复状态不重启动画、断线过期和恢复。实现前确认使用哪块RK板/屏幕、分辨率、方向和通信地址；优先复用当前板的安卓能力。
3. **接入头部跟随。** 先验证六麦固件的语音faceID与视频track_id是否一致，以及单人/多人/遮挡情况下的目标保持；再复用1012_demo/vendor/RobotHeadControl中已有串口控制，核对设备型号、标定、角度限位及摄像头是否随头转动。首版先水平跟随，再加入俯仰和点头/摇头仲裁。
4. **进行RDK/AMR现场动作验收。** 执行层和确认逻辑已有实现及离线测试；先只读核对真实程序/站点白名单和状态，再在指定目标上验证一次确认一次执行、双向互斥、停止时延和断线不重放。未指定目标前保持disabled。
5. **最后做整机部署。** 显示、语音、跟随与任务联调完成后，再验证开机启动、健康状态、故障恢复、版本回退和长期资源占用。

## 当前播报实现

模型通过SSE增量生成文字，AgentRuntime累积到完整句末标点后加入队列，每句通过AiuiClient::Speak发出独立tts start请求（本句完整文字，聆小糖、音量20、语速60）。上一句收到实际播放COMPLETED后提交下一句，首句可在模型全文生成完成前开始。最后未闭合的尾句在模型done时提交。

这是流式文字驱动的分句串行播报，不是同一TTS会话不断追加文本，也不是模型直接输出连续音频。Linux不接收/播放PCM，由板端SDK托管合成与播放。SDK内部是否以及如何边合成边播放需单独依据厂家实现验证，不能仅凭上位机切句断言。

## 仍需区分的问题

- 此前aiui_ver=2时出现的NLP11200为独立授权/额度问题；当前Linux上位机用自己的模型，本次完整对话用户已确认通过；如后续再出现厂家NLP错误，仍需分别核查，不能用初始化AUTH SUCCESS代替业务授权。
- 旧mic4采集中的rec为空不代表六麦版当前仍为空。已完成硬件适配后，只有再次发生识别问题时才需要短时复录对照，不持续开启原始音视频保存。
- 原始输入可听到正常讲话，当前基础AEC和对话已由用户确认；多条件声学量化、多说话人和长时ASR准确率仍未单独验收。
- 本机config/local.json包含凭据，由Git忽略；可提交的config/example.json仅保存非敏感基线。每次播报显式带音色、音量和语速，不必修改SDK源码。

## 本次维护验证

已检查本机有效TTS为聆小糖、音量20、语速60。Web重启结果与相关回归在development-guide.md的同日追加记录中维护。本次不自动请求真实模型或启动实体动作。
