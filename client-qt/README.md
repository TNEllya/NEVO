# NEVO 客户端（Qt / QML 重写）

替代 `webclient/`（Electron）的轻量客户端。当前为**测试版**：完整界面 + 真实协议层（登录 / 频道列表 / 进频道 / 成员 / 聊天广播 / 延迟），**启动即自动连接 `192.168.31.39:24430`**（用户 `qt-guest`）；原 `qml/mock/Mock.js` 假数据源已删除，未连接时显示空状态。

原 Electron 客户端源码与手写 JS 已备份到 `backup/electron-client-2026-12-10/`（不含 node_modules / build / dist），打包产物 `test\V3-tse-20261120\` 未改动。

## 为什么这样写

| 目标 | 做法 |
|------|------|
| 低内存 | 单进程 Qt Quick 场景图，无 Chromium 多进程；不引入 QtQuick.Controls，控件全部手写（少加载、少一层样式解析） |
| 零图标资源 | 图标用 `QtQuick.Shapes` + `PathSvg` 路径绘制，无图标字体、无 PNG 精灵图；主题色集中在 `qml/theme/Theme.qml` |
| 空闲不耗 CPU | 所有循环动画默认关闭，无动画时场景图不产生任何重绘帧；`--anim` 才启动呼吸点/律动条 |
| 快速迭代 | QML 以文件形式随 `POST_BUILD` 复制到产物目录，改样式只需重拷 `qml/`，不必重新编译 |
| 原生窗口 | 自绘标题栏 + `QWindow::startSystemResize` 边缘缩放 + DWM 圆角/深色边框（`applyNativeFrame`） |

## 视觉：Apple 系统色 + SF Pro / 苹方

配色直接取 Apple HIG 的系统色（深/浅两套，`Theme.qml` 里 `light` 三元式切换）：

| 语义 | 深色 | 浅色 |
|------|------|------|
| label / secondary / tertiary | `#ffffff` / `#99ffffff` / `#4dffffff` | `#1d1d1f` / `#993c3c43` / `#4d3c3c43` |
| 窗口 / 侧栏 / 卡片 | `#1a1a1c` / `#232325` / `#2c2c2e` | `#ececee` / `#f5f5f7` / `#f2f2f7` |
| accent | `#0a84ff` | `#007aff` |
| green / yellow / orange / red | `#32d74b` / `#ffd60a` / `#ff9f0a` / `#ff453a` | `#34c759` / `#ffcc00` / `#ff9500` / `#ff3b30` |
| purple / teal / 管理员 | `#bf5af2` / `#64d2ff` / `#5e5ce6` | `#af52de` / `#30b0c7` / `#5856d6` |

> Qt 的 8 位色值按 **#AARRGGBB** 解析（不是 CSS 的 #RRGGBBAA）。二级/三级文字色写成 `#99ffffff` 而不是 `#ffffff99`，否则会变成淡黄绿色。

字体：Windows 上没有苹果字体，所以随包内置子集（合计 15.3 MB）：

| 文件 | 字重 | 大小 |
|------|------|------|
| `assets/fonts/SF-Pro-Text-{Regular,Medium,Semibold,Bold}.otf` | 400 / 500 / 600 / 700 | 各约 70 KB |
| `assets/fonts/PingFangSC-{Regular,Medium,Semibold}.otf` | 400 / 500 / 600 | 各约 5.2 MB |

- 生成：`python client-qt/assets/fonttools/build_fonts.py`（从 `.tmp/fonts/` 的原始 `SF-Pro-Text-*.otf` 与 `PingFang SC.ttc` 取 face 2/5/8 子集化；拉丁 Basic Latin + Latin-1 + 标点，中文 `U+3000-303F / 4E00-9FFF / FF00-FFEF`）。生僻字（Ext-A/B）不在子集里，回退到 Microsoft YaHei UI。
- 加载：`main.cpp` 的 `loadBundledFonts()` 依次查 `NEVO_FONT_DIR`、`<exe>/assets/fonts`、`<exe>/../assets/fonts`；应用字体的 families 是 `SF Pro Text → PingFang SC → Microsoft YaHei UI → Segoe UI`，靠逐字回退实现「拉丁走 SF、中文走苹方」。
- 字重：正文 400，名字/小标题/徽标 500（Medium），页面标题 600（Semibold）；正文不用 700。行高 1.45，标题字距 −0.3 px、正文 −0.1 px。
- QML 里**不要**写 `font.families`（Qt 6.8 没有这个属性，会报 `Cannot assign to non-existent property "families"` 并让整棵树加载失败）；族链在 C++ 侧设置。

### 第 2 版：更贴近 macOS 观感的细节

| 部位 | 改法 |
|------|------|
| 窗口按钮 | 右上角改成 Apple 交通灯：12 px 圆点（关闭 `#ff5f57` / 最小化 `#febc2e` / 最大化 `#28c840`），符号只在悬停时浮现，间距 4 px |
| 服务器图标 | **默认底色 = 系统黄渐变** `#ffd60a → #ff9f0a`；未选中 0.86 不透明度、悬停 0.95、选中 1.0；圆角 10（squircle），字符用 `#1d1d1f` 深色 |
| 服务器徽标 | 未读数用 accent 蓝（不再是红），16 px 圆 + 2 px 背景色描边 |
| 侧栏选中 | 从「白色 10%」改成 **accent 淡底** `#3a0a84ff`（深）/ `#24007aff`（浅），行高 34→30，图标 16→15 |
| 频道分类标题 | 11 px Medium、字距 0.8、行高 30→24 |
| 消息行 | 头像 38→34，左内距 68→58；**整行悬停浅高亮**；@ 我的行用 accent 淡底 + 左侧 2 px 竖条 |
| 聊天头 | 高 52→48，`#` 图标 19→17 |
| 成员栏 | 宽 216→208，行高 42→38，头像 30→28，副标题 10→11；分组标题 `在线 9` / `离线 3` 用半角空格（不再用破折号） |
| 语音卡 | 高 58→52，圆角 r3，参数文字 10→11，挂断键 32→30 |
| 输入框 | 高 48→46，行内边距 6→8，聚焦时描边变 accent |
| 标题栏 | 高 40→44，去掉与侧栏重复的服务器名，只留品牌标 + `NEVO` 字标（字距 2.2） |
| 圆角 token | r1 6 / **r2 8** / **r3 11**（原来是 6/10/12） |

> 交通灯是 Apple 语义，Windows 上没有对应约定；如果要给最终用户保持 Windows 习惯，把 `WinButton.qml` 换回原来的方形按钮即可（只影响该文件）。

## 目录

```
client-qt/
├─ CMakeLists.txt          Qt6 Core/Gui/Qml/Quick，Windows 下额外链接 dwmapi
├─ run.ps1                 免配置启动（自动把 Qt bin 加进 PATH）
├─ src/
│  ├─ main.cpp             QQuickView 启动、字体/高 DPI、命令行、截图模式
│  └─ windowcontrol.h/.cpp 标题栏拖拽、系统缩放、最大化、平台信息
└─ qml/
   ├─ Main.qml             窗口骨架：标题栏 / 服务器栏 / 频道栏 / 聊天区 / 成员栏
   ├─ theme/Theme.qml      颜色、圆角、字号、动效开关（singleton）
   └─ components/          Avatar ChannelRow Composer Icon IconButton MemberRow
                           MessageRow ScrollThumb ServerButton VoiceCard WinButton
```

## 构建

需要 Qt 6.8.3 msvc2022_64（本机在 `C:\Qt\6.8.3\msvc2022_64`）+ VS 2026 工具链。

```powershell
cmake -S client-qt -B build-qt -G "Visual Studio 18 2026" -A x64 `
      -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64
cmake --build build-qt --config Release --parallel 4
```

产物：`build-qt/Release/nevo-client-qt.exe`（约 33 KB，依赖 Qt 运行库）+ 同级 `qml/`（约 300 KB）与 `assets/fonts/`（15.3 MB）。

### 带协议层构建（推荐）

Qt 客户端可以直接链接 C++ 客户端核心 `nevo_client`，连服务器的 TCP 控制通道（默认 24430），
不走 Python 网关。此时要在**主工程**里构建，才能拿到 `nevo_core` / `nevo_network` / protobuf 等依赖：

```powershell
cmake -S . -B build-vs18 -G "Visual Studio 18 2026" -A x64 `
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
      -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64 `
      -DNEVO_BUILD_QT_CLIENT=ON -DBUILD_TESTING=OFF
cmake --build build-vs18 --config Release --target nevo_client_qt --parallel 6
```

产物 `build-vs18/bin/Release/nevo-client-qt.exe`（约 1.9 MB，静态链接 boost/protobuf/sodium，
DLL 只留 opus/protobuf/sodium/openssl 那几个）。`BUILD_TESTING=OFF` 是因为 gtest 走 FetchContent
拉 github.com，内网/离线环境会卡住。

只改了 QML 时不需要重编：

```powershell
robocopy client-qt\qml build-qt\Release\qml /MIR
```

## 运行

```powershell
.\client-qt\run.ps1              # 静态模式，空闲 0% CPU
.\client-qt\run.ps1 -Anim        # 开呼吸点/律动条（演示用）
.\client-qt\run.ps1 -Light       # 浅色模式
```

常用参数：

| 参数 | 说明 |
|------|------|
| `--anim` | 开启动效（默认关闭；关掉时窗口空闲不重绘） |
| `--light` | 浅色 Apple 系统色 + 浅色 DWM 边框 |
| `--voice 0\|1` | 是否显示语音卡片 |
| `--members 0\|1` | 是否显示成员栏（`0` 即窄窗布局） |
| `--width/--height` | 指定窗口尺寸（默认 1180×760，最小 960×620） |
| `--qml <dir>` | 指定 QML 根目录（热改样式用） |
| `--screenshot <png> --delay <ms>` | 截图后退出，用于 UI 回归对比 |

排查 QML 警告要设 `QT_ASSUME_STDERR_HAS_CONSOLE=1`（WIN32 程序默认没有 stderr 控制台）。

## 协议层联调

客户端直连 C++ 服务端（`nevo_server`），链路是：**TCP 24430 控制通道 + 自定义线格式**。

```powershell
# 1) 起服务端（数据库为空时会自动建 Root(1)/Lobby(2) 两个默认频道）
.\build\bin\Release\nevo_server.exe --db .tmp\test-server\nevo.db --server-name "NEVO 本地测试"

