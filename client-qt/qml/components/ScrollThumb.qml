import QtQuick
import "../theme"

/// 极简滚动条指示器：跟随 Flickable / ListView 的内容位置。
Item {
    id: root

    property var target: null
    property color thumbColor: Theme.light ? "#22000000" : "#1fffffff"

    width: 6
    clip: true
    visible: target !== null && target.contentHeight > target.height + 4

    readonly property real ratio: {
        if (!target)
            return 0
        var span = target.contentHeight - target.height
        return span <= 0 ? 0 : Math.max(0.0, Math.min(1.0, target.contentY / span))
    }
    readonly property real thumbHeight: target
                                       ? Math.max(30, height * height / Math.max(1, target.contentHeight))
                                       : 30

    Rectangle {
        id: thumb
        width: root.width
        radius: root.width / 2
        color: root.thumbColor
        height: root.thumbHeight
        y: (root.height - height) * root.ratio
        opacity: target ? (target.moving || target.flicking || target.dragging ? 1.0 : 0.55) : 0.55
        Behavior on y { NumberAnimation { duration: 70; easing.type: Easing.OutQuad } }
        Behavior on opacity { NumberAnimation { duration: Theme.anim } }
    }
}
