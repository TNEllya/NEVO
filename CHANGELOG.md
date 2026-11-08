# 更新日志

本项目所有重要变更记录在此文件。格式遵循 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/) 思路。

## [未发布]

### 修复
- 服务端：视频中继 TCP 源端点映射污染 —— TCP 隧道来源不再写入客户端端点映射（占位端点
  `0.0.0.0:0` 曾导致同频道多 TCP 源时重复下发）；中继目标改为按用户聚合，
  TCP 会话优先 / UDP 端点回退，并支持**纯 TCP 接收者**（无 UDP 端点映射）接收视频
- 客户端（Electron）：双击后完全无反应 / 无进程的启动失败修复 ——
  单实例锁误报时不再直接静默退出；自动识别并处理占用锁的无窗口僵尸实例；
  新增 `startup.log` 启动阶段日志与未捕获异常弹框；网关 `spawn` 失败不再抛未捕获异常
- 客户端启动崩溃（`0x80000003`，Chromium 在加载应用代码前终止）：
  新增 `NEVO.exe` 启动器，默认参数启动失败时自动依次回退到
  `--no-sandbox` / `--disable-gpu` 等组合，并清理 `ELECTRON_RUN_AS_NODE`、
  `CHROME_CRASHPAD_PIPE_NAME` 等干扰变量；每次尝试写入 `launch.log`。
  打包运行时由 Electron 33.4.11 升级到 38.8.6
- 客户端更新器：增量更新后的自动重启改为优先经 `NEVO.exe` 启动器启动，
  避免重启后丢失 `--no-sandbox` 等兜底参数
- 客户端卡在加载页无法进入主界面：网关改为无管道启动（`cmd` 重定向到 `gateway.log`），
  修复受限/沙箱环境下 `spawn` 管道被拒绝（EPERM）导致网关起不来的问题；
  网关启动失败或中途退出时立即显示可操作错误页（不再无限循环启动动画）；
  `startup.log` / `gateway.log` 同时写入客户端目录，便于直接取日志
- 客户端启动后自行退出（残留实例导致单实例锁误判）：单实例判断改为**检测本地网关 8088
  是否有服务响应**，不再依赖 `tasklist` 窗口标题（中文系统下无窗口进程标题为本地化占位符，
  会误判为“已有可见实例”）；锁误报但网关未运行时继续启动
- 客户端卡在启动画面（启动动画无限循环）：`session.clearCache()` /
  `clearStorageData()` 在部分环境（Electron 38 + Windows 11 25H2/安全软件）不会返回，
  现已加 3 秒超时并继续加载；新增 30 秒启动看门狗强制收起 splash；
  同时记录 renderer 控制台/did-finish-load/preload 错误便于诊断
- 客户端进入界面后卡死数秒闪退（`0xc0000005`）：事件日志确认是**游戏加加（GamePP）**
  把 `GPP64.dll` 注入 `NEVO-runtime.exe` 后崩溃；启动器新增“窗口出现后 15 秒稳定性
  监控”，崩溃时清理残留网关并改用下一组参数重试，同时尽力结束 GamePP 计划任务；
  全部失败时明确提示退出/卸载 游戏加加与 360/EA 覆盖层
- 客户端便携式 userData：配置/锁文件/缓存改到客户端目录 `userdata/`（启动器传
  `--user-data-dir`），规避安全软件拦截 `%APPDATA%` 写入导致的单实例锁失败、
  缓存初始化失败与启动卡住；直接运行 runtime 时也有不可写自动回退
- 网关父进程看门狗：Electron 主进程被注入/硬崩溃时，网关约 2 秒内自动退出，
  不再残留占用 8088 导致下次启动被误判为“已有实例”

### 测试
- 新增 VideoRelay TCP 中继 6 项 GTest：重复下发、纯 TCP 接收、频道隔离、包头身份伪造、
  缺失 sender_id 的 AAD 回填、UDP 回退；测试总数 459 → 465

### 工具
- `scripts/sync_proto_enums.py` 重写：修正过期的 C++ 头路径与已不存在的 `constexpr MSG_*` 匹配，
  改为按 `enum class` 解析并映射 `MSG_` 命名；内部 `ResultCode` 与线上 proto 枚举有意解耦，不再误报

### 仓库
- 修复 `.gitignore` 未锚定 `NEVO/` 在 Windows 上误伤 `src/**/include/nevo/` 的问题，
  补回 21 个从未入库的必需源码文件（core video 头、VideoCallManager.h、ThemeManager.h、
  16 个 Android Kotlin 文件），此前 clone 后无法构建
- 新增 `scripts/check_repo_integrity.py`（未跟踪/被忽略源码 + C++ include 闭包检查）并接入 CI
- 新增 `scripts/pack_app_asar.js`：修改 `webclient/electron` 后重新打包 app.asar（可复现，哈希稳定）

### 文档
- 新增 `LICENSE`（专有许可）；补齐 BETA0.0.5–0.0.8 变更记录；README/AGENTS 补充 iOS 端说明