# 2) 起两个客户端，进同一个大厅，互相能看到消息
$env:PATH = "C:\Qt\6.8.3\msvc2022_64\bin;" + $env:PATH
.\build-vs18\bin\Release\nevo-client-qt.exe --auto --user 阿岚
.\build-vs18\bin\Release\nevo-client-qt.exe --auto --user lin-shen --say "协议层已打通"
```

| 参数 | 说明 |
|------|------|
| `--host` / `--port` | 服务器地址与 TCP 端口（默认 `192.168.31.39:24430`） |
| `--user` / `--password` | 登录名与口令；服务端对**不存在的用户名自动注册**，口令留空即空密码 |
| `--no-auto` | 只打开界面、不自动连接（默认启动 120 ms 后自动连 `--host` 并进大厅 ChannelId 2） |
| `--auto` | 兼容旧参数；自动连接现在默认开启 |
| `--say <text>` | 进频道后自动发一条消息，用于双端联调（文本含空格时整体加引号） |
| `--attach <path>` | 把一个本地文件挂到输入框（走真实附件 chip + `[文件]` 拼接），联调用 |
| `--lang zh\|en` | 界面语言（`I18n` 单例；覆盖设置面板、弹窗、共享页、输入框占位等 60 项） |
| `--share` / `--share-auto` | 启动即打开屏幕共享页 / 同时立即开始采集（截图与联调用） |
| `--add-server` / `--emoji` | 启动即打开「添加服务器」弹窗 / 表情选择器（截图用） |
| `--server-name` | 界面显示的服务器名（协议不下发服务器名，仅本地展示） |
| `--delay` / `--screenshot` | 联调时延时截图，便于归档证据 |

联调时建议设 `NEVO_DEBUG=1`（打开 spdlog debug 级别），日志能看到
`Sent control message type=LoginRequest` → `Login successful: user_id=…` → `Joined channel 2`
→ `Handling control message type=ChatBroadcast` 的完整链路。

### 线格式（与 Python 网关一致）

控制消息不是裸 Protobuf，而是自定义线格式：

```
[4B LE case_value][4B LE inner_len][inner TLV...]
```

- 服务端（和 Python 的 `nevo_wire.py`）是权威实现，`src/core/src/protocol/PacketCodec.cpp` 里有
  `decodeCustomWirePayload` / `encodeCustomWirePayload`，但它**只覆盖服务端→客户端方向的类型**。
- 客户端上行消息由 `src/client/src/ClientWireCodec.cpp` 编码（login/join/leave/chat/mute/ptt/
  speaking/ping/管理操作），下行消息也由它解码（login_response/channel_list/user_joined/
  user_left/user_speaking/server_message/chat_broadcast/udp_ping_response）。
- 如果协议加了新消息类型，**两侧都要补**：core 的 `CASE_ENCODERS` 与 `ClientWireCodec` 的
  `encodeClientControlPayload` / `decodeServerControlPayload`。
- 客户端上行必须按服务端读序写字段（对照 `PacketCodec.cpp` 里的 `decodeXxx()`），否则服务端会报
  `Unknown custom wire case_value`。

### 语音通道的两个本机快速路径

本机/局域网服务器（`127.0.0.1`、`10/8`、`172.16/12`、`192.168/16`、`169.254/16`）会自动跳过 NAT：

- `stunProbe()` 直接返回 `NatType::Open`，不再去问 `stun.l.google.com`（离线环境会卡 10 s 以上）。
- `establishUdpChannel()` 直接走 `fallbackToTcpTunnel()`，因为双栈 UDP socket 向 IPv4 端点发送会
  `WSAEADDRNOTAVAIL`，本机联调没必要打洞，语音走 TCP 隧道即可。

## 视觉与动效（第 4 版：细节与流畅度）

原则：**动效分两类**。一次性过渡（悬停/按下/展开/淡入）用 `Behavior`/短动画，状态变化时跑一次即停，
不影响空闲重绘；循环装饰动画（呼吸点、音量律动）仍只由 `--anim` 打开，默认关。
因此静态运行时 CPU 仍是 0%。

圆角体系：`r1 8 / r2 10 / r3 12 / r4 16 / rPill 999`（`Theme.qml`）。
时长体系：`animFast 120 ms / anim 165 ms / animSlow 240 ms`，统一 `Easing.OutCubic`。

| 位置 | 细节 |
|------|------|
| 侧栏频道行 | 悬停圆角高亮（`Theme.hover`）、选中左侧 3 px accent 胶囊（高 16，`Behavior` 过渡）、active 图标转 accent |
| 图标按钮 | 圆形热区 `rPill`、悬停底色渐入、按下 `scale 0.90` 回弹 130 ms |
| 服务器按钮 | 悬停 `scale 1.04`、两层柔和投影、`radius 13`、渐变内顶部 `#24ffffff` 高光 |
| 输入框 | `radius r4`、聚焦时外扩 3 px `Theme.glow` 光晕、边框色 120 ms 过渡 |
| 消息行 | 首次出现 `opacity 0→1` + `scale 0.992→1`（170 ms）、悬停整行圆角 `r3` 底色 |
| 消息区 | 切换频道时 `opacity 0.35→1` 淡入（170 ms）、底部 26 px 渐隐遮罩收束到输入栏 |
| 连接浮层 | 卡片 `r4` + 投影（深色 `#4d000000`）、出现时 `opacity 1 / scale 0.96→1` |
| 成员栏 | 折叠宽度 `240 ms` 过渡；成员行悬停圆角底色；发言头像外扩绿色柔光 |
| 语音卡 | 展开/收起 `240 ms` 高度动画、顶部 1 px `glassLine` 高光 |
| 滚动条 | 6 px、静止 55% 不透明度、拖动/滚动时全显 |

层次（用 1 px 分隔线与顶部高光代替阴影堆叠）：
标题栏底部 `lineSoft`、rail 右侧 `lineSoft`、侧栏右侧 `lineSoft` + 顶部 `glassLine`、
聊天头部底部 `lineSoft`、成员栏左侧 `lineSoft`。

实测（1180×760，静态、无 `--anim`）：

| 指标 | 值 |
|------|-----|
| 空闲 CPU（6 s 采样） | 0.00 s → **0.0% 单核** |
| 工作集 / 私有内存 | 204.6 MB / 183.5 MB |
| 线程数 | 72 |

## 视觉与交互（第 5 版：气泡 / 设置 / 毛玻璃 / 滑入 / Windows 窗口按钮）

| 需求 | 实现 |
|------|------|
| 自己的消息在右侧、iMessage 式气泡 | `MessageRow.qml` 重写：`mine` 时无头像、气泡 `Theme.accent` + 白字、`x = content.width - width` 右贴、时间落在气泡下方；他人消息保留头像 + 昵称 + `bg3` 描边气泡。圆角取 `Theme.r2`（10 px），比 iMessage 的 18 px 收敛 |
| 左下角设置按钮 | 用户卡齿轮图标 → `win.showSettings = true`；`SettingsPanel.qml` 右侧抽屉（宽 330、`y: 52`、`Behavior` 240 ms 滑入、`#20000000`/`#40000000` 遮罩），内含外观分段（深/浅）、侧栏毛玻璃、界面动效、成员列表四个开关与「关于」信息块 |
| 侧栏 macOS 毛玻璃，可在设置里关闭 | 走系统级 Acrylic（`DwmSetWindowAttribute(hwnd, 38, 3)` + `DwmExtendFrameIntoClientArea(-1)`），零渲染开销；`Theme.sidebarColor/railColor/titleBarColor` 用带 alpha 的底色（0.76 / 0.62 / 0.55），主内容区保持不透明。开关关闭时回退纯色。命令行 `--no-glass` 可强制关闭 |
| 频道切换左右滑入 | `Flickable` 上加 `Translate { id: msgShift }` + `NumberAnimation`（210 ms OutCubic）：点击频道时按 `lastChannelIndex` 判断方向，新内容从 ±18 px 滑入并淡入（`fadeMessages(dir)`），协议层推来的频道变化走 `fadeMessages(0)` 只淡入 |
| 右上角改回 Windows 样式 | `WinButton.qml` 重写为 46 × 32、`radius 4`、悬停 `#16ffffff`、关闭键悬停 `#c42b1c`、图标 10 px；标题栏右侧 `spacing: 0` 紧贴窗口边 |

参数补充：`--settings`（启动即展开设置面板）、`--no-glass`（关闭毛玻璃）、`--light`（浅色）、`--channel <id>`、`--say <text>`。

毛玻璃会覆盖 DWM 圆角偏好，所以 `WindowControl::setBackdrop()` 里在 `DwmExtendFrameIntoClientArea` 之后重新写一次 `DWMWA_WINDOW_CORNER_PREFERENCE = ROUND`，否则窗口四角会变直角。

第 5 版实测（1180 × 760，d3d11，毛玻璃开启，QML 静态）：空闲 CPU `0.00 s / 6 s = 0.0%`，WS 192.2 MB / private 177.8 MB / 52 线程。

## 第 6 版：把死按钮接上（加服 / 文件与表情 / 设置音频语言 / 屏幕共享）

上一版界面上有一批「按了没反应」的按钮，这一版逐个接上真实实现。

### 1. 添加服务器（rail 的 `+`）

- `client-qt/qml/components/AddServerDialog.qml`：地址 / 端口 / 用户名 / 口令四个 `LabeledField`，
  底部实时显示 `net.errorText / stateText / displayName`，连接成功后自动关闭。
- 输入控件用自写的 `LabeledField`（`TextInput` + 占位符 + 聚焦描边），不引入
  QtQuick.Controls —— 整套界面仍然只依赖 `QtQuick` + `QtQuick.Window` + `QtQuick.Dialogs`。
- 同一份对话框也被左上角「服务器名 ▾」的连接面板复用参数（默认 `192.168.31.39:24430`、`qt-guest`）。

### 2. 文件与表情（输入框）

