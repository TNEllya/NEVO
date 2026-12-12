import QtQuick
import "../theme"

/// 设置行开关：左侧标题/说明，右侧 iOS 风格开关（轨道 + 滑块），整行可点。
Item {
    id: root

    property string title: ""
    property string subtitle: ""
    property bool checked: false

    signal toggled(bool on)

    implicitHeight: Math.max(42, col.height + 18)
    height: implicitHeight

    Column {
        id: col
        anchors.left: parent.left
        anchors.right: sw.left
        anchors.rightMargin: 12
        y: Math.round((parent.height - height) / 2)
        spacing: 2

        Text {
            text: root.title
            color: Theme.text0
            font.pixelSize: Theme.fsBody
            font.letterSpacing: Theme.trackBody
        }

        Text {
            text: root.subtitle
            visible: root.subtitle.length > 0
            color: Theme.text2
            font.pixelSize: Theme.fsSmall
            width: parent.width
            wrapMode: Text.WordWrap
            lineHeight: 1.15
        }
    }

    // 轨道
    Rectangle {
        id: sw
        width: 38
        height: 23
        radius: 11.5
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        color: root.checked ? Theme.green : (Theme.light ? "#d1d1d6" : "#3a3a3c")
        Behavior on color { ColorAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }

        // 滑块
        Rectangle {
            width: 19
            height: 19
            radius: 9.5
            y: 2
            x: root.checked ? parent.width - width - 2 : 2
            color: "#ffffff"
            // 极轻投影，避免白块贴在彩色轨道上发飘
            Behavior on x { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
        }
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        enabled: root.enabled
        cursorShape: Qt.PointingHandCursor
        onClicked: root.toggled(!root.checked)
    }

    opacity: enabled ? 1.0 : 0.45
}
