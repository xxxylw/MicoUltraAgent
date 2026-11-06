# 表情接口与 RK 实现

更新日期：2026-11-06。实现入口为 display/，源码验证与实机验证分别记录。

## 模块与接口

AgentRuntime 在共享 I/O executor 上合并连接、对话、真实播放器及任务事实，决定六种状态。DisplayClient 提供 Start / Publish(Presentation) / Stop；内部托管专用 WebSocket 服务，RK 主动连接。状态合并不放进显示通信。网络接收与 SVG 渲染在 RK 播放器中分开，替换引擎不改变协议。状态优先级 error > working > speaking > thinking > listening > idle。

RK ExpressionRenderer 对外只接收语义快照。内部使用 Avatar（基础几何）、Expression（参数预设）、Animation（循环与过渡）和 Playback（带时间的播放状态）；浏览器和安卓共用本地 JS/SVG 实现，不运行完整 Studio，不依赖在线 CDN。基础脸按 logs/Expressions/l.jpg 的白色竖向圆角双眼与微笑独立重建，不显示照片水印。

用户最新要求采用三维投影：轮廓点映射到球面/椭球面，使用三维旋转和针孔透视投影；背面按表面法向裁剪。嘴部采用曲面上的有厚度曲线。该方法为三维曲面计算后投影成二维SVG，不是完整三维场景、灯光或网格游戏引擎。参数名及分层参考 Bible Strong Avatar Lab，代码独立实现，不保证兼容其 .avatar.json。

## WebSocket v1

默认关闭；启用后默认监听 127.0.0.1:8766。RK 通过 ws://上位机地址:8766/presentation?token=配置令牌 连接。非回环监听必须设置至少16字符令牌。此版本用于隔离的设备局域网；跨不可信网络需外部 TLS，当前不宣称提供 WSS。令牌不写事件日志或 describe 输出。

每次变化和每秒心跳发送全量快照，不发送逐帧数据，不补播历史；慢客户端至多保留在途帧和一份最新快照。首连立即发送最新快照。最多4个连接，握手与读取有超时/大小限制。

```json
{"type":"presentation.set","version":1,"runtime_epoch":"UUID","sequence":42,"turn_id":"12","state":"thinking","reason":"model_requested","ttl_ms":4000,"theme":"mico-face-v1","gaze":null}
```

sequence 在当前 epoch 全局递增（JSON安全整数），心跳也递增；重复/较小序号不续期。epoch 只在新连接的首个有效快照建立，当前连接不接受突变。旧 socket 回调用连接代次忽略。ttl 从接收端单调时间起算；过期显示本地 error，同时重新连接。网络ping/pong不能替代有效快照。未知状态、主题、版本、超范围参数拒收，不续期。

gaze 为 null 或 {"x":-0.2,"y":0.1}，两轴 [-1,1]，屏幕右/下为正；只是屏幕注视，不代表实体头部动作。首版未接说话人关联，默认null。

首次应用一个新快照并提交SVG属性后返回：

```json
{"type":"presentation.applied","version":1,"runtime_epoch":"UUID","sequence":42,"theme":"mico-face-v1"}
```

此回执表示本地渲染提交，不证明屏幕实际扫描显示。服务端只接受已发送范围内的递增回执；连接健康与业务状态分开，显示故障不反过来控制语音或动作。重连/心跳同状态不重新启动动画；有效快照恢复时若状态未变也应取消本地过期error。

## 渲染与部署

独立Android APK使用系统WebView，加载APK内本地资源。Android Activity负责全屏、常亮及暂停/恢复；网络地址和令牌通过启动参数配置并保存于应用私有偏好。无地址时启动离线预览，可切六状态，必须明确标识预览。开发APK可用 --ez preview true 清除旧地址并切回预览。配置连接后隐藏调试控件，默认显示error直到收到有效快照。网络使用指数退避与抖动，单连接和单重连定时器。

只绘制眼睛和嘴部，主体为隐含曲面；固定少量采样点，不生成编辑线框、附加部件、导出工具或React界面。目标30fps，曲面旋转和连续状态过渡按单调时间计算；自动眨眼不限制到15分钟，外部注视与自然漂移独立。应用恢复、断网、连续切换不得累积旧帧。

