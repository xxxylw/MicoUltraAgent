# 固定第三方依赖

本目录随项目一起分发，包含项目需要的第三方头文件、预编译库、版本、来源记录和许可证。不需要访问相邻仓库、.deps、虚拟环境或在线包管理器。

- Boost、JSON、fmt、spdlog、Asio、Eigen 使用头文件。
- OpenSSL、zlib、RDK 和 AMR 提供 Linux x86_64 静态库；RDK 的原生共享依赖保留在 rdk/lib/linux-x86_64/runtime/。
- RDK 2.1 和 AMR SDK 1.0.0 只包含公开头文件及二进制，无 SDK 实现 src/；Python wheel 仅是 RDK 匹配共享依赖的来源，没有打包或执行 Python RDK 模块。
- VERSION 及 manifest.json 记录版本和来源；SHA256SUMS 覆盖所有依赖有效载荷。执行 python3 scripts/verify-vendor.py 可离线校验。
- 编译器、CMake、Linux loader/glibc、libstdc++、libgcc 和 HTTPS 所需系统 CA 证书等基础环境仍由目标系统提供。当前二进制配置面向 Ubuntu 22.04 x86_64，不能直接用于 ARM、Windows 或更旧的 glibc。

不应向 vendor 中复制 .git、构建缓存、虚拟环境或本机配置。更新依赖时作为一个版本整体替换，重新验证 ABI、更新来源/版本与校验清单，并运行两种构建和回归。不要只替换头文件或只替换静态库。

原发行包许可证保存在各依赖目录，RDK 原生共享库的上游许可证及来源见 rdk/licenses/；Ubuntu 元数据引用的标准许可证全文另保存在 licenses/。

Git 对本目录关闭行尾转换，确保跨目录复制或 checkout 后保持原始有效载荷 SHA256。