- 回形针 / `+` → `QtQuick.Dialogs` 的 `FileDialog`；选中后 `WindowControl::fileLabel(QUrl)`
  生成 `README.md · 23.7 KB` 这样的标签，挂成输入框上方的附件 chip（可点 `×` 移除）。
- 发送时把标签拼进正文（`"\n[文件] " + attachment`），服务端协议只有文本通道，
  所以**传的是文件标签，不是文件本体**。
- 笑脸按钮 → `EmojiPicker.qml`（40 个 emoji，8 列），点击插入光标处并关闭。

### 3. 全局设置（标题栏齿轮）

`client-qt/qml/components/SettingsPanel.qml` 重写为可滚动抽屉，分四组：

| 分组 | 内容 | 落地方式 |
|------|------|----------|
| 外观 | 深色 / 浅色 | `Theme.light` |
| 界面 | 侧栏毛玻璃、界面动效、成员列表 | `WindowControl::setBackdrop` / `Theme.motion` / 成员栏宽度动画 |
| 音频 | 输入设备、输出设备、麦克风电平、重新扫描 | `NetSession::refreshDevices/selectInputDevice/selectOutputDevice` |
| 语言 | 中文 / English | `I18n` 单例 |

设备枚举走的是核心库既有的 `ClientCore::enumerateInputDevices/enumerateOutputDevices`
（miniaudio），在 io 线程执行、`QMetaObject::invokeMethod` 回主线程，不阻塞界面；
`selectInputDevice` 只在已连接/已入频道时下发，离线时只记录选择。

### 4. 屏幕共享页

- 新增 `client-qt/src/screencapture.h|.cpp`：`QScreen::grabWindow` 采集 → 缩放到 1280 宽 →
  `QMutex` 保护的 `QImage`；`ScreenImageProvider` 把最新帧暴露成 `image://screenshare/live?f=<n>`，
  QML 用 `Image { cache: false; asynchronous: true }` 拉流，帧号变化即刷新。
- `client-qt/qml/ScreenSharePage.qml`：左侧列出所有显示器（`DP · 1920×1080 · 主显示器` 等），
  右侧实时预览，底栏 8/10/15/24 fps、频道内广播开关、开始/停止，右下角是已采集帧数 / 单帧耗时 / 分辨率。
- 语音卡上的显示器按钮 → 打开这一页（`VoiceCard.shareRequested` → `win.showShare`）。
- 限制：这是**本机采集 + 本机预览 + 一条文字广播**，没有走 `VideoCallManager` 的编码与推流；
  服务端目前也没有屏幕流通道。要真正共享画面，下一步是把 `IVideoSource` 的屏幕实现接到
  `VideoCallManager::setLocalVideoSource`。

### 这一版踩到的坑

- `Dropdown` 最初用 `visible: height > 0` 判断展开态 —— Column 的 `height` 恒为子项之和，
  于是三个下拉的列表**同时常显**、互相盖住标签；改成 `visible: root.expanded`（隐式高度仍参与布局）。
- `Composer` 的附件 chip：`chip.width` 依赖 `chipRow.implicitWidth`，而 `chipRow` 里的 `Text.width`
  又依赖 `chip.width` → `QML Row: possible QQuickItem::polish() loop` 刷了 177 KB 日志；
  改成 `Text.width: Math.min(implicitWidth, root.width - 76)` 断开环。
- `ScreenSharePage` 的源列表在 `onOpened` 里刷新不够 —— 启动即打开时属性初值不触发变更信号，
  补 `Component.onCompleted: refreshSources()`。
- `SettingsPanel` 的「关于」用内联数组 + `net` 表达式，状态变化不重算；改成
  `readonly property var aboutRows: [...]`，依赖的属性变化时整表重建。

### 验证记录（2026-12-10）

| 场景 | 证据 |
|------|------|
| 加服弹窗 | `.tmp/shots/addserver.png`：地址 `192.168.31.39`、端口 `24430`、口令掩码、状态「未连接」 |
| 表情面板 | `.tmp/shots/emoji.png`：40 个 emoji、8 列、贴在输入框上方 |
| 设置（中文） | `.tmp/shots/settings3.png`：外观 / 界面 / 音频（两个下拉 + 电平条 + 重新扫描）/ 语言 |
| 设置（英文） | `.tmp/shots/settings-en2.png`：`--lang en`，标题与说明整体切换，副标题两行换行 |
| 屏幕共享 | `.tmp/shots/share2.png`：三个显示器、预览出画面、`25 帧 / 29 ms / 1280×720` |
| 附件 + 发送 | `.tmp/shots/attach.png`：右侧蓝气泡 `ATTACH-TEST [文件] README.md · 23.7 KB`，日志 `Sent control message type=ChatSend` → `Received ChatBroadcast` |

三次截图运行 `exit=0`，stderr 里 `Error|Cannot|Unable to assign|ReferenceError` 命中数均为 0。

## 性能实测

同机、同界面内容、1180×760：

| 指标 | Electron 客户端（现网打包版） | Qt 模板 |
|------|------|------|
| 进程数 | 6–8 | **1** |
| 内存（工作集合计） | 267 MB（冷启）→ **620 MB**（预热后 8 进程） | **157 MB**（静态）/ 173 MB（d3d11 峰值） |
| 空闲 CPU（6 秒采样） | 0.13 s ≈ **2.1% 单核** | **0.00 s ≈ 0%** |
| 开动效时 CPU | —（Chromium 常驻合成） | 5.5%（仅呼吸点）/ 22%（呼吸点 + 5 根律动条 @60 fps） |

测法与结论：

- 采样用 `Get-Process` 的 `CPU` 增量 ÷ 采样秒数，工作集取同进程组 `WorkingSet64` 之和。
- 渲染后端对比：**d3d11 最省**（173 MB / private 147 MB）> opengl（265/242）> vulkan（306/308）；software 后端 ws 136 MB / private 74 MB。
- 极简 QML 基线（同二进制、只画一个 Rectangle + Text）为 75.6 MB / 40 线程 → 本模板的界面内容本身约多占 80 MB，主要来自场景图纹理与 QML 类型实例，与代码体积无关。
- 试过但**没有**降低内存：统一字号、去掉全部 Shape 图标、全部文本改 ASCII、限制字形图集尺寸（`QSG_ATLAS_WIDTH/HEIGHT=1024`）、给图标加 `layer.enabled`（后者换 CPU 降 7 个点、内存 +17 MB）。
- `Shape.rendererType` 在 Qt 6.8 是只读属性，不能强制 GeometryRenderer。

## 测试版（默认连 192.168.31.39）

启动即自动连接局域网的 `192.168.31.39:24430`，登录名 `qt-guest`（服务端对不存在的用户名自动注册），
连接成功后自动进大厅（ChannelId 2）。实测链路（`NEVO_DEBUG=1`）：

```
Connecting to 192.168.31.39:24430 as user 'qt-guest' ...
Connected to 192.168.31.39:24430 as 'qt-guest'
Received channel list / Parsed 2 channels from server
Joined channel 2
Sent control message type=ChatSend request_id=0
Received control message type=ChatBroadcast request_id=0
```

- 界面上的服务器名、频道、成员、消息全部来自服务端；离线时显示「未连接服务器」空状态。
- 想连别的地址：`nevo-client-qt.exe --host 10.0.0.5 --port 24430`，或点左上角服务器名展开连接面板改地址（默认已填 `192.168.31.39`）。
- 只开界面不连接：`nevo-client-qt.exe --no-auto`。

## 已知限制

- 已接真实协议层（登录 / 频道列表 / 进频道 / 成员 / 聊天广播 / 延迟），但**未跑过真实音频**：
  语音卡片的电平条仍是定时器波形，没有接 `AudioInput` 的实时电平。
- 协议里没有「文字频道 / 语音频道」区分，界面暂时按「频道里有没有人」推断（有人=语音频道样式）；
  分类（category）行来自 `parent_id != 0` 的层级。
- 未实现：私聊、附件上传、已读回执、@ 提醒的去重、消息历史分页（服务端不下发历史）。
- 未连接时不再有假数据兜底（`qml/mock` 已删除）：频道栏显示「未连接服务器」、成员数 0、聊天区提示点左上角连接。
- 语音卡片是静态展示，未接音频引擎；律动条用固定波形驱动，不是真实电平。
- 无视频、屏幕共享、语音分离（WeSep）入口。
- 未做 `windeployqt` 打包，尚未测安装包体积。
- 字体子集只覆盖 Basic Latin + 常用汉字（U+4E00-9FFF），生僻字与 emoji 走系统回退；`font.families` 在 Qt 6.8 不可用，族链只能在 C++ 侧设。
- 界面文案全部硬编码中文，尚未接 i18n（苹果字体子集也只切了中英文两种）。

## 下一步

1. 语音卡片的电平/时长/抖动接 `AudioInput`/`NetworkManager` 的真实数据，并把说话人高亮接到 `onUserSpeaking`。
2. 列表模型换成 `QAbstractListModel`，去掉 Repeater 全量实例化，长消息列表再加虚拟滚动。
3. 语音卡片接 `src/network/` 的真实 RTP 电平，动画由电平驱动而非定时器。
4. 视频/屏幕共享用 `QVideoSink` + 原生解码，不再走 Chromium。
5. `windeployqt --qmldir client-qt/qml` 出便携包，量体积、做安装器。


## 音频电平 / 说话高亮（第三轮）

协议层打通后接的第一项实时交互：本地麦克风电平驱动 UI，说话状态跨端广播。

### 链路

```
AudioEngine::getCurrentInputLevel()  (input_peak_level_, 原子，0..1)
   ↓ 60 ms QTimer 轮询（NetSession::pollAudio）
net.inputLevel → VoiceCard 五根律动条 / 语音卡左侧呼吸点
   ↓ 说话翻转时
ClientCore::setSpeakingState() → 线格式 case 36 (MSG_SPEAKING_STATE, 载荷 = UserSpeaking{speaking})
   ↓ 服务端按会话 user_id 重写并广播
UserSpeaking → NetSession::onSpeakingFromCore → member.speaking
   ↓
MemberRow 绿色发言条 + Avatar 绿色环
```

要点：

- **线上号与 oneof 号不一致**：`MSG_SPEAKING_STATE = 36`，但 `ControlMessage` 的 oneof 只有 `user_speaking = 10`。
  客户端 `encodeClientControlPayload(msg, case_override)` 支持强制写 36，载荷仍是 user_speaking 的 bool。