scrcpy仅用于观察RK画面；HDMI镜像/主副屏模式到线后核查。首版全屏Activity不实现独立副屏Presentation，需固件显示拓扑验证后再接。

## 实现与验证记录（2026-11-06）

已实现独立JS几何/动画核心、接收器与SVG绘制，Android开发APK及C++显示端点；AgentRuntime从真实播放BEGIN、对话和任务事实计算状态。DisplayClient支持类型化可选GazeTarget；当前说话人关联未接，实际输出null。端口占用会报告display.unavailable并让语音主程序继续运行，不伪造显示成功。

SDK32/Build Tools35/JDK21完成APK构建与签名校验。网络ADB读取RK为LubanCat-4、Android12、WebView95、1920×1080，已安装独立包并观察到基础脸。C++离线快照到RK实际应用回执通过；5秒采样提交151帧，历史最大提交间隔50ms。截图与指标位于build/expression-apk（忽略目录）；短窗口结果不代表长期、并发或物理声画同步通过。

原有完整回归21项通过；后续故障隔离收尾以定向测试记录为准。vendor_integrity原20秒在本机超时，独立核查15751文件通过（42秒），测试超时调整为90秒后通过。GCC11/12本机多次出现internal compiler error，最终以GCC11、固定CPU2、串行、-g0 -O0完成构建；普通代码错误不通过重试忽略。


## 渲染引擎的替换接口

FaceEngine(definition, now) 校验并复制本地定义；setState(state, now) 接受六状态，相同状态不重启；setGaze(targetOrNull, now) 接受归一化目标，释放时平滑恢复；sample(now) 返回 left/right/mouth 路径、颜色与当前状态，不读时钟、不请求网络、不改变业务状态。输入时间来自同一单调时钟；纯采样的可重复性以固定的状态变更历史为前提。

角色参数包含左右眼独立宽度/开合/倾斜/纵向偏移、眼距、头部yaw/pitch/roll、微笑曲率和嘴部开合。参数取值基于l.jpg外观自行调节，参考上游相对基础脸的控制方式，不复制其默认角色或数值表。联网协议不携带这些视觉私有参数。未通过定义校验时显示明确启动故障并不发送应用回执；当前不支持在线更换定义或导入上游JSON。

## 多expression循环（2026-11-06）

根据用户指定的在线Animations，当前idle/listening/thinking/working分别包含6/3/5/5个expression。网络仍只传六状态；一个状态内部由本地时间轴推进，不能把每个expression作为新的业务状态上报。FaceEngine.playback(now)返回当前预设、步骤索引/数量、循环次数及过渡进度；sample附带预览诊断元数据，SVG绘制仍只消费路径和颜色。

animations[state].steps为可选有界数组（1～32步）；每步引用经过校验的expressions库键，transitionMs为80～1500ms，holdMs为100～30000ms。首步使用进入状态时捕获的姿态过渡，后续步骤和循环边界在相邻预设之间平滑插值。speaking/error继续使用原有单预设和自身动画。重复状态保持时间轴；高优先级状态可随时中断，不能等待动画播完。参数与参考编号对应表见display/README.md。

## 随机expression间隔（2026-11-06）

animations[state].intervalRangeMs可选，表示两次切换起点之间的总时长范围，包含过渡；配置后优先于固定holdMs。当前idle/listening/thinking/working均为[3000,10000]，transitionMs仍为500。随机时长与expression选择独立，重复状态不重置种子或时间轴。

采样使用有界、可随机访问的带种子时间块，单步返回durationMs、holdMs、remainingMs；保留一个块缓存，缓存内容不影响重复采样的结果。间隔必须大于每步过渡，区间需递增、有界整数。此变更仅在本地渲染端，不改变WebSocket协议或Agent决策。


## expression选择

selectionMode默认sequence，shuffle使用有种子打乱的候选轮次；同一轮覆盖steps池，池大小大于2时在轮次边界调整前两项以避免相邻重复，保留有界、可随机访问的采样。startExpressions为顺序模式的可选起点池，必须引用steps内的预设；选定起点后旋转原循环。当前idle/working分别使用6项/5项shuffle，thinking在两种skeptical中选起点。stepIndex表示本轮播放进度，expression及referenceExpression报告实际选中的预设。
