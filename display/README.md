# RK 表情程序

当前实现：C++ DisplayClient 专用 WebSocket + 离线 JS 三维曲面投影/SVG 播放器 + Android WebView 外壳。界面参考 logs/Expressions/l.jpg 的白色圆角双眼和微笑；几何和代码独立实现，方法与参数分层参考 [Bible Strong Avatar Lab](https://github.com/smontlouis/bible-strong-avatar-lab)。不依赖上游包，也不兼容其 .avatar.json。

协议、线程、租期和验收约束见 [显示接口](../docs/display-interface.md)。不是图片旋转或视频播放：每个轮廓点在椭球面上，经四元数旋转、法向可见性裁剪和透视投影生成 SVG。没有灯光/网格/三维场景引擎。

## 电脑预览

```bash
python3 -m http.server 8768 --bind 127.0.0.1 --directory display/renderer
```

浏览器打开 http://127.0.0.1:8768/ 。底部六按钮切表情，方向键改变三维朝向，空格恢复。此模式明确标注离线预览，不代表真实 Agent 状态。

face.json 是本项目版本化角色定义：avatar 保存基础尺寸，expressions 保存六状态参数，animations 保存过渡和循环。嘴形是本项目的扩展，说话仅做节奏动画，不声称音素同步。联网模式隐藏预览控制。

## 接 Agent

在被忽略的 config/local.json 中添加：

```json
"display": {
  "enabled": true,
  "bind": "10.42.0.1",
  "port": 8766,
  "token": "REPLACE_WITH_RANDOM_URL_SAFE_TOKEN"
}
```

地址使用上位机实际设备网卡IP。令牌16～128字符，仅字母/数字/下划线/连字符。重启所用C++程序后生效。开发阶段可改用127.0.0.1，不设置token；非回环监听必须设置令牌。config describe 只输出令牌是否配置。

电脑联调页面为 `http://127.0.0.1:8768/?endpoint=ws%3A%2F%2F127.0.0.1%3A8766%2Fpresentation`。有令牌时应将完整 WebSocket URL 编码为 endpoint 查询参数。页面不加载摄像头、不发语音或运动命令。

## Android APK 构建

仅需要 JDK、Google Android API32平台和 Build Tools35.0.0。构建脚本不联网、不依赖Gradle/Maven。

本机SDK位于 .deps/android-sdk（Git忽略）。首次准备可用Google sdkmanager安装 `platforms;android-32`、`build-tools;35.0.0`；也可从以下官方压缩包解压到对应目录：

- https://dl.google.com/android/repository/build-tools_r35_linux.zip → .deps/android-sdk/build-tools/35.0.0
- https://dl.google.com/android/repository/platform-32_r01.zip → .deps/android-sdk/platforms/android-32

本次下载包SHA256分别为 bd3a4966912eb8b30ed0d00b0cda6b6543b949d5ffe00bea54c04c81e1561d88 和 01d8da1c900e70fcf5da39767d5444e39928935b1a5927055ce749fc348ca7ae；这是本次工件校验记录。SDK不随应用分发。

```bash
# 可设置 ANDROID_SDK_ROOT 和 JAVA_HOME；本机默认复用 workspace/tools 的 JDK21。
bash scripts/build-expression-apk.sh
```

产物 build/expression-apk/mico-expressions-debug.apk 使用本机开发签名（密钥保存在build中，清理前备份）。这是可调试的开发APK，WebView调试仅通过已授权ADB访问。独立包 com.flexiv.mico.expression，不替换厂家AIUI服务。Java只承担Activity/WebView生命周期，没有双份渲染引擎或native JS桥。

## 安装与投屏

```bash
adb install -r build/expression-apk/mico-expressions-debug.apk
# 离线预览：清除此前保存的地址
adb shell am start -n com.flexiv.mico.expression/.MainActivity --ez preview true
# 实际联网（令牌自行替换；地址会存入应用私有设置）
adb shell am start -n com.flexiv.mico.expression/.MainActivity \
  --es endpoint 'ws://10.42.0.1:8766/presentation?token=REPLACE_WITH_RANDOM_URL_SAFE_TOKEN'
scrcpy --no-audio
```

所有HTML/JS/JSON位于APK assets。APK不访问在线编辑器或CDN；系统WebView必须支持ES modules与top-level await。网络模式启动先显示error，收到有效快照后恢复。应用暂停关闭连接与绘制，恢复后重新取快照。渲染进程退出最多重建3次，避免无限重启；进程被系统杀死后的自动启动和开机启动尚未配置。

当前WS明文仅用于隔离设备局域网；跨不可信网络需WSS代理。配置令牌不要复制到共享日志。HDMI主副屏/方向/热插拔与scrcpy实际性能待实机验证，当前外壳仅使用全屏主Activity。

## 验证

```bash
node tests/test_expression.mjs
ctest --test-dir build/native-gcc11 -R 'presentation_facts|expression_engine|display_transport' --output-on-failure
# 可选浏览器集成：需要本地Chrome与Python websockets，使用独立临时Chrome配置
/usr/bin/python3 tests/test_expression_browser.py build/native-gcc11/micoultra-agent
```

浏览器测试连接真实C++离线端点，检查六状态绘图、快照、过期、运行时重启及页面暂停恢复；截图在build/expression-preview。--offline不会连接AIUI、模型或机器人。离线通过不代表RK性能、真实播放同步或HDMI验收通过。


可选真实RK检查（开发APK已启动且ADB已连接，需要Python websockets）：

```bash
/usr/bin/python3 tests/test_expression_rk.py --serial 10.42.0.50:5555
```

脚本通过ADB临时转发WebView开发调试端口；预览模式依次切六表情并截图，然后回idle，采样5秒提交计数。联网模式只读状态与计数，不修改Agent状态。输出build/expression-rk，结束移除自己的端口转发。最终APK本次实测预览采样150次提交/5秒；截图采集会干扰间隔，不能把该计数当完整物理显示性能报告。

## 本机实际投屏

本次使用官方scrcpy v5.0.1 Linux x86_64包，SHA256为9f969d30cc574816077edecda65719c1c70b0aee1df1ba5fa00779ac07b8fd6e，校验通过，保存在.deps/scrcpy（不随产品分发）。实际打开了1280×720的桌面镜像窗口，标题Mico RK Expression Preview，可点击底部六按钮；它镜像RK实际画面，没有在电脑另画一张脸。

```bash
bash scripts/mirror-expression.sh 10.42.0.50:5555
```

脚本只镜像当前屏幕，不启动/停止AIUI、表情应用或机器人。可用ADB_BIN、SCRCPY_BIN指定工具路径；不自动下载工具。关闭窗口只停止投屏，RK表情应用继续运行。

## 说话嘴形的幅度变化

speaking采用有界的伪随机开合包络：每个节拍采样峰值、起止位置和顶点位置，少量节拍留作停顿；用平滑曲线连接。随机种子来自本轮进入时间，同一时间重复采样仍得到相同结果，不逐帧调用Math.random。mouthOpen控制最小开度，mouthAmplitude控制最大附加开度，periodMs控制基础节拍。当前为模拟说话节奏，尚未接入真实TTS音量包络。

## idle/listening/thinking 的多表情序列

2026-11-06核对 https://avatars.bible-strong.app/ 的当前发布数据（index-CWAgRcMJ.js），最初参考以下expression顺序与节奏，当前选择策略见后文；眼部参数按Mico基础脸比例独立适配，保留三维投影，嘴部仍使用本项目的微笑。

| 状态 | 参考expression编号 | 每步保持 | 每步过渡 | 完整循环 |
| --- | --- | --- | --- | --- |
| idle | 00 → 08 | 5200ms | 500ms | 11400ms |
| listening | 10 → 01 → 19 | 2300ms | 500ms | 8400ms |
| thinking | 08 → 16 → 14 → 17 → 05 | 2300ms | 500ms | 14000ms |

face.json 的 expressions 是可复用预设库；animations[state].steps 通过 expression 引用预设，保存 transitionMs、holdMs、referenceExpression，播放方式为loop。每步先过渡再保持；跨状态从当前合成姿态接续，循环末尾平滑回首步，同状态网络心跳不重启循环。预览底部显示参考expression编号、本地预设名和当前步骤。

可额外检查RK实际时间序列：

```bash
/usr/bin/python3 tests/test_expression_rk.py --serial 10.42.0.50:5555 --sequences
```

此模式会在预览界面轮流播放三个状态、等待全部步骤并截图，最后停在idle；不会发语音或机器人指令。

## 真实语音联调与服务保活（2026-11-06）

本机已启用私有config/local.json的display，监听机器人共享网卡10.42.0.1:8766，令牌保存在私有配置和RK应用私有设置中；模型与TTS凭据未改，robot.mode保持disabled。RK已从离线预览切换到真实Agent快照，预览按钮隐藏。

当前使用可回收的systemd用户临时服务，使Web与投屏不依附工具终端：

- micoultra-web-live.service：运行web/server.py及其唯一C++子进程，面板http://127.0.0.1:8765/。
- micoultra-mirror-live.service：运行scripts/mirror-expression.sh，镜像RK当前画面。

两项设置Restart=on-failure、RestartSec=3，不是开机自启。投屏脚本启动时会有界尝试重新连接指定TCP ADB。用户正常关闭投屏窗口不会强行弹回；网络异常退出由服务重试。可用systemctl --user status/restart/stop加上述服务名管理，日志用journalctl --user -u 服务名查看。关闭浏览器标签页不会停止Web或Agent。

本次断线定位：电脑enp0s31f6报告NO-CARRIER，NetworkManager显示unavailable/carrier off，共享地址消失；5555、19199、9090均不可达。用户重新插好网线后链路恢复，激活既有MICOUltra-Shared，重连ADB并重新启动Web。前后相同连通性检查由失败转通过；真实控制/视频ready，摄像头HTTP200，桌面投屏窗口可见。此前投屏进程退出，但没有保留旧退出日志，不推断其精确退出信号。

重连后的播放器初态仍为unknown。实际确认扬声器静音后在网页点击“确认设备已静音 / 播放空闲”，再说“你好米可”；此确认不由脚本代替，避免把未知播放状态当作已结束。

## 代码交接与随机切换间隔

其他agent查看或修改RK表情时，从[代码交接](../docs/display-code-map.md)定位源码与构建入口；RK安装的是电脑仓库打包的独立APK，assets/renderer下包含运行脚本。

当前idle/listening/thinking/working配置intervalRangeMs=[3000,10000]，每次expression切换起点间隔在该区间取整毫秒采样，500ms过渡包含在间隔内；expression选择由selectionMode和startExpressions决定。新一轮也重新取样，同状态心跳不重新计时。预览底部可查看本步间隔，getMetrics暴露expressionIntervalMs。

随机时间轴使用带种子的、打乱顺序的互补时长块：每个时长均在设定范围内，块总时长固定，因此可直接定位任意时间；只缓存一个块，长期运行不积累定时器或历史数组。固定holdMs定义仍兼容。此前固定5.2/2.3秒的表格保留为参考站点原始节奏，不代表当前随机配置。


## 当前expression选择策略

- idle与working使用各自的steps池，selectionMode=shuffle；每轮打乱候选，逐个取出，轮次边界也避免相邻重复。每个切换间隔为3～10秒，包含500ms过渡。分配见下表。
- thinking的startExpressions为skeptical-left、skeptical-right；每次进入时随机选一个作为循环起点，再沿既有5步循环继续，时间同样为3～10秒。
- listening仍沿原3步顺序，speaking随机嘴形保持原行为。

| 状态 | 候选expression | 观感 |
| --- | --- | --- |
| idle | glance-up-right、curious-left、attentive-left、glance-down、gentle-down-left、playful-right | 自然、好奇、轻松 |
| working | attentive-left、glance-down、focused-left、skeptical-left、skeptical-right | 注视、专注、思考 |

attentive-left与glance-down为两个状态共用。两池并集覆盖9个可复用expression。

预览用`adb shell am start -n com.flexiv.mico.expression/.MainActivity --ez preview true`启动；底部六按钮手选状态，并显示当前expression编号、步骤和本步时长。此模式由本地按钮驱动；Web语音服务可以继续运行。恢复真实同步时按上文配置endpoint重新启动Activity。

调试检查可使用 `tests/test_expression_rk.py --serial 10.42.0.50:5555 --leave-state working`，检查后停在working预览；该选项仅在离线预览中操作状态按钮。