- **服务端不补发历史状态**：后进频道的人只能等下一次广播，所以说话期间每 2 秒重报一次（0.5 msg/s）。
- **本机麦克风不可用**：远程会话里默认设备 `麦克风 (ATK Mercury I)` 恒为 0.0，因此加了联调开关
  `--sim-level` / `--sim-speaking`（1=一直说 2=每 2 秒翻转）。

### 本轮修掉的缺陷

| 现象 | 根因 | 修法 |
|------|------|------|
| 语音频道头像显示「林深/阿岚/阿澈」 | 硬编码假名 | `publishChannels` 下发 `voiceNames`（真实成员名） |
| `语音频道` 分类下的空频道显示成文字频道 | 用「有没有人」判类型 | 先看分类名（含「语音」/voice），无分类的顶层叶子才兜底 |
| 延迟显示 `0 ms` | 回环 RTT < 1 ms | 统一显示 `<1 ms` |
| 列表为空时用 Mock 顶替，显示不存在的成员/消息 | `live ? net : Mock` | 测试版直接删除 `qml/mock`，空就是空 |
| 静音/闭麦/挂断按钮点了没反应 | 只是图标，没接线 | 接 `setMuted` / `setDeafened` / `leaveChannelNow`；成员栏同步显示 mic-off / headphones-off |
| `--say` 绕过了输入框 | 直接调 `net.sendMessage` | 改走 QML `uiSend → Composer.submit → submitted` 真实路径 |
| 未加入频道仍显示语音卡、还能发消息 | 没有成员判定 | 语音卡折叠、输入框置灰并提示「先点左侧频道加入」 |
| @ 提及整行蓝底、尖括号被当富文本 | 整行底色 + `Text.StyledText` | 改为正文内联 `<font color>` 着色 + 左侧 2 px 竖条，正文先做 HTML 转义 |

### 已知限制

- **同名账号可重复登录，服务端不踢旧会话**：两个客户端用同一用户名登录会拿到同一个 `user_id`，
  成员栏只显示一行（`成员 1`），消息作者也相同。这是服务端 `handleLogin` 的策略，客户端无法修正。
- 协议不区分文字/语音频道，UI 用分类名启发式，真要做需要在 `proto/control.proto` 增字段（`src/core` 属保护路径）。
- 服务端只把 `ChatBroadcast` 发给同频道成员，所以「其他频道的未读徽标」目前不会亮。

## 打包便携版（test/client）

`windeployqt` 只处理 Qt 自己的依赖，这个客户端还链接了 C++ 协议层，所以必须手工补 6 个 vcpkg 运行时 DLL，否则启动即 `0xC0000135`（STATUS_DLL_NOT_FOUND，进程静默退出、无任何窗口）。

```powershell
$dst = "test\client"
New-Item -ItemType Directory -Force $dst | Out-Null
Copy-Item build-vs18\bin\Release\nevo-client-qt.exe $dst -Force

C:\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe --release --compiler-runtime `
    --no-translations --no-opengl-sw --qmldir client-qt\qml "$dst\nevo-client-qt.exe"

# 协议层依赖（abseil / protobuf / libsodium / OpenSSL / Opus）
Copy-Item build-vs18\bin\Release\*.dll $dst -Force

# 界面资源：只覆盖应用自己的 QML，不能用 /MIR！
# dst\qml 下还有 windeployqt 放进去的 QtQuick / QtQml 等模块，/MIR 会连同它们一起删掉，
# 之后启动就是 `module "QtQuick.Window" is not installed`（exit 3、窗口不出现）。
Copy-Item client-qt\qml\Main.qml, client-qt\qml\ScreenSharePage.qml, client-qt\qml\ServerAdminPage.qml $dst\qml\ -Force
Copy-Item client-qt\qml\theme, client-qt\qml\components, client-qt\qml\i18n $dst\qml\ -Recurse -Force
New-Item -ItemType Directory -Force "$dst\assets\fonts" | Out-Null
Copy-Item client-qt\assets\fonts\* "$dst\assets\fonts\" -Force
New-Item -ItemType Directory -Force "$dst\assets\sounds" | Out-Null
Copy-Item client-qt\assets\sounds\* "$dst\assets\sounds\" -Force
```

成品 76 MB（Qt 运行时 33 MB + 字体 15.3 MB + abseil/protobuf 13 MB + 其余）。验证方式：

```powershell
cd test\client
.\nevo-client-qt.exe --screenshot shot.png --delay 2400 --width 1180 --height 760
```

退出码 0 且 stderr 只有 `fonts loaded ...` / `backdrop: requested=1 available=1` 即正常。

## 第 7 版：服务器管理页 / 双击入频道 / 成员状态 / 字重 / 右下角音频胶囊

用户这一轮提的五件事，逐条落地情况：

### ① 域设置页（`client-qt/qml/ServerAdminPage.qml`，新增）

左侧固定导航：基础设置 / 身份组 / 管理日志 / 成员 / 封禁（红字）删除域。右侧按 `section` 切视图。

- **基础设置**：域头像（首字母渐变块，上传按钮给出「服务端暂无资源接口」提示）、域名称（只读，来自
  `net.serverName`）、**本机备注名**（`QSettings("NEVO","client-qt")` 的 `servers/<host>/nickname`）、域介绍
  （`servers/<host>/intro`）。备注是纯客户端的，换机器不会同步。
- **成员**：`net.allMembers` —— 跨全部频道、按 `id` 去重，行内显示所在频道与是否管理员（`group_id <= 2`），
  右侧 踢出 / 封禁 / 设管理员 三个动作，自己的行不显示动作。
- **封禁 / 管理日志**：协议里只有 `MSG_BAN_USER_REQUEST(26)`，没有「查询封禁列表」，也没有审计日志消息，
  所以这两个列表是**客户端本地维护**的（`banRows_` / `logs_`，日志上限 400 条）。换客户端看不到别人封过谁。
- **身份组**：只有协议内置的 1/2 管理员、3 普通，没有自定义身份组，页面里用说明文字写清。
- **删除域**：二次确认后调 `net.forgetServer()` —— 断开连接 + 清掉本机备注/介绍 + 清空本地封禁与日志，
  不触碰服务端数据（没有「删除服务器」的线上消息）。

打开方式：频道栏标题右侧的滑块图标，或命令行 `--admin [general|roles|logs|members|bans|delete]`。

### ② 双击加入频道 + 进出音效

- `ChannelRow.qml` 新增 `signal doubleClicked()`，`Main.qml` 里 **单击只选中频道**（预览标题、跑滑入动画），
  **双击才 `net.openChannel(id)`** —— 避免误点直接把人拉进语音。
- 音效走 Windows `winmm` 的 `PlaySoundW(..., SND_FILENAME | SND_ASYNC | SND_NODEFAULT)`，没有引入
  Qt6::Multimedia（本机 Qt 安装里就没有这个模块，装了也要多背 5 MB 运行时）。
  `client-qt/assets/sounds/join.wav`（587→880 Hz，14,156 B）与 `leave.wav`（880→554 Hz，15,038 B）
  是 python `wave` 生成的双音，5 ms 起落包络，不会有爆音。
- 触发点在 `Main.qml` 的第二组 `Connections`：监听 `net.inChannel` 翻转，配 `win.wasInChannel` 防重复。

### ③ 成员栏同时显示闭麦与静音

`MemberRow.qml` 右侧 `Row` 里两个独立 `Icon`：`mic-off`（红色，`muted`）、`headphones-off`（灰色，`deafened`），
两者可以同时出现。

**这里有个协议缺口**：服务端只有 `MuteToggle`（`proto/control.proto:134` 的 `bool muted = 1`），
`UserInfo.deafened` 字段虽然存在，但没有任何消息能把客户端的 deafen 状态送上服务端，
所以别人的「闭麦」暂时传不出来。现在的处理是：自己的行用本地 `muted_/deafened_` 补齐，
别人的行只能显示服务端给的 `muted`。要彻底解决需要给 `MuteToggle` 追加 `bool deafened = 2` 并在
`src/server/src/ClientSession.cpp::handleMuteToggle` 里 `user_.setDeafened(...)` —— 属于核心路径变更，留待确认。

### ④ 字体再粗一档

`Theme.qml`：`wRegular 400→500`、`wMedium 500→600`、`wSemibold 600→700`；`main.cpp` 应用字体
`setWeight(QFont::Medium)`。SF Pro Text / 苹方都有完整的 500/600 字重，不会退化成合成加粗。

### ⑤ 语音卡的静音/闭麦移到右下角

`VoiceCard.qml` 只留「屏幕共享 + 红色挂断」；麦克风/耳机移到聊天区右下角的浮动胶囊 `audioPill`
（34 px 高、圆角 17、`anchors.bottom: composerWrap.top`、语音卡展开时额外上移 74 px），
静音/闭麦时变红并换成 `mic-off` / `headphones-off`。左下用户卡只留齿轮。

### 验证记录

| 项 | 证据 |
|----|------|
| 域设置页 | `.tmp/shots/admin1.png`（基础设置全貌）、`admin-members.png`（成员列表，自己无操作按钮） |
| 加入音效 | `Joined channel 2` 之后 `sound: .../assets/sounds/join.wav` |
| 退出音效 | `Left channel` 之后 `sound: .../assets/sounds/leave.wav`（`--leave-after 3000`） |
| 静音跨端可见 | A `--mute`，B 截图里 A 行出现红色 `mic-off`（`.tmp/shots/see-mute.png`） |
| 闭麦双图标 | 自己 `--deafen` 时 `mic-off` + `headphones-off` 同时出现（`.tmp/shots/zoom-self2.png`） |
| 新版主界面 | `.tmp/shots/main1.png`：语音卡只剩屏幕+挂断，右下角音频胶囊，字重更粗 |

> 双击入频道没有做自动化点击验证：当时前台是全屏游戏，`SetCursorPos + mouse_event` 的合成点击
> 全部落进了游戏窗口（QML 侧一条 `channel click` 日志都没有）。逻辑本身只是把原来的单击 handler
> 拆成 `onClicked`（选中）与 `onDoubleClicked`（`net.openChannel`），后者调用的方法与旧版单击完全相同，
> 已通过 `--channel` 参数路径验证过 join 链路。

## 第 8 版：语音条移到右下角 / 服务器设置内嵌 / 换频道双音效 / 应用图标

### 1) 语音条整体贴到聊天区右下角
- `client-qt/qml/Main.qml`：删掉原来的右下角「麦克风 + 耳机」小胶囊（`audioPill`），改成一张完整的浮动语音卡
  `VoiceCard { id: voiceCardFloat; width: Math.min(452, parent.width - 40); height: 54; anchors.right: parent.right;
  rightMargin: 18; anchors.bottom: composerWrap.top; bottomMargin: 8; z: 44 }`，`opacity` 用 `Behavior` 淡入淡出。
- 卡片里依次是：状态点 + 频道名 + `已连接 · N ms`、`Opus · 48 kHz · 32 kbps`、麦克风、闭麦、屏幕、红色挂断。
  麦克风/闭麦从「左下用户卡」移回卡片内（`VoiceCard.qml` 新增 `muted/deafened` 属性与 `muteToggled/deafenToggled` 信号）。
- `voiceWrap` 保留但 `height: 0`（消息区的 `anchors.bottom` 依赖它）；`msgColumn` 末尾加 68 px 占位，滚到底时最后一条不会被浮卡盖住。
- 窄窗口时（宽度 < 400）先隐藏 `Opus · 48 kHz · 32 kbps` 这行参数，保证按钮不被挤掉。

### 2) 「域设置」→「服务器设置」，并且做进应用里
- `client-qt/qml/ServerAdminPage.qml`：标题改「服务器设置」，去掉整屏遮罩与圆角浮层（`margins: 0`、`radius: 0`、`border.width: 0`），
  视觉上就是应用内的一个页面；`Main.qml` 里实例化时锚到 `body` 的上下左右（标题栏与窗口按钮保持可见）。
- 服务器名称支持**本机改名**：`NetSession` 新增 `serverTitle` 属性（`Q_PROPERTY … NOTIFY infoChanged`），
  存 `QSettings("NEVO","client-qt")` 的 `servers/<host>/name`；`connectTo()` 时读回，`serverTitle()` 为空则回退服务端名称。
  说明文字写明「只改本机显示名，不发送到服务端；别人的客户端仍看到服务端名称」。
- 删除区改名「删除服务器」，文案明确「服务端没有删除服务器的协议，只从本机列表移除并清除本机保存的名称/介绍」。

### 3) 换频道时补「退出 → 加入」两声
- 服务端切频道只改 `current_channel`，`inChannel` 一直是 true，原来基于状态翻转的音效不会触发。
- `Main.qml` 新增统一判定 `function syncVoiceSound()`：`!inChannel → inChannel` 播 `join`；反向播 `leave`；
  已在语音里且 `activeChannelId` 变了 → 立刻播 `leave`，170 ms 后用 `switchSoundTimer` 播 `join`。
  状态翻转与频道 id 变化都调它，`soundInChannel` / `soundChannelId` 两个变量消重，避免启动自动进频道时多播一次。
- 新增联调开关 `--switch-after <ms>:<id>`（进频道 N 毫秒后切到指定频道），验证日志：
  `Joined channel 2` → `sound: join.wav` → `switch-after: openChannel(4)` → `sound: leave.wav` → `Joined channel 4` → `sound: join.wav`。

### 4) exe 与任务栏图标
- `client-qt/assets/icon.ico`（20 KB，16/24/32/48/64/128/256 七档）与 `icon.png`（256×256 预览）：`#0a84ff → #5e5ce6`
  竖直渐变圆角方块 + 三根白色竖条，与标题栏 logo 一致；生成脚本用 Pillow，随手可改配色。