## [BETA0.0.8] — 2026-08-28

### 变更
- 更新器：发布签名密钥再次轮换，新公钥入库、旧公钥移入 `LEGACY_PUBLIC_KEYS_HEX`（双公钥兼容历史清单）
- 更新器：`releases/latest/download/latest.json` CDN 缓存指向旧版（0.0.5）的覆盖处理

### 修复
- Web 客户端：视频/屏幕共享黑屏系列修复 —— 传递 H.264 `decoderConfig.description`、响应关键帧请求、
  静止画面关键帧保活、解码器尺寸变化重建、编码异常不再静默吞噬
- Web 客户端：发送端 gateway 重启后视频 seq 归 0 被误判为重复（去重会话重置检测）
- 客户端：退出时只结束自身启动的 Gateway 进程，避免误伤浏览器

## [BETA0.0.5 – BETA0.0.7] — 2026-08-14 ~ 2026-08-26

> 该区间未单独打 tag，按提交记录汇总。

### 新增
- Web 客户端：屏幕共享本地预览、预览浮窗小窗化/关闭、共享参数设置（分辨率/帧率/码率/声音）
- Web 客户端：设置页实时日志面板（客户端 + 网关日志显示与导出）
- Web 客户端：频道内屏幕共享与共享音频（流类型区分、独立按钮、共享浮窗）
- 测试：WS 全链路 E2E（浏览器 WebSocket → gateway → 服务器 → gateway → WebSocket）

### 修复
- 服务端：屏幕共享状态信令全链路丢失 —— 补 Register 消息编解码（ScreenShare）
- 视频/屏幕共享/音频共享 TCP 隧道：外网 NAT 场景 UDP 不可达时媒体改走 TCP（与语音对称）
- V3 与 v1 客户端视频 / 屏幕共享 / 共享音频互通（`stream_type` 区分）
- 发送端帧循环标志位顺序错误导致共享与视频一帧都不发
- 关闭 Electron 客户端时 Gateway 进程残留（双机制清理）
- Gateway 空闲退出宽限期 60s → 300s，容忍测试与使用间隙

## [BETA0.0.4] — 2026-08-14

### 新增
- Web 客户端：视频大厅（多人视频）
- Web 客户端：主题样式（浅色 / 深色 / 跟随系统）
- Web 客户端：版本号动态化 —— 随更新变化，本地开发显示 dev

### 修复
- Web 客户端：对端重启后语音去重修复
- 服务端：音频中继空载荷丢弃，避免无效转发
- 网络层：TcpConnection 读循环修复，防止断连后静默卡死

## [BETA0.0.3] — 2026-08-14

> 以新 tag 重新发布，绕过 GitHub Release CDN 缓存。

### 变更
- 更新器：签名密钥轮换（双公钥兼容）
- Web 客户端：静音/闭麦按钮真正生效（V3 网关媒体层 + v1 闭麦隐式静音）
- 服务端：外网无法加入服务器修复 —— 全 TCP 媒体隧道 + 中继解密认证 + 会话清理
- Web 客户端：V3 跨设备语音/视频通讯恢复
- 安全：全仓敏感内容清理（内网 IP/用户名环境变量化 + .gitignore 加固）
- 安全：修复 Mimosa 深度扫描发现的 15 项问题
- 安全加固 + 文件传输全链路 + 协议统一 + 测试恢复
- 清理：打包冒烟发现的入口残留引用

## [BETA0.0.2] — 2026-08-11 ~ 2026-08-13

### 更新器系统（客户端自动更新）
- 更新清单（manifest）解析与镜像代理
- 多源路由探测（延迟/速度排序）与 404 语义处理
- 多路由下载：故障转移 + 断点续传
- 增量（delta）更新包应用、自动暂存与回滚
- 更新引擎状态机（双源检查）
- 更新器 UI（设置页）+ IPC 集成 + 手动切换/重新探测
- 更新包签名清单校验
- 更新器 e2e 集成测试

### 安全 / 稳定性
- 修复 Mimosa 深度扫描发现的 15 项问题（→ 2 项静态 advisory）
- 全仓敏感内容清理（内网 IP/用户名环境变量化、.gitignore 加固、删除泄露日志）
- 文件传输全链路（限速、并发上限、大小限制）
- 协议统一与测试恢复

## [2026-05-27]

- 生产级 Docker 部署方案（Dockerfile + docker-compose + 一键拉取/部署脚本）
- CI：Docker 镜像自动构建与发布（GitHub Actions）

## [2026-05-26]

- 客户端：浅色 / 深色 / 跟随系统主题切换（集中式 ThemeManager）
- 客户端：基于 GitHub Release 的自动更新系统
- 仓库：移除大体积二进制文件出 git 跟踪

## [2026-04-30] — 初始版本

- NEVO 加密 VoIP 应用初始版本：C++20 核心 + Python GUI 客户端/服务端
- TURN MESSAGE-INTEGRITY 实现，补充协议 ResultCode
