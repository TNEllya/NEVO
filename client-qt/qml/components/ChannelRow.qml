import QtQuick
import "../theme"

/// 频道列表行：文字频道 / 语音频道，含未读徽标与语音人数。
Item {
    id: root

    property string kind: "text"          // text | voice
    property string name: ""
    property bool active: false
    property int unread: 0
    property bool locked: false
    property int voiceUsers: 0
    property var voiceNames: []
    property bool muted: false

    signal clicked()
    signal doubleClicked()
    signal contextMenuRequested(real localX, real localY)

    implicitHeight: 30
    implicitWidth: parent ? parent.width : 200

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        radius: Theme.r2
        color: root.active ? Theme.selection
                            : (mouse.containsMouse ? Theme.hover : "transparent")
        Behavior on color { ColorAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
    }

    // 选中指示条：左侧 accent 胶囊，Apple 侧栏语义
    Rectangle {
        width: 3
        radius: 1.5
        color: Theme.accent
        x: 2
        y: Math.round((parent.height - height) / 2)
        height: root.active ? 16 : 0
        opacity: root.active ? 1.0 : 0.0
        Behavior on height { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }
        Behavior on opacity { NumberAnimation { duration: Theme.animFast } }
    }

    Icon {
        id: kindIcon
        anchors.left: parent.left
        anchors.leftMargin: 15
        y: Math.round((parent.height - height) / 2)
        name: root.kind === "voice" ? "speaker" : (root.locked ? "lock" : "hash")
        size: 15
        weight: root.active ? 1.9 : 1.7
        color: root.active ? Theme.accent : Theme.text1
        Behavior on color { ColorAnimation { duration: Theme.animFast } }
    }

    Text {
        anchors.left: kindIcon.right
        anchors.leftMargin: 8
        anchors.right: trailing.left
        anchors.rightMargin: 8
        y: Math.round((parent.height - height) / 2)
        text: root.name
        color: Theme.text0
        font.pixelSize: Theme.fsBody
        font.weight: (root.unread > 0 || root.active) ? Font.Medium : Font.Normal
        elide: Text.ElideRight
        Behavior on color { ColorAnimation { duration: Theme.animFast } }
    }

    Row {
        id: trailing
        anchors.right: parent.right
        anchors.rightMargin: 12
        y: Math.round((parent.height - height) / 2)
        spacing: 6

        // 语音频道在线人数
        Item {
            visible: root.kind === "voice" && root.voiceUsers > 0
            width: visible ? miniStack.width : 0
            height: 20

            Row {
                id: miniStack
                y: Math.round((parent.height - height) / 2)
                spacing: -6

                Repeater {
                    model: Math.min(root.voiceUsers, 3)
                    Avatar {
                        size: 20
                        visible: root.voiceNames && root.voiceNames.length > index
                                 && root.voiceNames[index] !== ""
                        name: root.voiceNames && root.voiceNames.length > index
                              ? root.voiceNames[index] : ""
                        ringColor: Theme.bg2
                    }
                }
            }
        }

        Rectangle {
            visible: root.unread > 0
            width: Math.max(17, badgeText.implicitWidth + 9)
            height: 17
            radius: 8.5
            color: Theme.accent

            Text {
                id: badgeText
                anchors.centerIn: parent
                text: root.unread > 99 ? "99+" : root.unread
                color: "#ffffff"
                font.pixelSize: Theme.fsTiny
                font.weight: Font.Medium
            }
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        onClicked: function (m) { if (m.button === Qt.LeftButton) root.clicked() }
        onDoubleClicked: function (m) { if (m.button === Qt.LeftButton) root.doubleClicked() }
        onPressed: function (m) {
            if (m.button === Qt.RightButton)
                root.contextMenuRequested(m.x, m.y);
        }
    }

}
