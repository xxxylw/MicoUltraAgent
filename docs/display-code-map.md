# RK表情代码交接

项目源码根目录：`/home/qiruihuang/workspace/MICOUltraAgent`。RK上的表情应用是`com.flexiv.mico.expression`；编辑电脑仓库源码、构建独立APK，再安装到RK。先读仓库[AGENTS.md](../AGENTS.md)，运行与部署以[display/README.md](../display/README.md)为准。

## 按修改目标找入口

| 修改目标 | 源码入口 |
| --- | --- |
| 三维曲面、旋转、透视、眼睛/嘴部轮廓、动画时间轴 | [engine.mjs](../display/renderer/engine.mjs) |
| 角色比例、expression预设、序列和随机切换间隔 | [face.json](../display/renderer/face.json) |
| 本地SVG绘制、帧调度、WebSocket连接、预览 | [app.mjs](../display/renderer/app.mjs) |
| epoch/sequence、有效期和应用回执 | [protocol.mjs](../display/renderer/protocol.mjs) |
| Android全屏、常亮、WebView、本地assets与生命周期 | [MainActivity.java](../display/android/src/com/flexiv/mico/expression/MainActivity.java) |
| Agent根据对话、真实播放和任务事实决定六状态 | [agent_runtime.cpp](../src/agent_runtime.cpp) 的UpdatePresentation |
| 上位机专用WebSocket与显示健康 | [display_client.hpp](../include/micoultra/display_client.hpp)、[display_client.cpp](../src/display_client.cpp) |

参数/渲染变更先运行`node tests/test_expression.mjs`，再按display/README.md构建、更新独立表情APK。C++接口变更按[构建工作流](build-workflow.md)验证；真实运行保持一个Web进程拥有一个Agent子进程。设备截图和指标在build/expression-rk或build/expression-live，属于运行工件。

## 当前实现事实

- Android外壳使用系统WebView；实际引擎是APK assets中的独立JS/SVG。源码方法参考Bible Strong Avatar Lab，当前没有上游运行时依赖，也不兼容其.avatar.json。
- 网络只传idle/listening/thinking/speaking/working/error；每个状态可包含多个expression，本地推进步骤和过渡。
- idle/listening/thinking/working使用face.json的intervalRangeMs；切换起点间隔在3000～10000ms采样，包含500ms过渡。固定holdMs仍用于未配置随机区间的定义。
- expression选择由face.json定义：idle与working使用各自shuffle池；thinking在startExpressions中选一个起点，按旋转后的原循环播放。
- 说话嘴部目前是平滑伪随机包络；真实播放器BEGIN决定speaking，尚无TTS音频音量输入。
- APK assets路径为assets/renderer/；RK安装路径用`adb shell pm path com.flexiv.mico.expression`查询。以电脑仓库为源码来源，APK和build目录作为产物。

完整网络契约见[display-interface.md](display-interface.md)。模型/显示令牌在被忽略的config/local.json中，运行记录只输出是否配置；机器人运动模式保持disabled。
