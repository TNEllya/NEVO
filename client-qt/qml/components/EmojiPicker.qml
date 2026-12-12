import QtQuick
import "../theme"
import "../i18n"

/// 表情选择面板（浮层，由 Main.qml 定位在输入框上方）。
Item {
    id: root

    property bool opened: false
    property var emojis: [
        "😀", "😄", "😁", "🙂", "😉", "😍", "🤩", "😎",
        "🤔", "😅", "😂", "🥲", "😴", "😮", "🙃", "😭",
        "👍", "👎", "👏", "🙏", "💪", "🤝", "✌️", "👌",
        "❤️", "🔥", "✨", "🎉", "🎧", "🎤", "📎", "🖥️",
        "✅", "❌", "⚠️", "🚀", "🐛", "📌", "🔒", "⏱️"
    ]

    signal picked(string emoji)
    signal closed()

    width: 8 * 32 + 16
    height: Math.ceil(emojis.length / 8) * 32 + 50
    visible: opacity > 0.01
    opacity: opened ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.animFast } }

    Rectangle {
        anchors.fill: parent
        radius: Theme.r3
        color: Theme.bg2
        border.width: 1
        border.color: Theme.line

        Rectangle {
            anchors.fill: parent
            anchors.topMargin: 8
            radius: parent.radius
            color: Theme.light ? Theme.shadowSoft : "#4d000000"
            z: -1
        }

        Text {
            id: caption
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.top: parent.top
            anchors.topMargin: 13
            text: I18n.t("emoji")
            color: Theme.text2
            font.pixelSize: Theme.fsSmall
        }

        Grid {
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.top: caption.bottom
            anchors.topMargin: 6
            columns: 8
            spacing: 0

            Repeater {
                model: root.emojis

                Item {
                    width: 32
                    height: 32

                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: 2
                        radius: Theme.r1
                        color: cell.containsMouse ? Theme.hover : "transparent"
                    }

                    Text {
                        anchors.centerIn: parent
                        text: modelData
                        font.pixelSize: 17
                    }

                    MouseArea {
                        id: cell
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.picked(modelData);
                            root.closed();
                        }
                    }
                }
            }
        }
    }
}
