import QtQuick
import "../theme"

/// 图标按钮：悬停高亮、选中态、按住微缩。
Item {
    id: root

    property string icon: "search"
    property real iconSize: 18
    property real buttonSize: 30
    property color iconColor: Theme.text1
    property bool selected: false
    property bool enabledButton: true
    property color hoverColor: Theme.hover
    /// 热区圆角：默认胶囊（圆形热区），行内小按钮可传 Theme.r1
    property real radius: Theme.rPill
    property string tip: ""

    signal clicked()

    implicitWidth: buttonSize
    implicitHeight: buttonSize
    opacity: enabledButton ? 1.0 : 0.38

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: root.selected ? Theme.accentDim : (mouse.containsMouse && root.enabledButton ? root.hoverColor : "transparent")
        Behavior on color { ColorAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
    }

    Icon {
        anchors.centerIn: parent
        name: root.icon
        size: root.iconSize
        color: root.selected ? Theme.accent : root.iconColor
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        enabled: root.enabledButton
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
        onPressed: scaleDown.start()
        onReleased: scaleUp.start()
    }

    scale: 1.0
    SequentialAnimation {
        id: scaleDown
        PropertyAnimation { target: root; property: "scale"; to: 0.90; duration: 70; easing.type: Easing.OutQuad }
    }
    SequentialAnimation {
        id: scaleUp
        PropertyAnimation { target: root; property: "scale"; to: 1.0; duration: 130; easing.type: Easing.OutCubic }
    }
}
