# MicoUltraAgent 安装与升级

当前发布为 `v0.3.0-alpha.1`，用于部署试验。Linux目标为Ubuntu22.04 x86_64或ARM64（aarch64），APK最低Android8；已核查的RK环境为Android12/WebView95。按上位机架构选择amd64或arm64 DEB。双端显示协议版本为1。

## 下载与校验

从私有仓库对应Release下载DEB、APK、SHA256SUMS、release-manifest.json与本说明到同一目录，执行：

```bash
sha256sum --check SHA256SUMS
```

仓库成员才可访问私有Release。校验文件用于完整性核对，不能代替可信下载来源。

## Linux上位机

```bash
sudo apt install ./micoultra-agent_0.3.0-alpha.1_amd64.deb
sudoedit /etc/micoultra/local.json
```

附件文件名使用连字符；DEB内部版本为0.3.0~alpha.2，以遵循Debian预发布排序。文件名不含波浪号，避免GitHub上传时改名破坏校验清单。

用`dpkg --print-architecture`确认目标架构：amd64使用上面的包；arm64改用`micoultra-agent_0.3.0-alpha.1_arm64.deb`，二者互斥安装。ARM64包包含同版本RDK/AMR适配器，RK Android板使用APK，不能安装Linux DEB。

按用户要求，本次将试发布统一为alpha.1。若已安装之前alpha.2的DEB，需显式使用`sudo apt install --allow-downgrades ./micoultra-agent_0.3.0-alpha.1_对应架构.deb`；先备份设备配置。APK仍使用原发布证书，versionCode递增至30003，允许从先前发布APK覆盖升级。

包内含C++程序、配套RDK/AMR运行库、知识库、Python维护页面和两个systemd服务。基础依赖由apt检查：glibc>=2.35、libstdc++>=12、libgcc、根证书、Python3.10以上、adduser及systemd。不需要编译器、CMake、AndroidSDK或scrcpy；离线目标机需事先备齐基础系统依赖。

首次安装创建micoultra系统用户、权限0640的配置模板，并启用下次开机启动；不会立即连接设备。**在首次启动或重启机器前完成配置**：board.host填写本套RK地址；llm填写有效端点、模型和私有凭据并启用；display启用并监听设备网卡地址，设置每套设备独立的随机令牌；知识库默认使用安装包内knowledge。保持robot.mode=disabled，直至完成动作实机验收。不要直接复用开发电脑的私密配置或网卡IP。

当前核查固件可用tts.recovery=reset，启动/重连自动清理旧播报并等待引擎就绪，无需Web确认。该操作短暂重启语音与摄像采集；其他厂家固件先验证兼容性。目标厂家基线为ControlService1.29、UARTService1.27、六麦AIUIService1.3.0.fcacca0d、SDK6.8.0002.0042。包不附带厂家APK、云端授权或凭据。

检查配置并启动：

```bash
cd /usr/lib/micoultra
sudo -u micoultra ./bin/micoultra-agent --config /etc/micoultra/local.json --check-config
sudo systemctl enable --now micoultra-agent.service
systemctl status micoultra-agent.service
journalctl -u micoultra-agent.service -f
```

常驻程序无需Web。程序在/usr/lib/micoultra，设备配置在/etc/micoultra，运行数据在/var/lib/micoultra，Web日志在/var/log/micoultra；C++服务日志进入journald。服务异常自动重启，网络/RK稍后启动由程序重连处理。不要额外手动启动第二个Agent。

## 可选Web维护模式

现有Web管理自己的一个C++子进程，因此两个服务互斥。维护模式同样可开机启动：

```bash
sudo systemctl disable --now micoultra-agent.service
sudo systemctl enable --now micoultra-web.service
```

在上位机打开http://127.0.0.1:8765；从开发电脑访问用SSH转发：

```bash
ssh -L 8765:127.0.0.1:8765 用户名@上位机地址
```

维护页面仅监听本机回环地址，没有对外开放未认证的控制端口。返回无界面模式时，先disable --now micoultra-web，再enable --now micoultra-agent。安装升级保留操作者选择，不同时启用两种模式。

## RK安卓板

首次安装发布签名APK：

```bash
adb -s RK序列号 install --no-incremental --no-streaming -r mico-expressions-0.3.0-alpha.1.apk
adb -s RK序列号 shell am start -W -n com.flexiv.mico.expression/.MainActivity \
  --es endpoint 'ws://上位机IP:8766/presentation?token=本套设备令牌'
```

实际部署替换序列号、IP与令牌，不能把上面的占位符直接使用。连接保存在APK私有配置，普通覆盖升级保留。APK自带渲染资源，不依赖在线网页；RK通过HDMI直接输出屏幕，scrcpy仅为开发观察工具。WS适用于隔离设备网，跨不可信网络需另配TLS。

**从以前的调试签名迁移时**，同包名发布签名不能直接覆盖。先记录设备连接设置，再由操作者卸载旧调试应用、安装发布APK并重新配置；卸载会清空应用私有设置。本次发布不自动卸载现有设备应用。之后正式版本均使用同一发布签名，可直接覆盖升级。发布签名APK关闭WebView调试。

RK首次配网、厂商语音服务/授权和前台开机启动由设备部署流程配置；本版不宣称普通APK安装后已自动获得系统Launcher/开机前台权限。目标RK需要单独完成断电冷启动和HDMI验收。

## 升级与回退

安装新DEB时保留/etc/micoultra/local.json，并重启此前正在运行的服务；新模板在/usr/lib/micoultra/config/example.json。升级前自行备份设备配置。卸载/清除软件包也保留设备配置与日志，避免意外丢失密钥；彻底清理需操作者另行处理。

回退上位机可安装已保留的旧DEB：sudo apt install --allow-downgrades ./旧版本.deb，之后检查配置兼容性。APK可在同签名且系统允许时用adb install -r -d尝试回退；发布APK降级可能被系统拒绝，不保证无损回退。每个Release都应保留对应APK、协议和配置记录。

本版通过离线协议/对话、包迁移和开发RK短时测试；另一台物理上位机、整机断电启动、长期运行和真实机器人动作仍待验收。