- `client-qt/assets/icon.rc`（`IDI_ICON1 ICON "icon.ico"`）进 `qt_add_executable` 的 `target_sources`，
  资源编进 exe（任务栏/资源管理器显示）；运行时 `main.cpp` 再 `app.setWindowIcon(QIcon(<exe>/assets/icon.ico))` 兜底。
- 校验：`[System.Drawing.Icon]::ExtractAssociatedIcon(exe)` 取到 32×32 自定义图标；`WM_GETICON` 大/小图标句柄均非 0。

### 顺带修掉
- 切到目录里不存在的频道 id 时，`NetSession::openChannel()` 先清空 `activeChannelName_` 再查表，避免标题残留上一个频道名。
- 频道高亮改为找不到 id 就取消高亮（`win.activeChannel = -1`），不再错误点亮旧行。

### 打包补充
- `test\client` 部署时新增 `Copy-Item client-qt\assets\icon.ico "$dst\assets\" -Force`（运行时图标回退用）。

## 第 10 版：语音栏并入左下 / 设置抽屉 / 窗口动画 / 只播加入音

四项都来自同一条反馈（换频道不该有「退出」音、语音条要挪到左下、服务器设置要走应用内右侧面板、窗口缩放与侧栏要有动画）。

### 1) 切换频道只播加入音
- `client-qt/qml/Main.qml` 的 `syncVoiceSound()` 里，频道 id 变化分支只 `switchSoundTimer.restart()`（170 ms 后播 `join`），
  不再先播 `leave`；真正离开语音（`inChannel` 翻转）仍播 `leave`。
- 验证日志（本地服务端 `127.0.0.1:24430`，`--channel 2 --switch-after 2600:4`）：
  `Joined channel 2` → `sound: .../join.wav` → `switch-after: openChannel(4)` → `Joined channel 4` → `sound: .../join.wav`（全程没有 `leave.wav`）。

### 2) 语音条移进左下侧栏
- 新建 `client-qt/qml/components/SidebarVoiceCard.qml`（高 78，两行）：
  第一行 `● 频道名 … 延迟`；第二行 麦克风 / 耳机 / 屏幕 / 红色挂断 四个 28 px 按钮 + 右侧 `Opus · 48 kHz`。
- `Main.qml`：删掉聊天区底部的浮动 `VoiceCard` 与它的 68 px 占位；侧栏改成
  `ChannelRow 列表 → SidebarVoiceCard（仅 inChannel 时）→ 用户卡`，并把 `chFlick.anchors.bottom` 绑到
  `sidebarVoice.visible ? sidebarVoice.top : userCard.top`，语音卡出现/消失时列表自动让位。
- 挂断按钮图标换成新加的 `phone-off`（`Icon.qml` 里手写路径 + 斜杠），比原来的 `logout` 箭头更直观。

### 3) 服务器设置改成应用内右侧抽屉
- `client-qt/qml/ServerAdminPage.qml`：遮罩 `#4d000000`（点击关闭）+ 抽屉
  `y: 52 / height: parent.height - 64 / width: Math.min(620, parent.width - 120)`，
  `x: opened ? parent.width - width - 12 : parent.width + 20`，`Behavior on x` 240 ms —— 从右侧滑入、标题栏保持可见。
- 左导航 184 宽（基础设置 / 身份组 / 管理日志 / 成员 / 封禁 / 删除服务器），顶部 `chevron-right` 关闭。
- 与「做在应用里」一致：不再占满整窗、不再是独立窗口，打开时仍能看到聊天区左边的频道与成员。

### 4) 窗口与侧栏动画
- `client-qt/src/windowcontrol.h|.cpp` 新增 `animatedToggleMaximize()` / `animatedMinimize()` 与
  `animateTo(target, opacity, durationMs, onDone)`：`QVariantAnimation` + `OutCubic`，逐帧 `setGeometry` + `setOpacity`。
  最大化/还原 220 ms，最小化 180 ms 同时淡出；`attach()` 里连 `QWindow::visibilityChanged`，
  从最小化恢复时按记录的窗口矩形做反向动画（`m_minimizedByUs` 守门，避免和系统动画叠加）。
- 标题栏三键与标题栏双击都改调这两个方法；成员栏加 `opacity` 与 `Translate { x: membersOn ? 0 : 18 }` 滑入滑出；
  设置抽屉用 `Behavior on x` 滑入。
- 验证（`--no-auto --anim-demo` 无人值守跑一遍，日志）：
  ```
  animatedToggleMaximize: from normal
  window anim done: 1920x1032 @ 0,0 opacity=1.00
  animatedToggleMaximize: from maximized
  window anim done: 1180x760 @ 370,136 opacity=1.00
  animatedMinimize
  window anim done: 472x304 @ 723,715 opacity=0.00
  window anim done: 1180x760 @ 370,136 opacity=1.00   # showNormal 触发的还原动画
  ```
- 坑：`--anim-demo` 最初被插进 `if (!parser.isSet("no-auto"))` 块里，用 `--no-auto` 验证时整块被跳过、
  一条日志都没有；现已移到该判断之外，动画验证与是否自动连接解耦。

### 顺带
- `Avatar.qml` 的 `seed` / `tint` 加兜底（`name` 未定型时 `seed` 可能为 NaN，之前会刷
  `TypeError: Cannot read property '0' of undefined`），索引非法时回落到第一组渐变。
- 联调脚本用到的 `--share` / `--share-auto` / `--admin [section]` / `--anim-demo` / `--switch-after` 都保留在 `main.cpp` 里，
  默认不改变正常启动行为。

---

## 第 11 版：服务器设置圆角 / 搜索侧栏 / 动画重做 / 文件气泡 / 共享参数

### 1. 服务器设置页：圆角 + 滑入

`client-qt/qml/ServerAdminPage.qml`：

- 抽屉卡片前面加一层投影矩形（`anchors.fill: card`、`anchors.margins: -6`、`radius: Theme.r4 + 6`、
  `color: Theme.shadowSoft`、`opacity` 跟随开关），圆角才看得出来。
- 卡片底色由 `Theme.bg1`（与窗口底色相同，圆角等于隐形）改为 `Theme.bg2`，左导航改成 `Theme.bg1`。
- 滑入改为驱动 `property real slide`（打开 0 / 关闭 1），`x` 由 `slide` 计算，`Behavior on slide` 用
  `Theme.animSlow` + `OutCubic`。**直接对 `x` 加 Behavior 在首次打开时不会触发**，所以必须绕一层 `slide`。

### 2. 聊天搜索：右侧抽屉

