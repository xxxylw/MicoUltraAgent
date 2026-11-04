# 当前基线与下一步

更新日期：2026-11-04。本页记录当前有效结论；历史排查过程保留在 aiui-interface-research.md，功能阶段见 development-guide.md。

## 已完成

| 项目 | 当前状态和依据 |
| --- | --- |
| 六麦适配 | 已安装厂家LubanCat circle6的AIUIService与ControlService，实际APK哈希匹配；运行模型mic6，nMicNum=6、nRefNum=2，SDK6.8.0002.0042 |
| 真实ASR | 用户明确确认六麦版ASR恢复，厂家原始日志收到最终IAT和有效faceID；仍可出现VTN的faceId=-1，不将每条VAD均非负作为通过条件 |
| 音色 | 用户确认聆小糖切换成功，上位机和板端发音人均x5_lingxiaotang_flow |
| 本机TTS参数 | volume=20、speed=60，配置检查通过；调整后的语速听感待实际讲话使用确认 |
| 云端链路 | 板端aiui_ver=3、scene=main_box，既有AppID及凭据保留 |
| Web | 调试投屏及厂家Demo已关闭，Linux Web/C++连接10.42.0.50:19199及9090，使用build/native-gcc11/micoultra-agent |
| 知识库 | content分类、来源台账、维护和变更记录独立，检索加载与对话续轮离线测试通过 |
| 资料归档 | workspace/project-resources/micoultra-agent保存原始circle6 ZIP及已提取APK；旧版本和现场备份保留，私密日志不提交Git |

## 下一步顺序

1. **先验收当前Web端到端对话。** 设备实际静音后点击“确认设备空闲”，依次测试唤醒、普通问题、连续追问、知识检索、按需视觉和告别；确认ASR、模型文字、播放BEGIN/COMPLETED一致，没有厂家默认回复竞争。机器人保持disabled。厂家Demo识别成功不替代这一项。
2. **验证六麦基线的播放、AEC和打断。** 安静环境和设备播报时各测试，再测真实插话、stop后是否残留、重新唤醒后是否恢复，记录误识别及中断边界。物理声学反馈与板端事件分别记录；不自动取消人工空闲确认限制。
3. **测量延迟和基础稳定性。** 记录ASR Final到模型首字、TTS提交及板端播放BEGIN，先积累固定问题样本；复测网络断开/恢复、服务重启及30分钟运行，不重放旧问题或旧任务。
4. **再接RK表情和头部跟随。** 按既有六状态和接口落地DisplayClient/ExpressionRenderer；核实串口协议、限位与人脸/语音ID映射后再接头部。该项当前尚未实机验收。
5. **最后进行RDK/AMR现场动作验收。** 执行层已有实现与离线验证，实际程序/站点白名单、互斥、确认单次消费、停止时延及恢复仍需现场验收；未指定目标前保持disabled。

## 仍需区分的问题

- 此前aiui_ver=2时出现的NLP11200为独立授权/额度问题；当前Linux上位机用自己的模型，是否仍有厂家NLP错误或默认播报竞争需观察，不能用初始化AUTH SUCCESS代替业务授权。
- 旧mic4采集中的rec为空不代表六麦版当前仍为空。已完成硬件适配后，只有再次发生识别问题时才需要短时复录对照，不持续开启原始音视频保存。
- 原始输入可听到正常讲话，不等于AEC、所有通道映射、多说话人和ASR准确率全部验收。
- 本机config/local.json包含凭据，由Git忽略；可提交的config/example.json仅保存非敏感基线。每次播报显式带音色、音量和语速，不必修改SDK源码。

## 本次维护验证

已检查本机有效TTS为聆小糖、音量20、语速60。Web重启结果与相关回归在development-guide.md的同日追加记录中维护。本次不自动请求真实模型或启动实体动作。
