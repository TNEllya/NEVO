import QtQuick 2.15
import "../theme"
import "../i18n"

// 聊天搜索：右侧抽屉（与服务器设置同一套设计语言：圆角 + 滑入 + 半透明遮罩）
Item {
    id: root

    property bool opened: false
    property bool hasNet: typeof net !== "undefined" && typeof net.messages !== "undefined"
    property var msgList: hasNet ? net.messages : []
    /// 0 = 全部，1 = 仅文本，2 = 仅文件
    property int filter: 0

    readonly property int resultCount: results.length

    signal closed()

    anchors.fill: parent
    visible: opacity > 0.001
    opacity: opened ? 1 : 0
    z: 76
    Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }

    function open() {
        // 不在这里写 opened：它是 Main 传下来的绑定，赋值会永久断开绑定，
        // 导致关闭后再次点击搜索打不开（第二次 win.showSearch = true 无效）。
        query.text = (typeof appSearchQuery === "undefined") ? "" : appSearchQuery
        filter = 0
        query.forceActiveFocus()
    }

    function close() {
        closed()
    }

    // 启动即打开时（属性初值就是 true）补一次初始化：带上 --search-query 的关键词
    Component.onCompleted: if (opened) open()

    function escapeHtml(t) {
        return String(t).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;")
    }

    /// 命中片段高亮；过长时截取命中点附近 90 字
    function snippet(body, needle) {
        var text = String(body === undefined || body === null ? "" : body)
        var low = text.toLowerCase()
        var q = String(needle).toLowerCase()
        var start = q.length > 0 ? low.indexOf(q) : 0
        if (start < 0) start = 0
        var from = Math.max(0, start - 30)
        var slice = text.substring(from, from + 110)
        var html = escapeHtml(slice)
        if (q.length > 0) {
            var re = new RegExp("(" + q.replace(/[.*+?^${}()|[\]\\]/g, "\\$&") + ")", "gi")
            html = escapeHtml(slice).replace(re, "<font color=\"#0a84ff\">$1</font>")
        }
        var prefix = from > 0 ? "…" : ""
        var suffix = (from + 110) < text.length ? "…" : ""
        return prefix + html + suffix
    }

    readonly property var results: {
        var out = []
        var q = query.text ? query.text.toLowerCase() : ""
        var list = msgList || []
        for (var i = 0; i < list.length; ++i) {
            var m = list[i]
            if (!m) continue
            var file = m.fileLabel ? String(m.fileLabel) : ""
            if (filter === 1 && file.length > 0) continue
            if (filter === 2 && file.length === 0) continue
            var body = m.body ? String(m.body) : ""
            var author = m.author ? String(m.author) : ""
            if (q.length > 0 && body.toLowerCase().indexOf(q) < 0 && author.toLowerCase().indexOf(q) < 0
                    && file.toLowerCase().indexOf(q) < 0) continue
            out.push({
                author: author,
                time: m.time || "",
                body: body,
                fileLabel: file,
                fileName: m.fileName || "",
                fileSize: m.fileSize || "",
                key: i
            })
        }
        return out
    }

    // ---------------------------------------------------------------- 遮罩
    Rectangle {
        anchors.fill: parent
        color: Theme.light ? "#14000000" : "#4d000000"
        MouseArea { anchors.fill: parent; onClicked: root.close() }
    }

    // ---------------------------------------------------------------- 抽屉
    Rectangle {
        id: card

        property real slide: root.opened ? 0 : 1

        y: 52
        height: parent.height - 64
        width: Math.min(520, parent.width - 120)
        x: parent.width - width - 12 + slide * (width + 40)
        radius: Theme.r4
        color: Theme.bg2
        border.color: Theme.line
        border.width: 1
        clip: true

        Behavior on slide { NumberAnimation { duration: Theme.animSlow; easing.type: Easing.OutCubic } }

        // 顶栏
        Item {
            id: head
            height: 54
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right

            Icon {
                id: headIcon
                name: "search"
                size: 17
                weight: 1.8
                color: Theme.accent
                x: 16
                y: Math.round((head.height - height) / 2)
            }

            Text {
                text: I18n.t("searchTitle")
                color: Theme.text0
                font.pixelSize: Theme.fsBody
                font.weight: Theme.wSemibold
                x: headIcon.x + headIcon.width + 10
                y: Math.round((head.height - height) / 2)
            }

            IconButton {
                icon: "close"
                iconSize: 14
                buttonSize: 28
                anchors.right: parent.right
                anchors.rightMargin: 10
                y: Math.round((head.height - height) / 2)
                onClicked: root.close()
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.line
            }
        }

        // 搜索框
        Rectangle {
            id: queryBox
            anchors.top: head.bottom
            anchors.topMargin: 14
            anchors.left: parent.left
            anchors.leftMargin: 16
            anchors.right: parent.right
            anchors.rightMargin: 16
            height: 36
            radius: Theme.r2
            color: Theme.bg3
            border.width: 1
            border.color: query.activeFocus ? Theme.accent : Theme.line

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 11
                y: Math.round((queryBox.height - height) / 2)
                spacing: 8

                Icon { name: "search"; size: 14; weight: 1.7; color: Theme.text2 }

                TextInput {
                    id: query
                    width: queryBox.width - 80
                    color: Theme.text0
                    font.pixelSize: Theme.fsBody
                    font.family: Theme.fontFamily
                    selectionColor: Theme.accent
                    selectedTextColor: "#ffffff"
                    clip: true
                    y: Math.round((14 - height) / 2)

                    Text {
                        visible: query.text.length === 0
                        text: I18n.t("searchHint")
                        color: Theme.text2
                        font.pixelSize: Theme.fsBody
                        font.family: Theme.fontFamily
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    Keys.onEscapePressed: root.close()
                }
            }
        }

        // 过滤分段
        Row {
            id: chips
            anchors.top: queryBox.bottom
            anchors.topMargin: 12
            anchors.left: parent.left
            anchors.leftMargin: 16
            spacing: 6

            Repeater {
                model: [
                    { label: I18n.t("searchAll"), value: 0 },
                    { label: I18n.t("searchText"), value: 1 },
                    { label: I18n.t("searchFiles"), value: 2 }
                ]

                Rectangle {
                    width: chipText.implicitWidth + 22
                    height: 26
                    radius: Theme.rPill
                    color: root.filter === modelData.value ? Theme.accentDim : "transparent"
                    border.width: 1
                    border.color: root.filter === modelData.value ? Theme.accent : Theme.line

                    Text {
                        id: chipText
                        text: modelData.label
                        color: root.filter === modelData.value ? Theme.accent : Theme.text1
                        font.pixelSize: Theme.fsSmall
                        font.family: Theme.fontFamily
                        anchors.centerIn: parent
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.filter = modelData.value
                    }
                }
            }
        }

        // 结果计数
        Text {
            id: countText
            anchors.top: chips.bottom
            anchors.topMargin: 14
            anchors.left: parent.left
            anchors.leftMargin: 18
            text: root.resultCount + " " + I18n.t("searchResultUnit")
            color: Theme.text2
            font.pixelSize: Theme.fsTiny
            font.family: Theme.fontFamily
        }

        Rectangle {
            anchors.top: countText.bottom
            anchors.topMargin: 8
            anchors.left: parent.left
            anchors.leftMargin: 16
            anchors.right: parent.right
            anchors.rightMargin: 16
            height: 1
            color: Theme.lineSoft
        }

        // 结果列表
        ListView {
            id: resultList
            anchors.top: countText.bottom
            anchors.topMargin: 10
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            clip: true
            spacing: 2
            model: root.results
            boundsBehavior: Flickable.StopAtBounds

            delegate: Rectangle {
                id: rowItem
                width: resultList.width
                height: col.implicitHeight + 20
                radius: Theme.r2
                color: rowMouse.containsMouse ? Theme.hover : "transparent"

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.close()
                }

                Column {
                    id: col
                    x: 12
                    y: 10
                    width: rowItem.width - 24
                    spacing: 5

                    Row {
                        spacing: 8

                        Text {
                            text: modelData.author
                            color: Theme.text0
                            font.pixelSize: Theme.fsSmall
                            font.weight: Theme.wMedium
                            font.family: Theme.fontFamily
                        }

                        Text {
                            text: modelData.time
                            color: Theme.text2
                            font.pixelSize: Theme.fsTiny
                            font.family: Theme.fontFamily
                            y: 1
                        }
                    }

                    Text {
                        width: parent.width
                        visible: modelData.body.length > 0
                        text: root.snippet(modelData.body, query.text)
                        textFormat: Text.RichText
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                        color: Theme.text1
                        font.pixelSize: Theme.fsSmall
                        font.family: Theme.fontFamily
                    }

                    Rectangle {
                        visible: modelData.fileLabel.length > 0
                        height: 34
                        width: Math.min(parent.width, 300)
                        radius: Theme.r1
                        color: Theme.bg3
                        border.width: 1
                        border.color: Theme.line

                        Icon {
                            name: "file"
                            size: 14
                            weight: 1.7
                            color: Theme.accent
                            x: 10
                            y: Math.round((parent.height - height) / 2)
                        }

                        Text {
                            text: modelData.fileName.length > 0 ? modelData.fileName : modelData.fileLabel
                            color: Theme.text0
                            font.pixelSize: Theme.fsSmall
                            font.family: Theme.fontFamily
                            elide: Text.ElideMiddle
                            width: parent.width - 70
                            x: 32
                            y: Math.round((parent.height - height) / 2)
                        }

                        Text {
                            visible: modelData.fileSize.length > 0
                            text: modelData.fileSize
                            color: Theme.text2
                            font.pixelSize: Theme.fsTiny
                            font.family: Theme.fontFamily
                            anchors.right: parent.right
                            anchors.rightMargin: 10
                            y: Math.round((parent.height - height) / 2)
                        }
                    }
                }
            }

            Text {
                visible: root.resultCount === 0
                anchors.horizontalCenter: parent.horizontalCenter
                y: 28
                text: query.text.length > 0 ? I18n.t("searchEmpty") : I18n.t("searchIdle")
                color: Theme.text2
                font.pixelSize: Theme.fsSmall
                font.family: Theme.fontFamily
            }

            ScrollThumb { target: resultList }
        }
    }
}