新增 `client-qt/qml/components/SearchPanel.qml`（520 宽、圆角、滑入动画同上）：

- 标题栏搜索框（原来是个输入框）换成 176 px 可点块 + `Ctrl+F` 提示；`Shortcut { sequence: "Ctrl+F" }` 同效。
- 结果来自 `net.messages`：按正文 / 作者 / `fileLabel` 匹配，命中片段用 `<font color="#0a84ff">` 高亮，
  过长时截命中点前 30 字、共 90 字。
- 筛选胶囊：全部 / 文本 / 文件；结果里若带附件，额外显示文件 chip。
- 联调参数：`--search`（启动即开）、`--search-query <text>`（预填关键词）。

### 3. 最小化 / 最大化动画：从 6 帧到 32 帧

实测数据（`--no-auto --anim-demo`，日志由 `client-qt/src/windowcontrol.cpp` 输出）：

| 实现 | 帧数 | 实际耗时 | 最大帧间隔 |
|------|------|----------|------------|
| 逐帧 `setGeometry`（旧） | 6 | 539 ms | 110 ms |
| 内容层 `scale`/`opacity`（新） | 32 | 203 ms | 12 ms |
| 最小化（新） | 25 | 138 ms | 7 ms |

根因：旧实现每帧改窗口几何，Qt Quick 要重建 D3D11 交换链、DWM 也要重算 Acrylic 合成，
`setGeometry` 本身只占 2 ms，真正的 90–110 ms 卡在合成/重排上，所以动画只有 5–6 帧。

新做法 `WindowControl::animateZoom()`：窗口几何**一次到位**，动画只改 `QQuickWindow::contentItem()`
的 `scale` + `opacity`（纯 GPU 变换，不触发 resize）。最大化从 `start.width/avail.width`（≈0.77）放大到 1，
还原从 1.30 收到 1，最小化缩到 0.55 并淡出后 `showMinimized()`；从任务栏还原走 0.66 → 1 的淡入。

顺带修掉：还原时 `showNormal()` 之后又 `setGeometry(target)`，多触发一次全场景重排（约 110 ms）；
现在只有几何确实不一致时才补设。

### 4. 文件消息独立气泡

- `client-qt/src/netsession.cpp::publishMessages()` 把正文里的 `[文件] name · size` 行剥出来，
  输出 `fileName` / `fileSize` / `fileLabel` 三个字段，正文只留聊天内容（`bodyHtml` 同步剥离）。
- `client-qt/qml/components/MessageRow.qml` 新增 `fileBubble`：58 px 高、圆角 `Theme.r2`、左边 34 px 图标块、
  文件名（中间省略）+ 副行 `大小 · 文件`；自己的消息用强调色淡底，对方用 `Theme.bg3`。
- 正文气泡与文件气泡分开，可以只有文件没有正文。

### 5. 删除输入框右侧回形针

左侧加号与它功能完全重复（都发 `attachRequested`），已删；输入框只留表情、分隔线、发送。

### 6. 屏幕共享：帧率 / 分辨率 / 码率 / 音频

- `client-qt/src/screencapture.h|.cpp` 新增 `setTargetSize(w, h, fps)`：采集后先按目标分辨率等比缩放，
  再压到预览宽度（1280）；`start()` 的帧率上限从 30 放开到 60（`setInterval(qMax(8, 1000 / fps))`）。
- `client-qt/qml/ScreenSharePage.qml`：帧率胶囊 30 / 60，分辨率胶囊 1080p / 720p / 480p（切换即重启采集），
  码率进度条 1.0–20.0 Mbps（拖动映射，步进 0.5），外加「共享音频」与「在频道内广播」两个开关。
- 统计行 5 列：已采集帧数 / 单帧耗时 / 采集分辨率 / 帧率 / 码率；实测 1920×1080 @ 30 fps 单帧 18 ms。

**限制（重要）**：服务端目前只有 `MSG_SCREEN_SHARE_START/STOP/STATE`（60/61/62），没有屏幕视频流通道，
所以这里是「本机采集 + 本机预览 + 一条文字广播」，码率与音频开关只随广播文案发给频道成员，
不做真实编码与传输。要做成真共享，需要先加视频流通道（或复用 `VideoRelay` 的 1:1 通道）。

> 目录拷贝的坑：`Copy-Item <src目录> <已存在的目标目录> -Recurse` 会在目标里再套一层同名目录
> （`qml\components\components`），QML 就报 `SearchPanel is not a type`。目录一律用
> `robocopy <src> <dst> /E`，文件才用 `Copy-Item -Force`。

### 7. 联调参数（新增）

| 参数 | 说明 |
|------|------|
| `--search` | 启动即打开搜索抽屉 |
| `--search-query <text>` | 预填搜索关键词 |
| `--share-auto` | 启动立即开始采集（1920×1080 / 30 fps） |
| `--admin <section>` | 打开服务器设置并定位到 general/roles/logs/members/bans/delete |

---

## 第 12 版：启动不再自动连、搜索可重复打开、设置入口收口

### 1. 启动不自动连接，改为手选历史服务器

- `client-qt/src/main.cpp`：自动连接从「默认开」改为「`--auto` 才连」；`--host/--port/--user`
  默认值保留（配合 `--auto` 或联调用），`--no-auto` 仍被接受但已是默认行为。
- `client-qt/src/netsession.h|.cpp`：新增本机服务器列表
  `Q_PROPERTY(QVariantList knownServers …)` + `connectSaved(host, port, user)` + `forgetSaved(host)`。
  `connectTo()` 成功后把 `port / user / seen` 写进 `QSettings("NEVO","client-qt")` 的 `servers/<host>/…`
  并 `reloadKnownServers()`；列表按 `seen` 倒序，行字段
  `{ host, port, user, name, label, detail }`（**不存密码**）。
- `client-qt/qml/Main.qml`：服务器栏（rail）的 `Repeater` 从字面量 `[{"label":"N"}]` 改为
  `win.serverList`（= `net.knownServers`），点击即 `net.connectSaved(...)`，`+` 仍是添加服务器；
  `Connections.onStateChanged` 里按 `net.hostName`（新增只读属性）把高亮对齐到匹配项。
- 自检入口 `--pick-server <n>`：调用 QML 的 `uiPickServer(n)`，等价于点第 n 个服务器（不依赖鼠标）。

验证（`--pick-server 0`，本机服务端 127.0.0.1:24430）：
`从服务器栏选择 127.0.0.1:24430` → `Connected … as 'qt-guest'` → `Joined channel 2`。
无 `--auto` 启动时保持未连接，历史服务器以按钮形式留在 rail 里（截图 `s4-remembered.png`）。

### 2. 搜索面板关闭后能第二次打开

**根因**：`client-qt/qml/components/SearchPanel.qml` 的 `open()` 里写了 `opened = true`、
`close()` 里写了 `opened = false`。`opened` 是 Main 传下来的绑定（`opened: win.showSearch`），
一旦被赋值绑定就永久断开，之后 `win.showSearch = true` 不再驱动面板。
`client-qt/qml/ServerAdminPage.qml` 的 `open()` 有同样问题（`root.opened = true`）。

**修法**：两个面板内部不再给 `opened` 赋值，只保留 `signal closed()`，状态一律由 Main 持有。
自检入口 `--search-cycle`：700 ms 开 → 700 ms 关 → 再开，截图里面板仍处于打开态即通过。

### 3. 服务器设置左侧圆角

`client-qt/qml/ServerAdminPage.qml` 的左侧导航原来是直角 `Rectangle`，压在 `card` 的
`radius: Theme.r4` 上，把左上 / 左下圆角盖成方的。现改为 `Item + Shape + ShapePath + PathSvg`，
路径 `M r 0 H w V h H r A r r 0 0 1 0 (h-r) V r A r r 0 0 1 r 0 Z`：
左侧两角跟随卡片圆角，右侧两角保持直角（与卡片右边界重合）。`card` 已有 `clip: true`，无需额外遮罩。
另有投影矩形（`margins: -6`、`radius: r4 + 6`、`Theme.shadowSoft`）让圆角在深色下也看得出来。

### 4. 应用设置入口收到服务器栏左下角

- 新增：`client-qt/qml/Main.qml` 的 rail 底部 `IconButton { icon: "settings"; anchors.bottom … }`。
- 删除两处重复入口：标题栏窗口按钮左侧的齿轮、左下用户卡右侧的齿轮 `Row`。
- 频道栏头部那个滑块图标是**服务器设置**（`ServerAdminPage`），与应用设置不是同一功能，保留。
- 用户卡现在只显示头像 / 名字 / 状态，不再放按钮。

### 5. 新增联调参数

| 参数 | 说明 |
|------|------|
| `--auto` | 启动后自动连 `--host`（默认不连） |
| `--pick-server <n>` | 自检：点选本机服务器列表第 n 项 |
| `--search-cycle` | 自检：搜索面板开→关→再开 |

### 6. 验证记录

| 场景 | 结果 |
|------|------|
| 无 `--auto` 启动 | `exit=0`，未连接，rail 显示历史服务器 + `+`，设置齿轮在 rail 左下 |
| `--pick-server 0` | `Connected … as 'qt-guest'` → `Joined channel 2` |
| `--search-cycle` | 第二次打开后截图里面板仍打开（修复前会停在关闭态） |
| `--admin members` | 左导航左上 / 左下已是圆角，右侧直角贴卡片右边 |
| `--settings` | 面板正常打开（外观 / 界面 / 音频 / 语言） |

## 第 13 版：头像/服务器图标上传、提醒与标记、频道设置、共享音源、本地删除、语音条圆角

### 1. 个人头像与服务器图标上传（`client-qt/qml/components/SettingsPanel.qml`）

设置面板最上方新增两段：**个人资料**（圆角 23 的头像 + 显示名 + 上传头像/移除）与**服务器**（圆角 13 的图标 + 服务器名 + 上传服务器图标/移除）。

- 文件选择走 `QtQuick.Dialogs` 的 `FileDialog`，过滤 `*.png *.jpg *.jpeg *.webp *.bmp`（服务器图标额外允许 `*.ico`）。
- 落到磁盘由 C++ 负责：`WindowControl::importImage(QUrl, slot)` 把图片复制到
  `%APPDATA%\NEVO\NEVO\images\<slot>.<ext>`，同一 slot 的旧扩展名先删掉，返回本机路径。
