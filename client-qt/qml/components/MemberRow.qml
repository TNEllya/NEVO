import QtQuick
import "../theme"

/// 成员列表行：头像 + 状态点 + 昵称（角色着色）+ 副标题。
Item {
    id: root

    property string name: ""
    property string subtitle: ""
    property bool online: true
    property color nameColor: Theme.text0
    property bool speaking: false
    property bool muted: false
    property bool deafened: false

    implicitHeight: 38

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        radius: Theme.r2
        color: rowMouse.containsMouse ? Theme.hover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
    }

    Rectangle {
        visible: root.speaking
        width: 3
        height: 20
        radius: 2
        color: Theme.green
        anchors.left: parent.left
        anchors.leftMargin: 2
        y: Math.round((parent.height - height) / 2)
    }

    Avatar {
        id: av
        x: 14
        y: Math.round((parent.height - height) / 2)
        size: 28
        name: root.name
        showStatus: true
        statusColor: root.online ? Theme.green : Theme.text2
        ringColor: Theme.bg1
        opacity: root.online ? 1.0 : 0.55
    }

    Column {
        anchors.left: av.right
        anchors.leftMargin: 10
        anchors.right: parent.right
        anchors.rightMargin: 12
        y: Math.round((parent.height - height) / 2)
        spacing: 0

        Text {
            width: parent.width
            text: root.name
            color: root.online ? root.nameColor : Theme.text2
            font.pixelSize: Theme.fsBody
            font.weight: Font.Medium
            elide: Text.ElideRight
            opacity: root.online ? 1.0 : 0.75
        }

        Text {
            width: parent.width
            visible: root.subtitle.length > 0
            text: root.subtitle
            color: root.speaking ? Theme.green : Theme.text2
            font.pixelSize: Theme.fsSmall
            elide: Text.ElideRight
        }
    }

    // 闭麦 / 静音状态：两个标记分别显示，互不覆盖（成员栏一眼能看出状态）
    Row {
        anchors.right: parent.right
        anchors.rightMargin: 10
        y: Math.round((parent.height - height) / 2)
        spacing: 3
        visible: root.muted || root.deafened

        Icon { visible: root.muted; name: "mic-off"; size: 13; weight: 1.8; color: Theme.red }
        Icon { visible: root.deafened; name: "headphones-off"; size: 13; weight: 1.8; color: Theme.text1 }
    }

    MouseArea {
        id: rowMouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
    }
}
