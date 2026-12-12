pragma Singleton

import QtQuick

/// NEVO Qt 客户端 — 设计令牌。
/// 配色取 macOS 系统色：深色为 Dark 变体，`--light` 切到浅色。
/// 排版取 Apple HIG：SF Pro Text 负责拉丁与数字，PingFang SC 负责中文。
QtObject {
    property bool light: {
        var a = Qt.application.arguments
        for (var i = 0; i < a.length; ++i)
            if (a[i] === "--light")
                return true
        return false
    }

    // ---- 表面
    readonly property color bg0: light ? "#ececee" : "#1a1a1c"   // 服务器轨道 / 标题栏
    readonly property color bg1: light ? "#ffffff" : "#1c1c1e"   // 主内容区
    readonly property color bg2: light ? "#f5f5f7" : "#232325"   // 侧栏
    readonly property color bg3: light ? "#f2f2f7" : "#2c2c2e"   // 输入框 / 卡片
    readonly property color bg4: light ? "#e5e5ea" : "#3a3a3c"   // 选中 / 按下
    readonly property color hover: light ? "#0a000000" : "#0fffffff"
    readonly property color selected: light ? "#14000000" : "#1affffff"
    // 侧栏/列表选中：Apple 用强调色淡底而不是灰底
    readonly property color selection: light ? "#24007aff" : "#3a0a84ff"
    readonly property color line: light ? "#1f000000" : "#16ffffff"
    /// 系统毛玻璃（Windows 11 Acrylic）。C++ 侧在 main.cpp 里探测并注入 appGlassAvailable；
/// 设置面板可随时关闭，关闭后各表面回退为不透明纯色。
property bool glass: typeof appGlassAvailable === "undefined" ? false : appGlassAvailable

/// 侧栏 / 标题栏 / 服务器轨道的材质色：玻璃态半透明，透出 DWM 模糊背景
readonly property color sidebarColor: glass ? Qt.rgba(bg2.r, bg2.g, bg2.b, 0.76) : bg2
readonly property color railColor: glass ? Qt.rgba(bg0.r, bg0.g, bg0.b, 0.62) : bg0
readonly property color titleBarColor: glass ? Qt.rgba(bg0.r, bg0.g, bg0.b, 0.55) : bg0

readonly property color lineSoft: light ? "#12000000" : "#0dffffff"

    // ---- 文字（label / secondaryLabel / tertiaryLabel）
    readonly property color text0: light ? "#1d1d1f" : "#ffffff"
    readonly property color text1: light ? "#993c3c43" : "#99ffffff"
    readonly property color text2: light ? "#4d3c3c43" : "#4dffffff"

    // ---- 系统色
    readonly property color accent: light ? "#007aff" : "#0a84ff"
    readonly property color accentDim: light ? "#1f007aff" : "#1f0a84ff"
    readonly property color green: light ? "#34c759" : "#32d74b"
    readonly property color yellow: light ? "#ffcc00" : "#ffd60a"
    readonly property color orange: light ? "#ff9500" : "#ff9f0a"
    readonly property color red: light ? "#ff3b30" : "#ff453a"
    readonly property color purple: light ? "#af52de" : "#bf5af2"
    readonly property color teal: light ? "#30b0c7" : "#64d2ff"
    readonly property color roleAdmin: light ? "#5856d6" : "#5e5ce6"

    // ---- 圆角：控件 8 / 按钮 10 / 卡片与行 12 / 浮层 16
    readonly property int r1: 8
    readonly property int r2: 10
    readonly property int r3: 12
    readonly property int r4: 16
    readonly property int rPill: 999

    // ---- 光影：顶部高光 / 卡片投影 / 强调色光晕
    readonly property color glassLine: light ? "#66ffffff" : "#14ffffff"
    readonly property color shadow: light ? "#14000000" : "#3d000000"
    readonly property color shadowSoft: light ? "#0a000000" : "#1f000000"
    readonly property color glow: light ? "#33007aff" : "#400a84ff"

    // ---- 字体（Apple 官方字体 + 系统回退）
    readonly property var fontFamilies: ["SF Pro Text", "PingFang SC", "Microsoft YaHei UI", "Segoe UI"]
    readonly property string fontFamily: "SF Pro Text"
    readonly property int wRegular: 500
    readonly property int wMedium: 600
    readonly property int wSemibold: 700

    // ---- 字号（HIG：body 13 / subheadline 11 / caption 10 / title 15·17）
    readonly property int fsTiny: 10
    readonly property int fsSmall: 11
    readonly property int fsMeta: 12
    readonly property int fsBody: 13
    readonly property int fsH1: 15
    readonly property int fsTitle: 17

    // ---- 字距（SF 在小字号上略收紧，大字号更明显）
    readonly property real trackTight: -0.3
    readonly property real trackBody: -0.1
    readonly property real trackNone: 0
    readonly property real bodyLine: 1.45

    // ---- 动效（分层）
    // animFast/anim/animSlow 只用于「一次性过渡」：悬停、按下、展开、淡入。
    // 这类动画只在状态变化时跑，跑完即停，不影响空闲重绘（实测空闲 CPU 仍是 0%）。
    readonly property int animFast: 120
    readonly property int anim: 165
    readonly property int animSlow: 240

    // motion 只管「装饰性循环动画」：呼吸点、律动条、光晕呼吸。
    // 默认关闭，空闲时窗口不需要任何重绘（CPU ≈ 0%）；--anim 打开。
    property bool motion: {
        var a = Qt.application.arguments
        for (var i = 0; i < a.length; ++i)
            if (a[i] === "--anim")
                return true
        return false
    }
}
