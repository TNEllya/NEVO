import QtQuick
import "../theme"

/// 左侧服务器轨道按钮：圆角方块 + 选中态左侧指示条。
Item {
    id: root

    property string label: ""
    property int unread: 0
    property bool active: false
    property bool addButton: false
    /// 自定义服务器图标（本机上传）；空则显示首字母
    property string iconSource: ""
    property int iconVersion: 0

    signal clicked()

    width: 44
    height: 44
    /// 悬停时轻微放大，按下回弹（Apple 图标的「可点」反馈）
    scale: mouse.containsMouse ? 1.04 : 1.0
    Behavior on scale { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }

    // 服务器默认底色 = 黄色（Apple 系统黄 -> 橙，图标式渐变）
    readonly property var defaultTint: ["#ffd60a", "#ff9f0a"]
    property var tintOverride: null
    readonly property var tint: tintOverride ? tintOverride : defaultTint

    // 选中/悬停指示条
    Rectangle {
        width: 4
        radius: 2
        color: Theme.text0
        y: Math.round((parent.height - height) / 2)
        x: -12
        height: root.active ? 22 : (mouse.containsMouse ? 12 : 0)
        Behavior on height { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
    }

    // 投影：两层半透明圆角矩形模拟柔和落影（不引入 GPU 滤镜）
    Rectangle {
        anchors.fill: parent
        anchors.topMargin: 3
        anchors.bottomMargin: -1
        visible: !root.addButton
        radius: 13
        color: Theme.shadowSoft
    }

    // 普通服务器：渐变底（图标有自定义图时隐藏渐变）
    Rectangle {
        id: bgFill
        anchors.fill: parent
        visible: !root.addButton && root.iconSource.length === 0
        radius: 13
        opacity: root.active ? 1.0 : (mouse.containsMouse ? 0.95 : 0.86)
        Behavior on opacity { NumberAnimation { duration: Theme.anim } }

        gradient: Gradient {
            GradientStop { position: 0.0; color: root.tint[0] }
            GradientStop { position: 1.0; color: root.tint[1] }
        }

        // 顶部高光：让渐变块看起来有厚度
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 1
            height: parent.height / 2
            radius: parent.radius - 1
            color: "#24ffffff"
        }
    }

    // 添加服务器：描边空态
    Rectangle {
        anchors.fill: parent
        visible: root.addButton
        radius: 13
        color: mouse.containsMouse ? Theme.hover : "transparent"
        border.width: 1
        border.color: mouse.containsMouse ? Theme.accent : Theme.line
        Behavior on radius { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
        Behavior on border.color { ColorAnimation { duration: Theme.anim } }
    }

    // 悬停提亮
    Rectangle {
        anchors.fill: parent
        radius: 13
        visible: !root.addButton
        color: "#000000"
        opacity: mouse.containsMouse && !root.active ? 0.08 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.anim } }
    }

    // 自定义图标：用带圆角 + clip 的容器裁切（Qt 6.8 的 Rectangle 支持圆角裁切）
    Rectangle {
        anchors.fill: parent
        radius: 13
        clip: true
        visible: !root.addButton && root.iconSource.length > 0
        color: Theme.bg3

        Image {
            anchors.fill: parent
            source: root.iconSource.length > 0 ? (root.iconSource + "?v=" + root.iconVersion) : ""
            sourceSize.width: 96
            sourceSize.height: 96
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            cache: false
        }
    }

    Text {
        anchors.centerIn: parent
        visible: !root.addButton && root.iconSource.length === 0
        text: root.label.substring(0, 1).toUpperCase()
        color: "#1d1d1f"
        font.pixelSize: 16
        font.weight: Font.Medium
    }

    Icon {
        anchors.centerIn: parent
        visible: root.addButton
        name: "plus"
        size: 20
        color: mouse.containsMouse ? Theme.accent : Theme.text1
    }

    Rectangle {
        visible: root.unread > 0
        width: 16
        height: 16
        radius: 8
        color: Theme.accent
        border.width: 2
        border.color: Theme.bg0
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: -3
        anchors.bottomMargin: -3

        Text {
            anchors.centerIn: parent
            text: root.unread
            color: "#ffffff"
            font.pixelSize: 9
            font.weight: Font.Medium
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}