- 路径存 `QSettings("NEVO","client-qt")`：`profile/avatar`、`server-icon/<host>`（`host` 取 `net.hostName`，未连接时是 `default`）。
- 上传后 `imageVersion += 1` 触发 `?v=` 重新加载，避免 QML 图片缓存。

**坑（必看）**：`Image.source` 不认 `C:\Users\...\a.png` 这种反斜杠原生路径，必须转成 `file:///`。
新增 `WindowControl::localUrl(path)` 做这件事（同时兼容历史值里已经是 `file://` 的情况），
QML 侧一律写 `source: winCtl.localUrl(rawPath) + "?v=" + version`。第一版没转，头像位置显示成空白方块。

### 2. 提醒与标记按钮接通（`client-qt/qml/Main.qml` + 新面板 `components/PinPanel.qml`）

- 频道头 `bell`：点一下在 `all → mention → off` 之间循环，值存 `notify/<channelId>`；图标颜色跟着变（`off` 用 `text2`，`mention` 用 `text1`，`all` 用 accent），提示文案带当前级别。
- 频道头 `pin`：打开右侧「已标记」抽屉（460 宽、圆角、240 ms 滑入），列表来自 `marks/<channelId>`（JSON 数组，存在 QSettings），每条可点 × 取消。
- 标记入口在消息上：`MessageRow` 悬停时右上角出现图钉，点一下把 `{id, author, time, body}` 存进当前频道列表；`id` 由 `author|time|body.left(40)` 生成，换频道自动切换列表。
- 没有对应的服务端协议，所以提醒级别与标记都只在本机生效。

### 3. 频道设置页（新建 `client-qt/qml/ChannelSettingsPage.qml`）

右侧抽屉，模板照抄服务器设置页（同一套 `Shape + ShapePath + PathSvg` 左上/左下圆角导航），五项：

| 分区 | 行为 | 是否走服务端 |
|------|------|--------------|
| 频道信息 | 改名 `net.renameChannel(id, name)`；话题存 `channel-topic/<id>` | 改名走真实协议 `MSG_RENAME_CHANNEL=34`，话题只本机 |
| 权限 | 私密标记 `SwitchRow`，存 `channel-private/<id>` | 否（协议没有私密字段） |
| 语音质量 | 48 / 96 / 144 / 192 kHz 胶囊，存 `channel-quality/<id>` | 否（实际链路仍是 Opus 48 kHz） |
| 新建频道 | `net.createChannel(name)` | 是，`MSG_CREATE_CHANNEL=5` |
| 删除频道 | 二次确认后 `net.deleteChannel(id)` | 是，`MSG_DELETE_CHANNEL=6` |

C++ 侧新增：`ClientCore::sendCreateChannelRequest / sendRenameChannelRequest / sendDeleteChannelRequest`
（照抄 kick 的写法，未连接时走 `handleAdminActionResponse(false, "Not connected to server")`），
`NetSession::createChannel / renameChannel / deleteChannel` 三个 `Q_INVOKABLE` 包装并各写一条中文日志。

### 4. 共享音源选择（`client-qt/qml/ScreenSharePage.qml` + `src/screencapture.cpp`）

- 「共享音频」开关下方多一个下拉，内容是 `ScreenCapture::audioSources()`：
  首项固定「所有应用（系统混音）」，其后用 WASAPI 枚举当前有声音的会话
  （`IAudioSessionManager2` → `IAudioSessionControl2::GetProcessId` → `QueryFullProcessImageNameW`），
  输出 `进程名 (PID)`，去重。失败只返回首项并 `qWarning`。
- 广播文案会带上音源名字，例如 `[屏幕共享] 开始 · DP · 1920×1080 · 30 fps · 6.0 Mbps · 含音频（chrome (8124)）`。
- 仍然没有音频串流通道（协议只有 `MSG_SCREEN_SHARE_START/STOP/STATE`），这里只是"选给谁看"的记录。

### 5. 服务器本地删除（`client-qt/qml/ServerAdminPage.qml`）

删除按钮不再要求先连上：

```qml
if (root.hasNet && net.connected) net.forgetServer();
else { var host = ...; if (host.length > 0) net.forgetSaved(host); }
```

`forgetSaved(host)` 只清 `servers/<host>` 这一组 QSettings，立即从 rail 消失；已连接时仍走 `forgetServer()`（断开 + 清理内存状态）。

### 6. 语音条改成圆角卡片（`client-qt/qml/components/SidebarVoiceCard.qml`）

外层加 `Rectangle { anchors.margins: 8; radius: Theme.r3; border 1px Theme.line }`，底色深色用
`Qt.rgba(0.11,0.12,0.15,0.94)`、浅色 `#f2f2f7`，高度 78 → 92，内容整体内缩，和下方用户卡之间有 8 px 空隙。

### 7. 三个「编译通过但 QML 起不来」的坑

| 报错 | 真因 | 修法 |
|------|------|------|
| `Cannot assign to non-existent property "placeholderTextColor"` | `TextInput` 没有这个属性 | 删掉该行 |
| `Cannot assign to non-existent property "placeholderText"` | 本机这版 Qt 的 `TextInput` 也不认 | 占位文字改由上方标签承担 |
| `ShapePath is not a type` | 少了模块导入 | `ServerAdminPage.qml` / `ChannelSettingsPage.qml` 补 `import QtQuick.Shapes` |

### 8. 新增自检参数

| 参数 | 说明 |
|------|------|
| `--channel-settings` | 启动时打开频道设置页 |
| `--seed-demo` | 写入头像与服务器图标、预置一条离线标记（`marks/0`）与两条在线标记（`marks/2`）后启动，用于没有点击自动化时验证渲染 |

`--seed-demo` 会写真实 QSettings，截完图记得清理：
`Remove-Item HKCU:\Software\NEVO\client-qt\{profile,server-icon,marks,notify} -Recurse`（`servers` 要保留）。

### 9. 验证记录

| 场景 | 结果 |
|------|------|
| `--settings --seed-demo` | `exit=0`；日志 `image imported: ...user-avatar.png` / `...server-icon-default.png`；截图里头像与服务器图标都渲染成应用图标本体 |
| `--pins --seed-demo` | `exit=0`；抽屉显示「已标记 1 条 · 仅本机」与阿岚 08:57 的正文（离线桶 `marks/0`） |
| `--channel-settings --no-auto` | `exit=0`；左导航五项、频道信息表单、`MSG_RENAME_CHANNEL` 说明正常 |
| `--share --share-auto` | `exit=0`；控制条两行不再重叠，音源下拉出现「所有应用（系统混音）」，统计 128 帧 / 15 ms / 1920×1080 / 30 fps / 6.0 Mbps |
| QML 报错 | 四个 run 全部 0 命中（`Error/Cannot/ReferenceError/is not a type`） |

---

## 第 14 版：四项整改（服务器图标归位 / 频道设置入口 / 删掉提醒与标记 / 共享不再闪）

### 1. 服务器图标上传搬到「服务器设置」

系统设置里只剩「个人资料 → 上传头像」。服务器图标回到 `ServerAdminPage.qml` 基础设置页顶部：
76×76 圆角图标卡（无图时显示首字母）＋ `上传图标 / 更换图标`（`FileDialog`，png/jpg/jpeg/webp/bmp/ico）＋
`移除`（有图才出现）。落盘仍是 `importImage(url, "server-icon-" + host)` 复制到 AppData，
路径写 `QSettings` 的 `server-icon/<host>`，`Main.qml` 用 `iconVersion` 让侧栏 `ServerButton` 立刻换图。

### 2. 频道设置页打不开

两个真实原因叠在一起：

1. `win.showChannelSettings = true` 与 `channelSettings.open()` 是两行内联写在 `MouseArea` 里，
   而 `ChannelSettingsPage.open()` 内部又会写 `opened`，把 `opened: win.showChannelSettings` 的绑定写坏
   （与第 12 版搜索面板同一个坑）。现在统一走 `win.openChannelSettings()`，面板内部不再碰 `opened`。
2. 标题后面那个齿轮第一次插入时括号位置错了，整个 `IconButton` 被嵌进 `chevron-down` 的 `IconButton` 里，
   点击落在父按钮的 MouseArea 上，等于没有入口。

现在有三处入口，都调同一个函数：频道名（悬停变蓝）／标题后的 `chevron-down` 与齿轮／
侧栏频道行悬停时右侧的齿轮（`ChannelRow.settingsRequested`）。

自检 `--channel-open`（走和点击完全相同的 QML 路径，不依赖 OS 级点击）：

```
qml: uiOpenChannelSettings invoked
qml: openChannelSettings, channelId= 0
```

### 3. 删除 bell（提醒）与 pin（标记）

连带删掉：`Main.qml` 的两个按钮、`showPins/marksModel/notifyTick`、`loadMarks/saveMarks/markIdFor/
isMarked/toggleMark/removeMark/notifyLevel/cycleNotifyLevel` 八个函数、`PinPanel` 实例、
`MessageRow` 的 pin 按钮与 `marked` 属性、`components/PinPanel.qml` 文件、`--pins` 参数。
`--seed-demo` 也不再写 `marks/*`、`notify/*`。

### 4. 共享页屏闪 + 音源可选

- **屏闪**：预览 `Image.source` 原来写成 `image://screenshare/live?<frameCount>`，每帧都是一个新 URL，
  `QQuickImageProvider` 每帧重新解码 → 画面整块闪。改成 10 Hz 的 `previewTick` 驱动，
  采集仍是 30/60 fps，统计照常增长。
- **音源**：`ScreenCapture::audioSessions()` 现在
  1. 先 `CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)`（`RPC_E_CHANGED_MODE` 时忽略，成功才 `CoUninitialize`）；
  2. 会话状态从「只收 Active」放宽到「除 Expired 全收」，按进程名去重（多个 `steamwebhelper` 只留一条）；
  3. 会话少于 3 个时，再补 `EnumWindows` 枚举到的可见顶层窗口进程，过滤 `explorer / TextInputHost /
     ApplicationFrameHost / ShellExperienceHost / StartMenuExperienceHost / SearchHost / LockApp / dwm`
     这些外壳进程，同名只留一条。
