import QtQuick
import "../theme"

/// 轻量下拉：不依赖 QtQuick.Controls。
/// 展开时列表在控件内部向下撑开（高度参与布局），避免浮层被父级 clip 裁掉。
Item {
    id: root

    property var items: []
    property int index: -1
    property string placeholder: "系统默认"
    property bool expanded: false

    signal activated(int idx)

    implicitHeight: header.height + (expanded ? listBody.height + 6 : 0)
    Behavior on implicitHeight { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }

    Rectangle {
        id: header
        width: parent.width
        height: 32
        radius: Theme.r2
        color: Theme.bg3
        border.width: 1
        border.color: (hover.containsMouse || root.expanded) ? Theme.accent : Theme.line
        Behavior on border.color { ColorAnimation { duration: Theme.animFast } }

        Text {
            anchors.left: parent.left
            anchors.leftMargin: 10
            anchors.right: caret.left
            anchors.rightMargin: 6
            y: Math.round((parent.height - height) / 2)
            text: (root.index >= 0 && root.index < root.items.length)
                  ? root.items[root.index]
                  : root.placeholder
            color: (root.index >= 0 && root.index < root.items.length) ? Theme.text0 : Theme.text2
            font.pixelSize: Theme.fsMeta
            elide: Text.ElideRight
        }

        Icon {
            id: caret
            name: "chevron-down"
            size: 12
            weight: 1.6
            color: Theme.text2
            anchors.right: parent.right
            anchors.rightMargin: 9
            y: Math.round((parent.height - height) / 2)
            rotation: root.expanded ? 180 : 0
            Behavior on rotation { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
        }

        MouseArea {
            id: hover
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: root.expanded = !root.expanded
        }
    }

    Column {
        id: listBody
        width: parent.width
        y: header.height + 4
        spacing: 2
        visible: root.expanded

        Repeater {
            model: root.items

            Rectangle {
                width: listBody.width
                height: 28
                radius: Theme.r1
                color: index === root.index ? Theme.accentDim
                                            : (rowHover.containsMouse ? Theme.hover : "transparent")

                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 10
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    y: Math.round((parent.height - height) / 2)
                    text: modelData
                    color: index === root.index ? Theme.accent : Theme.text1
                    font.pixelSize: Theme.fsMeta
                    elide: Text.ElideRight
                }

                MouseArea {
                    id: rowHover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        root.index = index;
                        root.expanded = false;
                        root.activated(index);
                    }
                }
            }
        }
    }
}
