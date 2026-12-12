import QtQuick
import "../theme"
import "../i18n"

/// 语音状态卡片：连接状态、实时参数、麦克风/耳机/共享屏幕/挂断。
Rectangle {
    id: root

    property string channelName: "语音大厅"
    property bool connected: true
    /// 本地麦克风实时峰值（0.0–1.0），由 NetSession.inputLevel 驱动
    property real level: 0
    /// VAD 判定的“我正在说话”
    property bool speaking: false
    /// 真实往返延迟（-1 表示未知）
    property int latencyMs: -1
    /// 麦克风是否静音
    property bool muted: false
    /// 是否闭麦（停止收听）
    property bool deafened: false

    /// 用户点了红色挂断键：离开当前语音频道
    signal hangupRequested()
    /// 请求打开屏幕共享页（按钮由 Main.qml 接）
    signal shareRequested()
    /// 切换麦克风静音
    signal muteToggled()
    /// 切换闭麦
    signal deafenToggled()

    implicitHeight: 52
    radius: Theme.r4
    color: Theme.bg3
    border.width: 1
    border.color: Theme.line

    // 顶部高光：浮层玻璃质感
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 1
        height: 1
        color: Theme.glassLine
    }

    // 左侧呼吸点
    Item {
        id: dotWrap
        anchors.left: parent.left
        anchors.leftMargin: 14
        y: Math.round((parent.height - height) / 2)
        width: 12
        height: 12

        Rectangle {
            id: halo
            anchors.centerIn: parent
            width: 12
            height: 12
            radius: 6
            color: Theme.green
            opacity: 0.25
            SequentialAnimation on scale {
                running: root.connected && (root.speaking || Theme.motion)
                loops: Animation.Infinite
                NumberAnimation { from: 1.0; to: 2.1; duration: 1400; easing.type: Easing.OutQuad }
                NumberAnimation { from: 2.1; to: 1.0; duration: 0 }
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: 8
            height: 8
            radius: 4
            color: root.connected ? (root.speaking ? Theme.green : Theme.text1) : Theme.text2
        }
    }

    Column {
        anchors.left: dotWrap.right
        anchors.leftMargin: 12
        y: Math.round((parent.height - height) / 2)
        spacing: 2

        Row {
            spacing: 7

            Text {
                text: root.channelName
                color: Theme.text0
                font.pixelSize: Theme.fsBody
                font.weight: Font.Medium
            }

            // 音量律动条（通话中的视觉反馈）
            Row {
                spacing: 2
                y: Math.round((parent.height - height) / 2)
                visible: root.connected

                Repeater {
                    model: 5

                    // 五根条的权重：中间高、两侧低，形成对称包络
                    Rectangle {
                        id: bar
                        width: 2
                        radius: 1
                        color: root.speaking ? Theme.green : Theme.text2
                        // 基础 3px；电平放大 12px；权重 0.55/0.8/1.0/0.8/0.55
                        readonly property real weight: [0.55, 0.8, 1.0, 0.8, 0.55][index]
                        readonly property real target: 3 + Math.min(1.0, Math.max(0.0, root.level)) * 12 * weight
                        height: Math.round(target)
                        y: Math.round((parent.height - height) / 2)

                        Behavior on height {
                            enabled: Theme.motion
                            NumberAnimation { duration: 90; easing.type: Easing.OutQuad }
                        }
                    }
                }
            }
        }

        Text {
            text: {
                if (!root.connected) return "未连接"
                if (root.latencyMs > 1) return "已连接 · " + root.latencyMs + " ms"
            if (root.latencyMs >= 0) return "已连接 · <1 ms"
                return "已连接"
            }
            color: Theme.text2
            font.pixelSize: Theme.fsSmall
        }
    }

    Text {
        id: codec
        anchors.right: actions.left
        anchors.rightMargin: 18
        y: Math.round((parent.height - height) / 2)
        // 卡片变窄时先让参数文字退场，避免和按钮挤在一起
        visible: root.width >= 400
        text: "Opus · 48 kHz · 32 kbps"
        color: Theme.text2
        font.pixelSize: Theme.fsSmall
    }

    Row {
        id: actions
        anchors.right: parent.right
        anchors.rightMargin: 8
        y: Math.round((parent.height - height) / 2)
        spacing: 2

        IconButton {
            icon: root.muted ? "mic-off" : "mic"
            iconSize: 16
            buttonSize: 30
            iconColor: root.muted ? Theme.red : Theme.text1
            tip: root.muted ? "取消静音" : "麦克风静音"
            onClicked: root.muteToggled()
        }
        IconButton {
            icon: root.deafened ? "headphones-off" : "headphones"
            iconSize: 16
            buttonSize: 30
            iconColor: root.deafened ? Theme.red : Theme.text1
            tip: root.deafened ? "恢复收听" : "闭麦（停止收听）"
            onClicked: root.deafenToggled()
        }
        IconButton { icon: "screen"; iconSize: 17; buttonSize: 30; tip: I18n.t("shareTip"); onClicked: root.shareRequested() }

        Rectangle {
            width: 30
            height: 30
            radius: Theme.r2
            color: hangup.containsMouse ? Qt.darker(Theme.red, 1.12) : Theme.red
            y: Math.round((parent.height - height) / 2)

            Icon {
                anchors.centerIn: parent
                name: "phone-off"
                size: 17
                color: "#ffffff"
            }

            MouseArea {
                id: hangup
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.hangupRequested()
            }
        }
    }
}