- 实测 `--audio-sources`（本机）：`7` 项 —— `所有应用（系统混音）`、`MIXLINE`、`Weixin`、`oopz`、
  `LEDKeeper2`、`steamwebhelper`、`steam`。
- 页面侧由 `onOpened` 与 `Component.onCompleted` 两条路径加载（启动即打开时 `onOpened` 不触发），
  日志 `share audio sources (startup): 7 所有应用（系统混音） | MIXLINE (…) | …`。

### 5. 这一版踩的四个坑

| 现象 | 原因 | 修法 |
|------|------|------|
| `ScreenSharePage.qml:260: Property value set multiple times` | 预览 Image 已有一行 `asynchronous: true`，补丁又插了一行 `asynchronous: false` | 删掉重复行（保留 `true`） |
| `Unknown option 'channel-open'` / `'audio-sources'` | `addOption` 被插到 `parser.process(app)` **之后** | 注册必须全部在 `process()` 之前 |
| `ScreenSharePage.qml:100: Property value set multiple times`（`Component.onCompleted`） | 新加的 `Component.onCompleted` 块与旧的 `Component.onCompleted: refreshSources()` 并存 | 删旧行 |
| `onOpened not found`（脚本匹配失败） | 原文是 `onOpened: if (opened) {` 单行开头 | 按行定位改成块再替换 |

### 6. 新增自检参数

| 参数 | 说明 |
|------|------|
| `--channel-open` | 启动 900 ms 后调 `uiOpenChannelSettings()`，走与点击相同的 QML 路径 |
| `--audio-sources` | 打印 `capture.audioSources()` 的枚举结果后退出（不开窗口） |

### 7. 验证记录

| 场景 | 结果 |
|------|------|
| `--settings --no-auto` | 只剩「个人资料」头像段，服务器图标段已移除 |
| `--admin --no-auto` | 基础设置顶部出现服务器图标卡 + `上传图标`，左导航左上/左下圆角 |
| `--channel-open --no-auto` | 抽屉打开，标题 `频道设置`、五项导航、`MSG_RENAME_CHANNEL` 说明正常 |
| `--share --share-auto --no-auto` | 两行控制条不重叠；`share audio sources (startup): 7 …`；`126 帧 / 17 ms / 1920×1080 / 30 fps / 6.0 Mbps` |
| `--audio-sources` | 7 项，含 MIXLINE / Weixin / oopz / steam |
| QML 报错 | 四个 run 全部 0 命中（`Error/Cannot/ReferenceError/is not a type/multiple/Unknown`） |

## 第 15 版：右键频道菜单 / 管理员密码 / 采样率服务端生效 / Ctrl+V 粘贴图片

### 1. 右键频道菜单（替代进频道自动弹设置页）

- 上一版把齿轮挂在 `ChannelRow` 的悬停态上：双击的第一下让齿轮出现在光标下，第二下正好点中它，于是「进频道就弹设置页」。本版把齿轮整个删掉。
- `client-qt/qml/components/ChannelRow.qml`：新增 `signal contextMenuRequested(real localX, real localY)`；`MouseArea` 改 `acceptedButtons: Qt.LeftButton | Qt.RightButton`，`onPressed` 判右键发信号，`onClicked/onDoubleClicked` 只处理左键。
- 新增 `client-qt/qml/components/ChannelContextMenu.qml`：218 宽、`Theme.r3` 圆角、三项（创建子频道 / 频道设置 / 删除频道，文字左、图标右），删除项红色且非管理员置灰；全屏透明 `MouseArea` 点击关闭。
- `client-qt/qml/Main.qml` 负责把「频道行内的局部坐标」换成窗口坐标（`channelRow.mapToItem(null, lx, ly)`），再夹到窗口内显示。

### 2. 管理员密码激活（协议早就有，客户端一直没接）

- 线上协议：`MSG_ADMIN_AUTH_REQUEST = 20` / `MSG_ADMIN_AUTH_RESPONSE = 21`，`AdminAuthRequest { string password = 1; }`；服务端 `ClientSession::handleAdminAuth()` 用 libsodium 的 argon2 哈希校验，成功后把该用户 `group_id` 提到 `GROUP_ADMIN` 并广播。
- 客户端新增：`ClientCore::sendAdminAuthRequest(password)` + `onAdminAuthResult(ok, message)`；`NetSession` 暴露 `isAdmin` / `adminState` / `authenticateAdmin()` / `clearAdmin()`；`ServerAdminPage.qml` 新增「管理员」分组（密码框 + 激活 + 状态行）。
- 密码来源：控制口（TCP 24433，换行分隔 JSON）`{"command":"set_admin_password","params":{"password":"..."}}`。**密码只存在服务端内存里，重启服务端就要重设**；且只有「还没有生成过 auth_token」时才允许匿名设置。

### 3. 管理员权限收口

- 频道改名 / 新建 / 删除：`ChannelSettingsPage` 的按钮 `enabled` 绑 `canManage = hasNet && net.isAdmin`。
- 服务器图标上传：非管理员时上传按钮变淡并提示「只有管理员可以上传服务器图标」。
- 成员行的踢出 / 封禁 / 设管理员：非管理员时整行按钮隐藏（服务端本身也会拒绝，这里只是不让人白点）。

### 4. 采样率：管理员可调 + 服务端生效

协议与线格式都是 append-only 的加法：

| 位置 | 改动 |
|------|------|
| `proto/common.proto` | `ChannelInfo` 追加 `uint32 sample_rate = 6;` |
| `proto/control.proto` | 追加 `MSG_SET_CHANNEL_QUALITY_REQUEST = 72` / `_RESPONSE = 73`，以及 `SetChannelQualityRequest/Response` 与 oneof 字段 |
| `src/core/include/nevo/core/protocol/PacketTypes.h` | 手写枚举追加 `SetChannelQualityRequest = 72` / `SetChannelQualityResponse = 73` |
| `src/core/src/protocol/PacketCodec.cpp` | `encodeChannelInfo()` 末尾写 `sample_rate`；新增两个 decoder 与一个 encoder 注册 |
| `src/client/src/ClientWireCodec.cpp` | `readChannelInfo()` 末尾读可选 `sample_rate`（旧服务端不发时保持 0）；`encodeInner()` 补 `kAdminAuthRequest` / `kSetChannelQualityRequest` |
| `src/server/src/ServerCore.*` | `channel_quality_` map + `setChannelQuality/channelQuality`，广播频道列表时写进 `ChannelInfo` |
| `src/server/src/ClientSession.cpp` | `handleSetChannelQuality`：非管理员 → `ERROR_PERMISSION_DENIED`；不在 48/96/144/192 kHz → `ERROR_INVALID_REQUEST` |
| `client-qt/qml/ChannelSettingsPage.qml` | 采样率胶囊由 `net.setChannelQuality(...)` 发请求；高亮绑 `effectiveQualityKey`（优先服务端广播值，其次本机记录） |

实测：管理员激活后设 96 kHz，服务端日志 `Channel 2 sample rate -> 96000 Hz`，随后新客户端频道列表里就带回 96 kHz，界面高亮 96 kHz；非管理员设 48 kHz 被服务端拒绝（`Permission denied: admin required`）。

注意：这只改变「服务端记录的频道采样率」，实际音频链路仍是 Opus 48 kHz —— 真正的 96/144/192 kHz 采集与编码还没有做。

### 5. Ctrl+V 粘贴图片

- `WindowControl::clipboardHasImage()` / `pasteClipboardImage()`：把剪贴板图片存到 `%APPDATA%/NEVO/NEVO/images/paste-yyyyMMdd-HHmmss-zzz.png`，返回「文件名 · 大小」。
- `Composer.qml` 的 `TextInput` 拦 `Ctrl+V`：有图片就挂成附件 chip（发送时仍走 `[文件] 名称 · 大小` 的现有通道），没有图片就让输入框自己粘贴文本。

### 6. 联调参数

| 参数 | 作用 |
|------|------|
| `--admin-pass <pw>` | 启动 1.2 s 后自动提交管理员密码 |
| `--quality <khz>` | 启动 2.6 s 后把当前频道采样率设为该值 |
| `--channel-section <key>` | 频道设置页直接定位到 `info/access/quality/create/delete` |
| `--channel-menu` | 启动 1.2 s 后模拟右键打开频道菜单（截图用） |
| `--paste` | 启动 1.6 s 后模拟一次 Ctrl+V 粘贴剪贴板图片（截图用） |

### 7. 验证记录

| 场景 | 结果 |
|------|------|
| `--channel-menu --auto` | 菜单出现在频道行右侧，三项与参考图一致（删除项红色） |
| `--admin-pass <pw> --quality 96` | `AdminAuthResponse ok=1`；`SetChannelQuality response: 1` |
| `--channel-settings --channel-section quality` | 抽屉打开在「语音质量」，96 kHz 高亮（值来自服务端频道列表） |
| 非管理员 `--quality 48` | 服务端拒绝：`Permission denied: admin required` |
| `--paste`（剪贴板放位图） | 输入框上方出现 `paste-20261212-091635-484.png · 2.1 KB` |
| QML 报错 | 上述 run 全部 0 命中（`ReferenceError/TypeError/Cannot assign/is not a type`） |

### 8. 本版踩的坑

- `ControlMessageType` 是**手写枚举**（`PacketTypes.h`）而不是 protobuf 生成的，所以新消息号必须在那里也加一份，否则 `error C2838 / C2065`。
- 频道列表走的是自定义线格式（`PacketCodec::encodeChannelInfo` + `ClientWireCodec::readChannelInfo`），加字段必须两边一起加，否则客户端永远读到 0。
- QML 的 `id` 是**文件作用域**：`ChannelSettingsPage.qml` 里写 `win.channelData` 其实取不到 Main.qml 的 `win`，正确做法是让 Main 通过属性把 `channelRows` 传进来。
- `open()` 里算一次就固定下来的值不会跟着数据更新；凡是「服务端可能后到」的值都要写成绑定（本版的 `effectiveQualityKey`）。
- `--admin` 这类带值选项，裸写会把后面的参数吃掉；自检脚本里要么给值，要么显式用 `--channel-section` 这类独立选项。
