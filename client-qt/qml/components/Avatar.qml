import QtQuick
import "../theme"

/// 首字母渐变头像 + 可选在线状态点。
Item {
    id: root

    property string name: ""
    property int size: 36
    property bool showStatus: false
    property color statusColor: Theme.green
    property color ringColor: Theme.bg1
    /// 正在说话：外圈亮一圈绿色描边（与成员列表的左侧绿条呼应）
    property bool speaking: false

    implicitWidth: size
    implicitHeight: size

    readonly property var palette: [
        ["#0a84ff", "#5e5ce6"],
        ["#32d74b", "#30b0c7"],
        ["#ff9f0a", "#ff453a"],
        ["#bf5af2", "#5e5ce6"],
        ["#64d2ff", "#0a84ff"],
        ["#ffd60a", "#ff9f0a"],
        ["#ff375f", "#bf5af2"],
        ["#30d158", "#32d74b"]
    ]

    readonly property int seed: {
        var n = (name === undefined || name === null) ? "" : String(name)
        var h = 0
        for (var i = 0; i < n.length; ++i)
            h = (h * 31 + n.charCodeAt(i)) >>> 0
        return h
    }
    // seed 可能是 NaN（name 未定型时先求值）：索引兜底回第一组，避免 tint 变 undefined
    readonly property var tint: {
        var idx = Math.abs(seed % palette.length)
        if (!(idx >= 0 && idx < palette.length))
            idx = 0
        return palette[idx]
    }
    readonly property string initials: {
        if (!name.length)
            return "?"
        var latin = /[A-Za-z]/.test(name)
        return name.substring(0, latin ? Math.min(2, name.length) : 1).toUpperCase()
    }

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        gradient: Gradient {
            GradientStop { position: 0.0; color: root.tint[0] }
            GradientStop { position: 1.0; color: root.tint[1] }
        }

        // 顶部内高光：让纯色圆看起来像有光照的球面
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 1
            height: parent.height * 0.46
            radius: parent.radius
            color: "#1affffff"
        }

        Text {
            anchors.centerIn: parent
            text: root.initials
            color: "#ffffff"
            font.pixelSize: Math.round(root.size * 0.38)
            font.weight: Font.Medium
            font.letterSpacing: 0.2
        }
    }

    // 发言柔光：绿色外扩一圈，比硬描边更 Apple
    Rectangle {
        anchors.fill: parent
        anchors.margins: -5
        radius: width / 2
        color: Theme.green
        visible: root.speaking
        opacity: 0.20
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: -3
        radius: width / 2
        color: "transparent"
        border.width: 2
        border.color: Theme.green
        visible: root.speaking
        opacity: 0.95
    }

    Rectangle {
        visible: root.showStatus
        width: Math.max(9, Math.round(root.size * 0.28))
        height: width
        radius: width / 2
        color: root.statusColor
        border.width: 2
        border.color: root.ringColor
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: -1
        anchors.bottomMargin: -1
    }
}
