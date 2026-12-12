import QtQuick
import "theme"
import "components"
import "i18n"

/// 屏幕共享页：本机屏幕采集的源选择 / 实时预览 / 采集参数与统计。
/// 采集由 C++ 的 ScreenCapture 完成，预览走 image://screenshare/live；
/// 频道内通过一条文字消息广播开始/结束（服务端暂无屏幕流通道）。
Item {
    id: root

    property bool opened: false
    property bool hasNet: typeof net !== "undefined" && typeof net.channels !== "undefined"

    property var sourceList: []
    property int sourceIndex: 0
    property int shareFps: 30
    property int shareWidth: 1920
    property int shareHeight: 1080
    /// 目标码率（kbps）：界面与广播用；服务端暂无视频流通道，采集端不做编码
    property int shareKbps: 6000
    property bool shareAudio: true
    property bool announce: true
    /// 共享音源（0 = 所有应用/系统混音）
    /// 预览刷新节拍：不要每帧都换 URL（每换一次都要重新解码 → 画面闪），
    /// 固定 10 Hz 更新，采集仍是 30/60 fps，统计数字照常增长。
    property int previewTick: 0

    Timer {
        interval: 100
        repeat: true
        running: capture.running && root.opened
        onTriggered: root.previewTick = capture.frameCount
    }

    property int audioSourceIndex: 0
    property var audioSourcesModel: []

    /// 统计行（依赖 capture 的属性，帧更新时自动重算）
    readonly property var stats: [
        { "k": I18n.t("frames"), "v": String(capture.frameCount) },
        { "k": I18n.t("frameCost"), "v": capture.lastMs + " ms" },
        { "k": I18n.t("resolution"), "v": capture.lastSize.length > 0 ? capture.lastSize : "—" },
        { "k": I18n.t("fpsLabel"), "v": shareFps + " fps" },
        { "k": I18n.t("bitrate"), "v": (shareKbps / 1000).toFixed(1) + " Mbps" }
    ]

    signal closed()

    anchors.fill: parent
    visible: opacity > 0.01
    opacity: opened ? 1 : 0
    z: 78
    Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }

    function refreshSources() {
        sourceList = capture.sources();
        if (sourceIndex >= sourceList.length)
            sourceIndex = 0;
    }

    function startShare() {
        capture.setPreviewWidth(1280);
        capture.setTargetSize(shareWidth, shareHeight, shareFps);
        if (!capture.start(sourceIndex, shareFps))
            return;
        if (announce && hasNet && net.connected) {
            const audio = shareAudio
                  ? (" · 含音频" + (root.audioSourceIndex > 0 && root.audioSourceIndex < root.audioSourcesModel.length
                                    ? "（" + root.audioSourcesModel[root.audioSourceIndex] + "）" : "（所有应用）"))
                  : " · 无音频";
            net.sendMessage("[屏幕共享] 开始 · " + capture.sourceName + " · " + shareWidth + "×" + shareHeight
                            + " · " + shareFps + " fps · " + (shareKbps / 1000).toFixed(1) + " Mbps" + audio);
        }
    }

    function stopShare() {
        const wasRunning = capture.running;
        capture.stop();
        if (wasRunning && announce && hasNet && net.connected)
            net.sendMessage("[屏幕共享] 已结束");
    }

    onOpened: {
        if (!opened)
            return;
        refreshSources();
        root.audioSourcesModel = capture.audioSources();
        console.log("share audio sources:", root.audioSourcesModel.length, root.audioSourcesModel.join(" | "));
    }

    // 启动即打开时 onOpened 不会触发（属性初值不产生变更信号），补一次
    Component.onCompleted: {
        refreshSources();
        if (opened) {
            root.audioSourcesModel = capture.audioSources();
            console.log("share audio sources (startup):", root.audioSourcesModel.length, root.audioSourcesModel.join(" | "));
        }
    }

    // 背板：整页不透明，盖住聊天区
    Rectangle {
        anchors.fill: parent
        color: Theme.bg1
    }

    // ---------------------------------------------------------------- 头部
    Item {
        id: header
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 60

        Row {
            anchors.left: parent.left
            anchors.leftMargin: 24
            y: Math.round((parent.height - height) / 2)
            spacing: 10

            Icon { name: "screen"; size: 18; weight: 1.7; color: Theme.accent; y: 3 }

            Text {
                text: I18n.t("share")
                color: Theme.text0
                font.pixelSize: Theme.fsH1
                font.weight: Font.DemiBold
            }

            Text {
                text: capture.running ? capture.sourceName : ""
                color: Theme.text2
                font.pixelSize: Theme.fsMeta
                y: 3
                elide: Text.ElideRight
                width: Math.min(implicitWidth, 380)
            }
        }

        IconButton {
            anchors.right: parent.right
            anchors.rightMargin: 20
            y: Math.round((parent.height - 28) / 2)
            buttonSize: 28
            iconSize: 13
            icon: "close"
            iconColor: Theme.text1
            onClicked: root.closed()
        }

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: Theme.lineSoft
        }
    }

    // ---------------------------------------------------------------- 主体
    Row {
        id: body
        anchors.top: header.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: bar.top
        anchors.margins: 20
        spacing: 16

        // 左：共享源
        Rectangle {
            id: sourcePanel
            width: 244
            height: body.height
            radius: Theme.r3
            color: Theme.bg2
            border.width: 1
            border.color: Theme.line

            Column {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 12
                spacing: 8

                Text {
                    text: I18n.t("shareSources")
                    color: Theme.text2
                    font.pixelSize: Theme.fsSmall
                    font.letterSpacing: 0.6
                }

                Repeater {
                    model: root.sourceList

                    Rectangle {
                        width: sourcePanel.width - 24
                        height: 46
                        radius: Theme.r2
                        color: index === root.sourceIndex ? Theme.accentDim
                                                          : (srcHover.containsMouse ? Theme.hover : "transparent")
                        border.width: 1
                        border.color: index === root.sourceIndex ? Theme.accent : "transparent"

                        Row {
                            anchors.left: parent.left
                            anchors.leftMargin: 10
                            anchors.right: parent.right
                            anchors.rightMargin: 8
                            y: Math.round((parent.height - height) / 2)
                            spacing: 8

                            Icon {
                                name: "screen"
                                size: 15
                                weight: 1.6
                                color: index === root.sourceIndex ? Theme.accent : Theme.text2
                                y: 2
                            }

                            Text {
                                width: parent.width - 32
                                text: modelData
                                color: index === root.sourceIndex ? Theme.text0 : Theme.text1
                                font.pixelSize: Theme.fsMeta
                                elide: Text.ElideRight
                                y: 2
                            }
                        }

                        MouseArea {
                            id: srcHover
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.sourceIndex = index
                        }
                    }
                }

                Text {
                    width: sourcePanel.width - 24
                    visible: root.sourceList.length === 0
                    text: I18n.t("noSignal")
                    color: Theme.text2
                    font.pixelSize: Theme.fsSmall
                    wrapMode: Text.WordWrap
                }
            }
        }

        // 右：预览
        Rectangle {
            id: previewPanel
            width: body.width - sourcePanel.width - 16
            height: body.height
            radius: Theme.r3
            color: Theme.bg2
            border.width: 1
            border.color: Theme.line
            clip: true

            Image {
                id: preview
                anchors.fill: parent
                anchors.margins: 1
                source: capture.running ? ("image://screenshare/live?" + root.previewTick) : ""
                cache: false
                asynchronous: true
                fillMode: Image.PreserveAspectFit
                smooth: true
            }

            Column {
                anchors.centerIn: parent
                visible: !capture.running
                spacing: 8

                Icon {
                    name: "screen"
                    size: 34
                    weight: 1.4
                    color: Theme.text2
                    x: Math.round((parent.width - width) / 2)
                }

                Text {
                    text: I18n.t("noSignal")
                    color: Theme.text2
                    font.pixelSize: Theme.fsMeta
                    x: Math.round((parent.width - width) / 2)
                }
            }
        }
    }

    // ---------------------------------------------------------------- 控制条
    Rectangle {
        id: bar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 176
        color: Theme.bg2

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 1
            color: Theme.lineSoft
        }

        Row {
            id: topRow
            anchors.left: parent.left
            anchors.leftMargin: 20
            anchors.top: parent.top
            anchors.topMargin: 14
            spacing: 10

            // 开始 / 停止
            Rectangle {
                id: startBtn
                width: 112
                height: 32
                radius: Theme.r2
                color: capture.running ? Theme.red
                                       : (startHover.containsMouse ? Qt.lighter(Theme.accent, 1.08) : Theme.accent)

                Text {
                    anchors.centerIn: parent
                    text: capture.running ? I18n.t("stopShare") : I18n.t("startShare")
                    color: "#ffffff"
                    font.pixelSize: Theme.fsSmall
                    font.weight: Theme.wSemibold
                    font.family: Theme.fontFamily
                }

                MouseArea {
                    id: startHover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: capture.running ? root.stopShare() : root.startShare()
                }
            }

            // 帧率：30 / 60（高频档位需要更小的抓取分辨率，见下方提示）
            Row {
                spacing: 4
                y: Math.round((startBtn.height - height) / 2)

                Repeater {
                    model: [30, 60]

                    Rectangle {
                        width: 46
                        height: 26
                        radius: Theme.r1
                        color: modelData === root.shareFps ? Theme.accentDim
                                                            : (fpsHover.containsMouse ? Theme.hover : "transparent")
                        border.width: 1
                        border.color: modelData === root.shareFps ? Theme.accent : Theme.line

                        Text {
                            anchors.centerIn: parent
                            text: modelData + " fps"
                            color: modelData === root.shareFps ? Theme.accent : Theme.text1
                            font.pixelSize: Theme.fsTiny
                            font.family: Theme.fontFamily
                        }

                        MouseArea {
                            id: fpsHover
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                root.shareFps = modelData
                                if (capture.running)
                                    capture.start(root.sourceIndex, modelData)
                            }
                        }
                    }
                }
            }

            Rectangle {
                width: 1
                height: 20
                y: Math.round((startBtn.height - height) / 2)
                color: Theme.line
            }

            // 分辨率
            Row {
                spacing: 4
                y: Math.round((startBtn.height - height) / 2)

                Repeater {
                    model: [
                        { label: "1080p", w: 1920, h: 1080 },
                        { label: "720p", w: 1280, h: 720 },
                        { label: "480p", w: 854, h: 480 }
                    ]

                    Rectangle {
                        width: 54
                        height: 26
                        radius: Theme.r1
                        color: modelData.w === root.shareWidth ? Theme.accentDim
                                                               : (resHover.containsMouse ? Theme.hover : "transparent")
                        border.width: 1
                        border.color: modelData.w === root.shareWidth ? Theme.accent : Theme.line

                        Text {
                            anchors.centerIn: parent
                            text: modelData.label
                            color: modelData.w === root.shareWidth ? Theme.accent : Theme.text1
                            font.pixelSize: Theme.fsTiny
                            font.family: Theme.fontFamily
                        }

                        MouseArea {
                            id: resHover
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                root.shareWidth = modelData.w
                                root.shareHeight = modelData.h
                                if (capture.running) {
                                    capture.stop()
                                    capture.start(root.sourceIndex, root.shareFps)
                                }
                            }
                        }
                    }
                }
            }
        }

        // 第二行：码率滑杆 + 共享音频 + 广播
        Row {
            anchors.left: parent.left
            anchors.leftMargin: 20
            anchors.top: topRow.bottom
            anchors.topMargin: 14
            spacing: 22

            Item {
                width: 300
                height: 34

                Text {
                    id: bitrateLabel
                    text: I18n.t("bitrate") + "  " + (root.shareKbps / 1000).toFixed(1) + " Mbps"
                    color: Theme.text1
                    font.pixelSize: Theme.fsSmall
                    font.family: Theme.fontFamily
                }

                // 进度条式码率调节
                Rectangle {
                    id: bitrateTrack
                    anchors.top: bitrateLabel.bottom
                    anchors.topMargin: 8
                    width: parent.width
                    height: 6
                    radius: 3
                    color: Theme.bg4

                    Rectangle {
                        width: Math.max(6, bitrateTrack.width * (root.shareKbps - 1000) / (20000 - 1000))
                        height: parent.height
                        radius: 3
                        color: Theme.accent
                    }

                    Rectangle {
                        id: bitrateKnob
                        width: 14
                        height: 14
                        radius: 7
                        color: "#ffffff"
                        border.width: 1
                        border.color: Theme.accent
                        x: Math.max(0, Math.min(bitrateTrack.width - width,
                                               bitrateTrack.width * (root.shareKbps - 1000) / (20000 - 1000) - width / 2))
                        y: Math.round((bitrateTrack.height - height) / 2)
                        scale: bitrateDrag.containsMouse ? 1.12 : 1.0
                        Behavior on scale { NumberAnimation { duration: Theme.animFast } }
                    }

                    MouseArea {
                        id: bitrateDrag
                        anchors.fill: parent
                        anchors.topMargin: -6
                        anchors.bottomMargin: -6
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: function (mouse) {
                            var ratio = Math.max(0, Math.min(1, mouse.x / bitrateTrack.width))
                            root.shareKbps = Math.round((1000 + ratio * (20000 - 1000)) / 500) * 500
                        }
                        onPositionChanged: function (mouse) {
                            if (!pressed) return
                            var ratio = Math.max(0, Math.min(1, mouse.x / bitrateTrack.width))
                            root.shareKbps = Math.round((1000 + ratio * (20000 - 1000)) / 500) * 500
                        }
                    }
                }
            }

            Column {
                width: 190
                spacing: 6

                SwitchRow {
                    width: parent.width
                    title: I18n.t("shareAudio")
                    subtitle: ""
                    checked: root.shareAudio
                    onToggled: function (on) { root.shareAudio = on }
                }

                Dropdown {
                    width: parent.width
                    visible: root.shareAudio
                    items: root.audioSourcesModel
                    index: root.audioSourceIndex
                    placeholder: root.audioSourcesModel.length > 0
                                 ? root.audioSourcesModel[Math.max(0, Math.min(root.audioSourceIndex, root.audioSourcesModel.length - 1))]
                                 : "所有应用（系统混音）"
                    onActivated: function (idx) {
                        root.audioSourceIndex = idx
                    }
                }
            }

            SwitchRow {
                width: 140
                title: I18n.t("broadcast")
                subtitle: ""
                checked: root.announce
                onToggled: function (on) { root.announce = on }
            }
        }

        // 统计
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 22
            anchors.top: parent.top
            anchors.topMargin: 16
            spacing: 18

            Repeater {
                model: root.stats

                Column {
                    spacing: 2

                    Text {
                        text: modelData.k
                        color: Theme.text2
                        font.pixelSize: Theme.fsTiny
                        font.family: Theme.fontFamily
                    }

                    Text {
                        text: modelData.v
                        color: Theme.text0
                        font.pixelSize: Theme.fsMeta
                        font.weight: Theme.wMedium
                        font.family: Theme.fontFamily
                    }
                }
            }
        }
    }

}
