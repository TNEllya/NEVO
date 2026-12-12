import QtQuick
import "../theme"

/// 频道右键菜单：只保留三个动作（创建子频道 / 频道设置 / 删除频道）。
/// 位置按触发点自适应，点外面任意处关闭。
Item {
    id: root

    property bool opened: false
    property real anchorX: 0
    property real anchorY: 0
    property string channelName: ""
    property bool canDelete: false

    signal createRequested()
    signal settingsRequested()
    signal deleteRequested()
    signal closed()

    anchors.fill: parent
    visible: opacity > 0.001
    opacity: opened ? 1 : 0
    z: 90
    Behavior on opacity { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }

    MouseArea {
        anchors.fill: parent
        onClicked: root.closed()
        onWheel: function (wheel) { wheel.accepted = false }
    }

    Rectangle {
        id: panel
        width: 218
        height: column.height + 12
        radius: Theme.r3
        color: Theme.light ? "#ffffff" : "#1c1c1e"
        border.color: Theme.light ? "#1a000000" : "#16ffffff"
        border.width: 1
        x: Math.max(8, Math.min(root.anchorX, root.width - width - 8))
        y: Math.max(8, Math.min(root.anchorY, root.height - height - 8))
        scale: root.opened ? 1.0 : 0.97
        transformOrigin: Item.TopLeft
        Behavior on scale { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }

        // 轻投影，跟其它抽屉一致
        Rectangle {
            anchors.fill: parent
            anchors.margins: -5
            radius: parent.radius + 5
            color: Theme.shadowSoft
            z: -1
        }

        Column {
            id: column
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: 6
            spacing: 0

            Repeater {
                model: [
                    { key: "create", label: "创建子频道", glyph: "plus-circle", danger: false },
                    { key: "settings", label: "频道设置", glyph: "settings", danger: false },
                    { key: "delete", label: "删除频道", glyph: "close", danger: true }
                ]

                Item {
                    id: rowItem
                    width: column.width
                    height: 38

                    readonly property bool danger: modelData.danger === true
                    readonly property bool enabledItem: !root.canDelete ? !rowItem.danger : true

                    Rectangle {
                        anchors.fill: parent
                        anchors.leftMargin: 5
                        anchors.rightMargin: 5
                        radius: Theme.r1 + 2
                        color: rowMouse.containsMouse ? Theme.hover : "transparent"
                    }

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 14
                        y: Math.round((parent.height - height) / 2)
                        text: modelData.label
                        color: rowItem.danger ? Theme.red
                                              : (rowMouse.containsMouse ? Theme.text0 : Theme.text0)
                        opacity: rowItem.enabledItem ? 1.0 : 0.4
                        font.pixelSize: Theme.fsBody
                        font.weight: rowItem.danger ? Font.Medium : Font.Normal
                    }

                    Icon {
                        anchors.right: parent.right
                        anchors.rightMargin: 12
                        y: Math.round((parent.height - height) / 2)
                        name: modelData.glyph
                        size: 15
                        weight: 1.7
                        color: rowItem.danger ? Theme.red : Theme.text1
                        opacity: rowItem.enabledItem ? 1.0 : 0.4
                    }

                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: rowItem.enabledItem ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: {
                            if (!rowItem.enabledItem)
                                return;
                            if (modelData.key === "create")
                                root.createRequested();
                            else if (modelData.key === "settings")
                                root.settingsRequested();
                            else
                                root.deleteRequested();
                        }
                    }
                }
            }
        }
    }
}
