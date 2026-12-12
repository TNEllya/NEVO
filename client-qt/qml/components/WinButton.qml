import QtQuick
import "../theme"

/// 无边框窗口的标题栏按钮：Windows 11 风格（最小化 / 最大化 / 关闭）。
/// - 46×32 直角热区，悬停浅灰底（深色下为白色 8%）
/// - 关闭按钮悬停「系统红」#c42b1c 白字，与 Windows 原生一致
/// - icon 传 minimize / maximize / close
Item {
    id: root

    property string icon: "minimize"
    property bool danger: icon === "close"

    signal clicked()

    width: 46
    height: 32

    readonly property color hoverColor: root.danger
                                         ? "#c42b1c"
                                         : (Theme.light ? "#0f000000" : "#16ffffff")
    readonly property color pressColor: root.danger
                                         ? "#b02517"
                                         : (Theme.light ? "#1f000000" : "#26ffffff")

    Rectangle {
        anchors.fill: parent
        radius: 4
        color: mouse.pressed ? root.pressColor
                             : (mouse.containsMouse ? root.hoverColor : "transparent")
        Behavior on color { ColorAnimation { duration: 90; easing.type: Easing.OutQuad } }
    }

    Icon {
        anchors.centerIn: parent
        name: root.icon
        size: 10
        weight: root.icon === "close" ? 1.5 : 1.3
        color: root.danger && mouse.containsMouse ? "#ffffff" : Theme.text1
        Behavior on color { ColorAnimation { duration: 90 } }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.ArrowCursor
        onClicked: root.clicked()
    }
}
