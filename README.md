# NEVO

> 低延迟端到端加密 VoIP 通讯系统 —— 自托管的 TeamSpeak / Mumble / Discord 语音替代方案。

[📜 更新日志](CHANGELOG.md)

NEVO 是一款跨平台实时语音/屏幕共享通信系统：C++20 服务端承载所有在线用户的实时通信，Windows 端提供 Qt Quick 桌面客户端，Android 端提供 Kotlin 原生客户端。全部语音/视频流量均经过端到端加密。

## ✨ 功能特性

### 语音与屏幕共享
- **实时语音**：Opus 编解码（48 kHz），低延迟帧传输
- **屏幕共享**：本机采集 + 频道内广播（30/60 fps、1080p/720p/480p、码率与音源可选）；服务端 H.264 视频通道已就绪，客户端接入中
- **共享大厅**：频道内多路屏幕/音频共享集中展示
- **频道文字聊天**：Emoji、图片与文件传输

### 安全
- **端到端加密**：XChaCha20-Poly1305 AEAD 加密全部语音/视频/控制流量
- **会话密钥自动轮换**（每 10 分钟，20 秒重叠期），密钥轮换全链路传播到媒体层
- TLS 1.2+ 控制通道（OpenSSL，可选）
- 中继数据解密认证，防止伪造与注入

### 网络
- **NAT 穿透四级级联回退**：STUN 探测 → UDP 打洞 → TURN 中继 → 全 TCP 媒体隧道
- 会话断线自动清理、对端重启去重

### 管理与协作
- 层级频道树（创建/删除/重命名/移动）
- 位掩码权限系统（Admin / ChannelAdmin / User / Guest）
- 踢出/封禁/移动用户、管理员认证、服主绑定
- 管理通道：JSON-over-TCP（24433），内置踢人/封禁/管理员认证/采样率设置等命令

### 客户端体验
- 主题切换：浅色 / 深色（Apple 系统色，跟随 SF Pro / 苹方字体）
- 侧栏毛玻璃（Windows Acrylic），可在设置中关闭
- 跨平台：Windows（Qt Quick 客户端）、Android（Kotlin + Jetpack Compose）、iOS（Swift，开发中）

## ⬇️ 下载

- 最新版本见 [Releases](https://github.com/TNEllya/NEVO/releases)
  - `NEVO-Client-<version>-win64.zip` — 免安装便携版，解压后运行 `nevo-client-qt.exe`
  - `NEVO-Setup-<version>.exe` — NSIS 安装包（当前用户目录安装，无需管理员）
- 官网：<https://nevoip.top>

## 🧱 技术栈

| 组件 | 技术 |
|------|------|
| 核心引擎 / 服务端 | C++20 |
| 构建系统 | CMake 3.21+ + vcpkg |
| 异步 I/O | Boost.Asio |
| 音频 | miniaudio + Opus |
| 加密 | libsodium（XChaCha20-Poly1305） |
| 协议 | Protobuf（`proto/`）+ 自定义小端 TLV 线格式 |
| 存储 | SQLite3 |
| 日志 | spdlog |
| 桌面客户端 | C++ / Qt 6.8 + Qt Quick（QML）+ d3d11 RHI |
| Android 客户端 | Kotlin + Jetpack Compose + JNI/C++ |
| iOS 客户端 | Swift + SwiftUI + swift-sodium（开发中） |
| 部署 | Docker / docker-compose，CI 自动发布镜像 |

## 📁 仓库结构

```text
NEVO/
├── src/
│   ├── core/       # 核心引擎：音频编解码、协议编解码、数据模型、权限、VAD（无外部依赖）
│   ├── network/    # 网络传输层：TCP/UDP、NAT 穿透、加密传输、TLS
│   ├── server/     # 服务端：会话管理、音频/视频中继、SQLite 持久化
│   └── client/     # C++ 客户端核心 + Python 协议库（gui_python/）
├── client-qt/      # Qt Quick 桌面客户端：qml/ + src/ + assets/fonts
├── mobile/android/ # Kotlin Android 客户端（独立 Gradle 构建）
├── mobile/ios/     # Swift iOS 客户端（开发中，尚未接入正式构建）
├── proto/          # Protobuf 协议定义（common / control / voice / video）
├── website/        # 项目官网静态页（部署在 nevoip.top）
├── tests/          # GTest 单元测试
├── test/           # 集成测试与跨设备复现脚本
├── docs/           # 设计文档与部署脚本
├── scripts/        # 辅助脚本（协议枚举同步等）
└── 3rdparty/       # 第三方库（miniaudio、spdlog）
```

## 🚀 快速开始

### 服务端：Docker 部署（推荐）

```bash
docker pull nellya/nevo-server:latest
docker run -d --name nevo-server --restart unless-stopped \
  -p 24430:24430/tcp -p 24431:24431/udp -p 24432:24432/udp -p 24433:24433/tcp \
  -v nevo_data:/var/lib/nevo -v nevo_config:/etc/nevo \
  nellya/nevo-server:latest
docker logs -f nevo-server
```

也可以用 `docs/docker-compose.yml`（`cd docs && docker compose up -d`）。
镜像同时发布到 GHCR：`ghcr.io/tnellya/nevo:latest`。

### 服务端：本地构建（需要 vcpkg 工具链）

```bash
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

### 桌面客户端（Qt Quick）

源码位于 `client-qt/`，需要 Qt 6.8 msvc2022_64：

```bash
cmake -S client-qt -B build-vs18 -G "Visual Studio 18 2026" -A x64 ^
      -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64
cmake --build build-vs18 --config Release --target nevo_client_qt
client-qt\run.cmd            # 启动（静态、空闲 0% CPU）
client-qt\run.cmd -Light -Settings
```

### Android 客户端

```bash
cd mobile/android
./gradlew assembleRelease
```

## ⚙️ 配置

服务端默认端口：

| 端口 | 协议 | 用途 |
|------|------|------|
| 24430 | TCP | 客户端控制 / 信令 |
| 24431 | UDP | 语音媒体（Opus） |
| 24432 | UDP | 视频 / 屏幕共享媒体 |
| 24433 | TCP | 管理通道（JSON-over-TCP） |

服务端配置文件见 `server_config.example.json`（TCP/UDP 端口、线程数、日志级别、文件传输限速/并发/大小上限等）。
配置优先级：命令行参数 > 配置文件 > 默认值。

## 🧪 测试

```bash
cd build && ctest --output-on-failure -C Release
```

覆盖范围：核心库（Result\<T\>、Channel、Permission、Opus、JitterBuffer、Mixer、VAD）、网络层（TcpConnection、VoiceCrypto、NatTraversal）、服务端集成测试；另有 `test/` 下的跨设备复现脚本与 Web 客户端测试。

## 📚 文档

- [更新日志](CHANGELOG.md)
- [AGENTS.md](AGENTS.md) — 开发约束与核心代码边界
- [NEVO 项目全面分析报告](NEVO项目分析报告.md)
- `docs/` — 设计文档（协议线格式、跨设备通信修复、屏幕共享设计、自动更新方案等）

## 📄 许可证

保留所有权利（All Rights Reserved）。完整条款见 [LICENSE](LICENSE)。
