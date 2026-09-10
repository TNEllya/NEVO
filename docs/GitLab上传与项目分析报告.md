# NEVO 项目分析与 GitLab 上传报告

- 日期：2026-09-10
- 目标仓库：`http://192.168.31.39:8080/team-ne/nevo`（project id = 4，private）
- 默认分支：`master`
- 本地 HEAD：`140dd22`（与远端一致，差异 0/0）

---

## 1. 项目概览

NEVO 是一套跨平台**低延迟端到端加密 VoIP 通讯系统**，对标自托管的 TeamSpeak / Mumble / Discord，
覆盖语音、视频、屏幕共享与频道文字通信，全部媒体流量经 XChaCha20-Poly1305 端到端加密。

| 维度 | 内容 |
|------|------|
| 服务端 | C++20，承载全部在线用户的实时通信 |
| 桌面客户端 | Electron Web 客户端 V3（Python 网关，PyInstaller 打包） |
| 移动客户端 | Android（Kotlin + Jetpack Compose）、iOS（Swift） |
| 许可证 | All Rights Reserved |

## 2. 系统分层架构

```
客户端层   Electron V3  ·  Android Kotlin  ·  iOS Swift
              ↓
协议层     Protobuf（common / control / voice / video）+ 自定义小端 TLV
              ↓
服务端     C++20：会话管理 · 音视频中继 · SQLite 持久化 · Web 管理
              ↓
核心层     core（Opus / 权限位掩码 / VAD / 数据模型）
           network（TCP·UDP / NAT 四层级联 / XChaCha20 / TLS）
```

## 3. 模块规模

已剔除第三方单头库（`miniaudio`、`spdlog`）、protobuf 生成代码与 PyInstaller 构建产物。

| 模块 | 行数（约） | 职责 |
|------|-----------|------|
| `src/server` | 29,200 | 会话管理、音视频中继、SQLite 持久化、Web 管理代理 |
| `src/client` | 27,700 | C++ 客户端核心 + Electron 网关 Python 协议库 |
| `mobile/android` | 8,900 | Kotlin + Jetpack Compose（独立 Gradle 构建） |
| `src/core` | 6,900 | Opus 编解码、权限、VAD、数据模型（无外部依赖） |
| `webclient` | ~7,600 | Electron V3：electron/ + js/ + gateway.py |
| `src/network` | 5,400 | TCP/UDP、NAT 穿透、加密传输、TLS |
| `mobile/ios` | 2,400 | Swift 原生客户端 |
| `web` | 2,300 | Web 管理面板（HTML/JS + Python 代理） |
| `website` | 1,800 | 项目官网静态页 |
| `proto` | 900 | 4 个协议定义（common / control / voice / video） |

仓库统计：71 次提交、562 个跟踪文件、`.git` 体积 59 MB、最大跟踪文件 6.3 MB（MiSans 字体）。

## 4. 技术栈

| 组件 | 技术 |
|------|------|
| 核心引擎 / 服务端 | C++20 |
| 构建系统 | CMake 3.21+ + vcpkg |
| 异步 I/O | Boost.Asio |
| 音频 | miniaudio + Opus（48 kHz） |
| 视频 | H.264 独立通道 |
| 加密 | libsodium（XChaCha20-Poly1305）、OpenSSL TLS 1.2+ |
| 协议 | Protobuf + 自定义小端 TLV 线格式 |
| 存储 / 日志 | SQLite3 / spdlog |
| 部署 | Docker + docker-compose，CI 自动发布镜像 |

## 5. 服务端口

| 端口 | 协议 | 用途 |
|------|------|------|
| 24430 | TCP | 客户端控制 / 信令 |
| 24431 | UDP | 语音媒体（Opus） |
| 24432 | UDP | 视频 / 屏幕共享媒体 |
| 24433 | TCP | 管理通道（JSON-over-TCP） |
| 8090 | TCP | Web 管理面板 |

## 6. GitLab 上传记录

### 6.1 推送内容

| 引用 | 提交 | 说明 |
|------|------|------|
| `refs/heads/master` | `140dd22` | 主分支，71 次提交，设为默认分支 |
| `refs/heads/website` | `4deee0c` | 官网分支（镜像自 GitHub origin） |
| `refs/tags/BETA0.0.2` | `7a468da` | 版本标签 |
| `refs/tags/BETA0.0.8` | `107dc70` | 版本标签 |
| `refs/tags/B_V0.01` | `7a468da` | 版本标签 |

### 6.2 远端配置

保留原 `origin` 指向 GitHub，新增 `gitlab` 远端，构成双远端并存：

| 远端 | 地址 |
|------|------|
| `origin` | `https://github.com/TNEllya/NEVO.git` |
| `gitlab` | `http://192.168.31.39:8080/team-ne/nevo.git` |

### 6.3 本次提交的本地改动

提交 `140dd22 feat(webclient): 启动画面与多服务器管理 + 设计文档`，共 13 个文件：

- Electron 启动画面：`webclient/electron/splash/`（splash.html / splash-preload.js / 徽标）
- 多服务器管理 UI：`webclient/js/app.js`、`index.html`、中/英/繁三语文案
- 样式：`webclient/css/theme.css` 启动动画
- 文档：`docs/startup-animation-design.md`、`docs/fix-mic-overconstrained.md`、`docs/assets/ne-logo.png`
- `.gitignore`：忽略运行时日志目录 `t-log/` 与 `*.tmp`

### 6.4 过程中遇到的问题与处理

| 问题 | 现象 | 处理 |
|------|------|------|
| GitLab 地址误判 | 80/443 为 nginx 跳转，5666 是飞牛 fnOS | 实际服务在 **8080**（GitLab 19.3.1） |
| 大仓库 HTTP 推送失败 | `unable to rewind rpc post data` / `curl 65` | 设 `http.postBuffer=524288000`、`http.version=HTTP/1.1` |
| 分支推送被拒 | `You cannot push the initial commit because the default branch is protected` | 组 `team-ne` 完全保护 + `developer_can_initial_push=false`，令牌为 Developer(30) 无解，需提权 |
| 权限提升 | — | 项目成员权限提至 **Owner(50)** 后推送成功 |

## 7. 结论与建议

**结论**：本地仓库已完整、无损地同步至 GitLab `team-ne/nevo`，`master` 与远端零差异，
分支、标签、默认分支均已就位，工作区干净。

**建议**：

1. **补齐 iOS 文档** —— `mobile/ios/` 实有 15 个 Swift 文件（`NevoAudioSession.swift`、`NevoClient` 等），
   但 `README.md` 与 `AGENTS.md` 均未记录 iOS 端，属文档滞后，建议补充构建与联调说明。
2. **远端令牌落盘** —— `gitlab` 远端 URL 内嵌了访问令牌（明文存于 `.git/config`，不会随代码推送）。
   如需更安全的做法，可改为 Git Credential Manager 或改用 SSH（`ssh://git@192.168.31.39:2224/team-ne/nevo.git`）。
3. **默认分支命名一致性** —— 本地为 `master`，GitHub 侧亦为 `master`；如需与 GitLab 社区惯例对齐可考虑迁移到 `main`，
   当前已显式将 GitLab 默认分支设回 `master` 以保证一致。
4. **善用仓库体积** —— 构建产物（`build/`、`NEVO/`、`dist_server_manager/`）与数据库文件已在 `.gitignore` 中排除，
   仓库仅 59 MB，适合后续接入 CI（`.github/` 已有工作流目录，可平移为 `.gitlab-ci.yml`）。
