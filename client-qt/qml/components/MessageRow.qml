import QtQuick
import "../theme"

/// 聊天消息行（气泡式）：
/// - 他人消息：左侧，头像 + 昵称 + 圆角气泡（bg3）
/// - 自己消息：右侧，无头像，强调色气泡（accent）
/// - 圆角取 Theme.r2（10 px），比 iMessage 的 18 px 收敛一些，避免"过分圆"
/// - 可分组（同作者 5 分钟内只首条显示头像/昵称）、悬停整行高亮、被 @ 时左侧竖条
Item {
    id: root

    property string author: ""
    property string avatarName: ""
    property string time: ""
    property string body: ""
    property string bodyHtml: ""
    property string attachmentName: ""
    property string attachmentSize: ""
    property string fileName: ""
    property string fileSize: ""
    property color authorColor: Theme.text0
    property bool showHeader: true
    property bool mentionsMe: false
    property bool mine: false
    /// 是否已在本机标记（图钉）


    readonly property int avatarSize: 30
    readonly property int avatarGap: 8
    readonly property int sideMargin: 16
    readonly property int bubbleMax: mine ? Math.round(width * 0.68) : Math.round(width * 0.72)
    readonly property int bubbleRadius: Theme.r2

    implicitHeight: content.implicitHeight + (showHeader ? 18 : 6)

    // 出现动画：新消息 / 切换频道重建列表时轻微淡入 + 位移，170 ms 一次，跑完即停
    opacity: 0
    Component.onCompleted: intro.start()
    ParallelAnimation {
        id: intro
        NumberAnimation { target: root; property: "opacity"; from: 0; to: 1; duration: 170; easing.type: Easing.OutCubic }
    }

    // 悬停时右上角的标记按钮（已标记时常显）

    // 整行背景：悬停浅高亮 / 被 @ 时左侧强调竖条
    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: 6
        anchors.rightMargin: 8
        radius: root.bubbleRadius
        color: rowMouse.containsMouse ? Theme.hover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }

        Rectangle {
            visible: root.mentionsMe
            width: 2
            radius: 1
            color: Theme.accent
            anchors.left: parent.left
            anchors.leftMargin: 1
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: 3
            anchors.bottomMargin: 3
        }
    }

    // ---------------------------------------------------------- 头像（仅他人）
    Avatar {
        id: avatar
        visible: !root.mine && root.showHeader
        x: root.sideMargin
        y: 2
        size: root.avatarSize
        name: root.avatarName.length ? root.avatarName : root.author
    }

    // ---------------------------------------------------------- 内容列
    Column {
        id: content
        width: root.mine
               ? Math.min(root.bubbleMax, parent.width - root.sideMargin * 2)
               : Math.min(root.width - root.sideMargin - root.avatarSize - root.avatarGap - root.sideMargin,
                          Math.round(root.width * 0.76))
        x: root.mine
           ? root.width - width - root.sideMargin
           : root.sideMargin + root.avatarSize + root.avatarGap
        y: root.showHeader ? 1 : 0
        spacing: 3

        // 昵称 + 时间（他人左对齐；自己的消息不显示昵称，只在气泡下方给时间）
        Row {
            visible: root.showHeader && !root.mine
            height: visible ? 16 : 0
            spacing: 7

            Text {
                text: root.author
                color: root.authorColor
                font.pixelSize: Theme.fsMeta
                font.weight: Font.Medium
                font.letterSpacing: Theme.trackBody
                y: Math.round((parent.height - height) / 2)
            }

            Text {
                text: root.time
                color: Theme.text2
                font.pixelSize: Theme.fsTiny
                y: Math.round((parent.height - height) / 2)
            }
        }

        // 气泡（正文为空时让位给文件气泡）
        Rectangle {
            id: bubble
            visible: root.body.length > 0
            width: Math.min(bubbleText.implicitWidth + 22, content.width)
            height: bubbleText.height + 16
            x: root.mine ? content.width - width : 0
            radius: root.bubbleRadius
            color: root.mine ? Theme.accent : Theme.bg3
            border.width: root.mine ? 0 : 1
            border.color: Theme.line

            Text {
                id: bubbleText
                x: 11
                y: 8
                width: Math.min(implicitWidth, content.width - 22)
                text: root.bodyHtml.length ? root.bodyHtml : root.body
                textFormat: Text.RichText
                color: root.mine ? "#ffffff" : Theme.text0
                linkColor: root.mine ? "#ffffff" : Theme.accent
                font.pixelSize: Theme.fsBody
                font.letterSpacing: Theme.trackBody
                lineHeight: Theme.bodyLine
                lineHeightMode: Text.ProportionalHeight
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            }
        }


        // 文件气泡：上传的文件单独成型，不再混在正文里
        Rectangle {
            id: fileBubble
            visible: root.fileName.length > 0
            width: visible ? Math.min(320, content.width) : 0
            height: visible ? 58 : 0
            x: root.mine ? Math.max(0, content.width - width) : 0
            radius: Theme.r2
            color: root.mine ? (Theme.light ? "#e8f0ff" : "#12345678") : Theme.bg3
            border.width: 1
            border.color: root.mine ? (Theme.light ? Theme.accent : "#33" + Theme.accent.toString().substring(1)) : Theme.line

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 10
                y: Math.round((parent.height - height) / 2)
                spacing: 10

                Rectangle {
                    width: 34
                    height: 34
                    radius: 9
                    color: root.mine ? Theme.accent : Theme.accentDim

                    Icon {
                        anchors.centerIn: parent
                        name: "file"
                        size: 16
                        weight: 1.8
                        color: root.mine ? "#ffffff" : Theme.accent
                    }
                }

                Column {
                    y: Math.round((parent.height - height) / 2)
                    spacing: 2

                    Text {
                        text: root.fileName
                        color: root.mine && !Theme.light ? "#ffffff" : Theme.text0
                        font.pixelSize: Theme.fsMeta
                        font.weight: Theme.wMedium
                        font.family: Theme.fontFamily
                        elide: Text.ElideMiddle
                        width: Math.min(implicitWidth, fileBubble.width - 76)
                    }

                    Text {
                        text: root.fileSize.length > 0 ? (root.fileSize + " · 文件") : "文件"
                        color: root.mine && !Theme.light ? "#b8ffffff" : Theme.text2
                        font.pixelSize: Theme.fsSmall
                        font.family: Theme.fontFamily
                    }
                }
            }
        }

        // 附件卡片（气泡下方）
        Rectangle {
            visible: root.attachmentName.length > 0
            width: visible ? Math.min(300, content.width) : 0
            height: visible ? 48 : 0
            x: root.mine ? Math.max(0, content.width - width) : 0
            radius: Theme.r2
            color: root.mine ? (Theme.light ? "#e8f0ff" : Theme.accentDim) : Theme.bg3
            border.width: 1
            border.color: root.mine ? Theme.accent : Theme.line

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 9
                y: Math.round((parent.height - height) / 2)
                spacing: 8

                Rectangle {
                    width: 26
                    height: 26
                    radius: Theme.r1
                    color: root.mine ? Theme.accent : Theme.accentDim

                    Icon {
                        anchors.centerIn: parent
                        name: "file"
                        size: 14
                        color: root.mine && !Theme.light ? "#ffffff" : Theme.accent
                    }
                }

                Column {
                    y: Math.round((parent.height - height) / 2)
                    spacing: 1

                    Text {
                        text: root.attachmentName
                        color: root.mine && !Theme.light ? "#ffffff" : Theme.text0
                        font.pixelSize: Theme.fsMeta
                        font.letterSpacing: Theme.trackBody
                    }

                    Text {
                        text: root.attachmentSize
                        color: root.mine && !Theme.light ? "#ccffffff" : Theme.text1
                        font.pixelSize: Theme.fsSmall
                    }
                }
            }
        }

        // 自己的消息：时间在气泡下方右对齐
        Item {
            visible: root.mine
            width: content.width
            height: visible ? 14 : 0

            Text {
                text: root.time
                anchors.right: parent.right
                font.pixelSize: Theme.fsTiny
                color: Theme.text2
                y: 1
            }
        }
    }

    MouseArea {
        id: rowMouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.NoButton
    }
}
