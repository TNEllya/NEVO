import QtQuick
import "../theme"

/// 侧栏底部的语音条：贴在频道栏左下角、用户卡正上方。
/// 与原来那张横跨聊天区的浮动卡功能一致（状态、延迟、麦克风、闭麦、共享、挂断），
/// 只是把布局压成两行，宽度跟随侧栏（244 左右）。
Item {
    id: root

    property string channelName: ""
    property bool connected: true
    /// 本地麦克风峰值 0..1
    property real level: 0
    /// VAD 判定的「我正在说话」
    property bool speaking: false
    /// 往返延迟，-1 未知
    property int latencyMs: -1
    property bool muted: false
    property bool deafened: false

    signal muteToggled()
    signal deafenToggled()
    signal shareRequested()
    signal hangupRequested()

    implicitHeight: 92

    // 圆角卡：与下方 personal 区（userCard）在视觉上分开
    Rectangle {
        anchors.fill: parent
        anchors.margins: 8
        radius: Theme.r3
        color: Theme.light ? "#f2f2f7" : Qt.rgba(0.11, 0.12, 0.15, 0.94)
        border.color: Theme.line
        border.width: 1

        // 顶部一层极淡的高光，让卡片有厚度
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 1
            height: 1
            color: Theme.glassLine
            opacity: 0.5
        }
    }

    // ---------------------------------------------------- 第一行：状态点 + 频道名 + 延迟
    Item {
        id: headRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 20
        anchors.rightMargin: 20
        anchors.top: parent.top
        anchors.topMargin: 19
        height: 16

        Rectangle {
            id: dot
            width: 8
            height: 8
            radius: 4
            y: Math.round((parent.height - height) / 2)
            color: !root.connected ? Theme.text2 : (root.speaking ? Theme.green : Theme.text1)
        }

        // 说话时的柔光（只跟着电平缩放，不做无限动画）
        Rectangle {
            anchors.centerIn: dot
            width: 8
            height: 8
            radius: 4
            color: Theme.green
            opacity: root.speaking ? 0.22 : 0
            scale: 1 + Math.min(1, root.level) * 1.3
            Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutQuad } }
            Behavior on opacity { NumberAnimation { duration: Theme.animFast } }
        }

        Text {
            anchors.left: dot.right
            anchors.leftMargin: 8
            anchors.right: latency.left
            anchors.rightMargin: 6
            y: Math.round((parent.height - height) / 2)
            text: root.channelName
            elide: Text.ElideRight
            color: Theme.text0
            font.pixelSize: Theme.fsMeta
            font.weight: Font.Medium
        }

        Text {
            id: latency
            anchors.right: parent.right
            y: Math.round((parent.height - height) / 2)
            text: !root.connected ? "" : (root.latencyMs > 1 ? root.latencyMs + " ms" : "<1 ms")
            color: Theme.text2
            font.pixelSize: Theme.fsTiny
        }
    }

    // ---------------------------------------------------- 第二行：按钮 + 码率
    Row {
        id: actions
        anchors.left: parent.left
        anchors.leftMargin: 14
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 15
        spacing: 2

        IconButton {
            icon: root.muted ? "mic-off" : "mic"
            iconSize: 15
            buttonSize: 28
            iconColor: root.muted ? Theme.red : Theme.text1
            tip: root.muted ? "取消静音" : "麦克风静音"
            onClicked: root.muteToggled()
        }

        IconButton {
            icon: root.deafened ? "headphones-off" : "headphones"
            iconSize: 15
            buttonSize: 28
            iconColor: root.deafened ? Theme.red : Theme.text1
            tip: root.deafened ? "恢复收听" : "闭麦（停止收听）"
            onClicked: root.deafenToggled()
        }

        IconButton {
            icon: "screen"
            iconSize: 16
            buttonSize: 28
            tip: "屏幕共享"
            onClicked: root.shareRequested()
        }

        Rectangle {
            width: 28
            height: 28
            radius: Theme.r2
            y: Math.round((parent.height - height) / 2)
            color: hangup.containsMouse ? Qt.darker(Theme.red, 1.12) : Theme.red

            Icon {
                anchors.centerIn: parent
                name: "phone-off"
                size: 16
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

    Text {
        anchors.left: actions.right
        anchors.leftMargin: 10
        anchors.right: parent.right
        anchors.rightMargin: 20
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 22
        text: "Opus · 48 kHz"
        elide: Text.ElideRight
        color: Theme.text2
        font.pixelSize: Theme.fsTiny
    }
}
