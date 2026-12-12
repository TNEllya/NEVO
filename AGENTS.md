# NEVO — Agent 指令

## 项目概述

NEVO 是一个多平台 VoIP 语音通信系统，包含 C++ 核心引擎、Qt Quick 桌面客户端（`client-qt/`）、Kotlin Android 客户端。

## 构建与测试

```bash
# 构建（需要 vcpkg 工具链）
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release

# 运行测试
cd build && ctest --output-on-failure -C Release
```

> Windows + Visual Studio 生成器下，`cmake --build` 的并行构建偶发以退出码 1 结束且不输出错误
> （MSBuild 节点调度问题）；遇到时改用串行：`cmake --build build --config Release --parallel 1`。

## 核心代码边界（高保护）

以下路径为系统核心，变更需要额外谨慎，PR 需要代码所有者审查：

| 路径 | 职责 | 保护原因 |
|------|------|----------|
| `src/core/` | 音频编解码（Opus）、协议编解码、数据模型（Channel/User/Permission）、VAD | 所有平台共享的底层引擎，接口变更影响全局 |
| `src/server/` | 服务器核心、客户端会话管理、音频/视频中继 | 承载所有在线用户的实时通信，错误影响面广 |
| `src/network/` | TCP/UDP 连接管理、NAT 穿透、加密传输（libsodium） | 网络安全与连通性基础，变更可能导致全平台断连 |
| `proto/` | Protobuf 协议定义 | Schema 变更影响所有客户端/服务端兼容性 |

### 核心路径变更规则

1. **不得**在未经审查的情况下修改核心路径的公共接口（头文件中的 public API）
2. **不得**修改 `proto/*.proto` 中已有字段的编号或删除字段（仅可追加）
3. 修改核心路径时必须确认相关测试通过（`tests/core_tests`、`tests/network_tests`、`tests/audio_tests`）
4. 涉及加密或认证逻辑的变更需要安全审查

## 模块结构

```
src/core/       → 核心引擎（无外部依赖，纯逻辑）
src/network/    → 网络传输层（依赖 core）
src/server/     → 服务端（依赖 core + network）
src/client/     → C++ 客户端核心（依赖 core + network）+ Python 协议库（gui_python/）
client-qt/      → Qt 6.8 + Qt Quick 桌面客户端（QML + C++，替代原 Electron 客户端）
mobile/android/ → Kotlin Android 客户端（独立构建，Gradle）
mobile/ios/     → Swift iOS 客户端（开发中，尚未接入正式构建；无 Xcode 工程）
proto/          → Protobuf 协议定义（所有平台共享）
```

## 约束

- **客户端（Qt）改动流程**：QML 以文件形式随二进制发布，改完 `client-qt/qml/` 后必须执行
  `robocopy client-qt\qml build-vs18\bin\Release\qml /MIR`（或直接重新构建）；
  禁止手改 `build-vs18\bin\Release\qml` 里的副本。构建：
  `cmake --build build-vs18 --config Release --target nevo_client_qt`，启动入口 `client-qt\run.cmd`。
  字体（SF Pro Text + 苹方子集，约 15 MB）由 `client-qt/assets/fonttools/build_fonts.py` 生成，
  原始 ttf/otf 不入库；改字号/字重规格后重跑该脚本。
- **旧 Electron 客户端已下线**：源码快照保留在 `backup/electron-client-2026-12-10/`（不入库），
  `webclient/`、`web/`、`nevo-client/`、`installer/` 及其打包脚本已删除，勿再引用。
- **提交前运行 `python scripts/check_repo_integrity.py`**：新增源码文件必须入库，且 `.gitignore`
  不得误伤源码目录（历史事故：未锚定的 `NEVO/` 在 Windows 大小写不敏感文件系统上匹配了
  `src/**/include/nevo/`，导致 21 个必需源文件从未入库，克隆后无法构建）
- `3rdparty/` 目录为第三方库（spdlog、miniaudio），**不可修改**
- 协议变更流程：修改 `proto/*.proto` → 运行 `python scripts/sync_proto_enums.py` → 重新生成各平台代码
- Android 客户端使用 Jetpack Compose，独立 Gradle 构建
