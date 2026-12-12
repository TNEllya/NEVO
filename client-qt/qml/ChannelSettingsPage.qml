import QtQuick
import QtQuick.Shapes
import "theme"
import "components"
import "i18n"

// ============================================================
// 频道设置（右侧抽屉，沿用服务器设置的设计语言）
// ------------------------------------------------------------
// 真协议：频道改名（MSG_RENAME_CHANNEL=34）、新建（MSG_CREATE_CHANNEL=5）、
//         删除（MSG_DELETE_CHANNEL=6）
// 仅本机：频道话题、私密标记、语音质量偏好（协议里没有对应字段）
// ============================================================
Item {
    id: root

    property bool opened: false
    property bool hasNet: false
    property int channelId: 0
    property string channelName: ""
    property string initialSection: typeof appChannelSection === "undefined" ? "info" : appChannelSection
    property int targetChannelId: 0
    property string channelNameOverride: ""
    property int parentId: 0

    /// 改名 / 新建 / 删除都要求服务端管理员权限（group_id = 1）
    readonly property bool canManage: hasNet && net.isAdmin
    readonly property int activeChannelId: root.targetChannelId > 0 ? root.targetChannelId : root.channelId

    property string section: initialSection
    property string editName: ""
    property string editTopic: ""
    property string toast: ""
    property bool confirmDelete: false
    property string qualityKey: "48"
    property var channelRows: []

    // 服务端广播的采样率（优先于本机记录）
    readonly property int serverSampleRate: {
        var cid = root.targetChannelId > 0 ? root.targetChannelId : root.channelId
        if (cid <= 0) return 0
        var rows = root.channelRows || []
        for (var i = 0; i < rows.length; ++i)
            if (rows[i].id === cid && rows[i].sampleRate > 0)
                return rows[i].sampleRate
        return 0
    }
    readonly property string effectiveQualityKey: serverSampleRate > 0
        ? String(Math.round(serverSampleRate / 1000)) : qualityKey

    readonly property var sections: [
        { key: "info", label: "频道信息", glyph: "settings" },
        { key: "access", label: "权限", glyph: "lock" },
        { key: "quality", label: "语音质量", glyph: "wave" },
        { key: "create", label: "新建频道", glyph: "plus-circle" },
        { key: "delete", label: "删除频道", glyph: "close" }
    ]

    signal closed()

    anchors.fill: parent
    visible: opacity > 0.001
    opacity: opened ? 1 : 0
    z: 77
    Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }

    function open() {
        var cid = root.targetChannelId > 0 ? root.targetChannelId : root.channelId;
        var nm = root.channelNameOverride.length > 0 ? root.channelNameOverride : root.channelName;
        if (cid > 0)
            editName = nm
        editTopic = (cid > 0) ? winCtl.settingGet("channel-topic/" + cid, "") : ""
        qualityKey = "48"
        if (cid > 0) {
            var qrow = null
            var qlist = root.channelRows || []
            for (var qi = 0; qi < qlist.length; ++qi)
                if (qlist[qi].id === cid)
                    qrow = qlist[qi]
            if (qrow && qrow.sampleRate > 0)
                qualityKey = String(Math.round(qrow.sampleRate / 1000))
            else
                qualityKey = winCtl.settingGet("channel-quality/" + cid, "48")
        }
        confirmDelete = false
        notify("")
    }

    Component.onCompleted: if (root.opened) root.open()

    function openSection(key) {
        root.section = (key && key.length > 0) ? key : "info";
        root.open();
    }

    function notify(text) {
        toast = text
        if (text.length > 0)
            toastTimer.restart()
    }

    Timer { id: toastTimer; interval: 2200; onTriggered: root.toast = "" }

    Rectangle {
        anchors.fill: parent
        color: Theme.light ? "#33000000" : "#4d000000"
        opacity: root.opened ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }

        MouseArea { anchors.fill: parent; onClicked: root.closed() }
    }

    Rectangle {
        anchors.fill: card
        anchors.margins: -6
        radius: Theme.r4 + 6
        color: Theme.shadowSoft
        opacity: root.opened ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.anim } }
    }

    Rectangle {
        id: card

        property real slide: root.opened ? 0 : 1

        y: 52
        height: parent.height - 64
        width: Math.min(620, parent.width - 120)
        x: parent.width - width - 12 + slide * (width + 48)
        radius: Theme.r4
        color: Theme.bg2
        border.color: Theme.line
        border.width: 1
        clip: true

        Behavior on slide { NumberAnimation { duration: Theme.animSlow; easing.type: Easing.OutCubic } }

        Row {
            anchors.fill: parent

            // ---------------- 左导航（左上/左下跟随卡片圆角）
            Item {
                id: nav
                width: 184
                height: parent.height

                Shape {
                    anchors.fill: parent
                    ShapePath {
                        strokeColor: "transparent"
                        strokeWidth: 0
                        fillColor: Theme.bg1
                        PathSvg {
                            path: "M " + Theme.r4 + " 0"
                                + " H " + nav.width
                                + " V " + nav.height
                                + " H " + Theme.r4
                                + " A " + Theme.r4 + " " + Theme.r4 + " 0 0 1 0 " + (nav.height - Theme.r4)
                                + " V " + Theme.r4
                                + " A " + Theme.r4 + " " + Theme.r4 + " 0 0 1 " + Theme.r4 + " 0 Z"
                        }
                    }
                }

                Column {
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 12
                    spacing: 4

                    Item {
                        width: parent.width
                        height: 44

                        IconButton {
                            icon: "chevron-right"
                            iconSize: 15
                            buttonSize: 28
                            rotation: 180
                            x: 0
                            y: Math.round((parent.height - height) / 2)
                            tip: "返回"
                            onClicked: root.closed()
                        }

                        Text {
                            x: 36
                            y: Math.round((parent.height - height) / 2)
                            text: "频道设置"
                            color: Theme.text0
                            font.pixelSize: Theme.fsH1
                            font.weight: Theme.wSemibold
                        }
                    }

                    Repeater {
                        model: root.sections

                        Item {
                            width: parent.width
                            height: 34

                            Rectangle {
                                anchors.fill: parent
                                radius: Theme.r2
                                color: root.section === modelData.key ? Theme.bg4 : (navHover.containsMouse ? Theme.hover : "transparent")
                                Behavior on color { ColorAnimation { duration: Theme.animFast } }
                            }

                            Icon {
                                x: 10
                                y: Math.round((parent.height - height) / 2)
                                name: modelData.glyph
                                size: 15
                                weight: 1.7
                                color: modelData.key === "delete" ? Theme.red
                                     : (root.section === modelData.key ? Theme.text0 : Theme.text1)
                            }

                            Text {
                                x: 36
                                y: Math.round((parent.height - height) / 2)
                                text: modelData.label
                                color: modelData.key === "delete" ? Theme.red
                                     : (root.section === modelData.key ? Theme.text0 : Theme.text1)
                                font.pixelSize: Theme.fsBody
                                font.weight: root.section === modelData.key ? Font.DemiBold : Font.Normal
                            }

                            MouseArea {
                                id: navHover
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    root.section = modelData.key
                                    if (modelData.key === "info")
                                        root.open()
                                }
                            }
                        }
                    }
                }
            }

            // ---------------- 右侧内容
            Item {
                width: parent.width - nav.width
                height: parent.height

                Column {
                    id: header
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 22
                    height: 40
                    spacing: 4

                    Text {
                        text: {
                            for (var i = 0; i < root.sections.length; ++i)
                                if (root.sections[i].key === root.section)
                                    return root.sections[i].label
                            return "频道设置"
                        }
                        color: Theme.text0
                        font.pixelSize: Theme.fsTitle
                        font.weight: Theme.wSemibold
                    }

                    Text {
                        text: root.hasNet && root.channelId > 0
                              ? ("#" + root.channelName + " · ID " + root.channelId)
                              : "未加入频道（部分项需要连接服务器）"
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                    }
                }

                Rectangle {
                    anchors.top: header.bottom
                    anchors.topMargin: 10
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 22
                    height: 1
                    color: Theme.lineSoft
                }

                // -------- 频道信息
                Column {
                    visible: root.section === "info"
                    anchors.top: header.bottom
                    anchors.topMargin: 24
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 22
                    spacing: 12

                    Text { text: "频道名称"; color: Theme.text1; font.pixelSize: Theme.fsSmall }

                    Rectangle {
                        width: parent.width
                        height: 34
                        radius: Theme.r2
                        color: Theme.bg3
                        border.color: nameInput.activeFocus ? Theme.accent : Theme.line
                        border.width: 1

                        TextInput {
                            id: nameInput
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            verticalAlignment: TextInput.AlignVCenter
                            text: root.editName
                            color: Theme.text0
                            font.pixelSize: Theme.fsBody
                            selectByMouse: true
                            onTextEdited: root.editName = text
                        }
                    }

                    Row {
                        spacing: 8

                        Rectangle {
                            width: 92
                            height: 30
                            radius: Theme.r2
                            color: saveName.containsMouse ? Qt.darker(Theme.accent, 1.08) : Theme.accent
                            opacity: root.hasNet && root.channelId > 0 && root.editName.length > 0 ? 1 : 0.45

                            Text {
                                anchors.centerIn: parent
                                text: "保存名称"
                                color: "#ffffff"
                                font.pixelSize: Theme.fsSmall
                                font.weight: Font.Medium
                            }

                            MouseArea {
                                id: saveName
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                enabled: root.canManage && root.activeChannelId > 0 && root.editName.length > 0
                                onClicked: {
                                    net.renameChannel(root.activeChannelId, root.editName)
                                    root.notify("已请求改名（服务端返回后频道列表会刷新）")
                                }
                            }
                        }

                        Text {
                            y: Math.round((30 - height) / 2)
                            text: "改名走真实协议 MSG_RENAME_CHANNEL"
                            color: Theme.text2
                            font.pixelSize: Theme.fsTiny
                        }
                    }

                    Rectangle { width: parent.width; height: 1; color: Theme.lineSoft }

                    Text { text: "频道话题"; color: Theme.text1; font.pixelSize: Theme.fsSmall }

                    Rectangle {
                        width: parent.width
                        height: 34
                        radius: Theme.r2
                        color: Theme.bg3
                        border.color: topicInput.activeFocus ? Theme.accent : Theme.line
                        border.width: 1

                        TextInput {
                            id: topicInput
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            verticalAlignment: TextInput.AlignVCenter
                            text: root.editTopic
                            color: Theme.text0
                            font.pixelSize: Theme.fsBody
                            selectByMouse: true
                            onTextEdited: root.editTopic = text
                        }
                    }

                    Row {
                        spacing: 8

                        Rectangle {
                            width: 92
                            height: 30
                            radius: Theme.r2
                            color: saveTopic.containsMouse ? Theme.bg4 : Theme.bg3
                            border.color: Theme.line
                            border.width: 1

                            Text {
                                anchors.centerIn: parent
                                text: "保存话题"
                                color: Theme.text0
                                font.pixelSize: Theme.fsSmall
                            }

                            MouseArea {
                                id: saveTopic
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    winCtl.settingSet("channel-topic/" + root.channelId, root.editTopic)
                                    root.notify("话题只保存在本机（协议无此字段）")
                                }
                            }
                        }

                        Text {
                            y: Math.round((30 - height) / 2)
                            text: "仅本机，不会同步给其他人"
                            color: Theme.text2
                            font.pixelSize: Theme.fsTiny
                        }
                    }
                }

                // -------- 权限
                Column {
                    visible: root.section === "access"
                    anchors.top: header.bottom
                    anchors.topMargin: 24
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 22
                    spacing: 10

                    SwitchRow {
                        width: parent.width
                        title: "私密频道"
                        subtitle: "只有被邀请的人能看到（协议暂无字段，仅本机标记）"
                        checked: winCtl.settingGet("channel-private/" + root.channelId, "0") === "1"
                        onToggled: function (on) {
                            winCtl.settingSet("channel-private/" + root.channelId, on ? "1" : "0")
                            root.notify(on ? "已标记为私密（仅本机）" : "已取消私密标记")
                        }
                    }

                    Text {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: "说明：服务端的频道权限目前只有 group_id（管理员/普通）与踢人/封禁，"
                            + "没有「私密频道 / 频道级身份组」的协议字段，所以这里只做本机标记，"
                            + "真正生效需要先给 proto 增加字段并在服务端校验。"
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        lineHeight: 1.3
                    }
                }

                // -------- 语音质量
                Column {
                    visible: root.section === "quality"
                    anchors.top: header.bottom
                    anchors.topMargin: 24
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 22
                    spacing: 12

                    Text { text: "采样率偏好"; color: Theme.text1; font.pixelSize: Theme.fsSmall }

                    Row {
                        spacing: 8

                        Repeater {
                            model: [
                                { key: "48",  label: "48 kHz" },
                                { key: "96",  label: "96 kHz" },
                                { key: "144", label: "144 kHz" },
                                { key: "192", label: "192 kHz" }
                            ]

                            Rectangle {
                                width: 84
                                height: 32
                                radius: Theme.r2
                                color: root.effectiveQualityKey === modelData.key ? Theme.accentDim
                                     : (qHover.containsMouse ? Theme.bg4 : Theme.bg3)
                                border.color: root.effectiveQualityKey === modelData.key ? Theme.accent : Theme.line
                                border.width: 1
                                Behavior on color { ColorAnimation { duration: Theme.animFast } }

                                Text {
                                    anchors.centerIn: parent
                                    text: modelData.label
                                    color: root.effectiveQualityKey === modelData.key ? Theme.accent : Theme.text0
                                    font.pixelSize: Theme.fsSmall
                                    font.weight: root.effectiveQualityKey === modelData.key ? Font.DemiBold : Font.Normal
                                }

                                MouseArea {
                                    id: qHover
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        if (!root.canManage) {
                                            root.notify("只有管理员可以调整采样率")
                                            return
                                        }
                                        root.qualityKey = modelData.key
                                        net.setChannelQuality(root.activeChannelId, parseInt(modelData.key) * 1000)
                                        root.notify("已请求把频道采样率改为 " + modelData.label)
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: "采样率由管理员设置，服务端保存后会通过频道列表广播给所有客户端；"
                            + "实际音频链路目前仍是 Opus 48 kHz，96/144/192 kHz 改变的是服务端记录的频道参数。"
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        lineHeight: 1.3
                    }
                }

                // -------- 新建频道
                Column {
                    visible: root.section === "create"
                    anchors.top: header.bottom
                    anchors.topMargin: 24
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 22
                    spacing: 12

                    Text { text: "新频道名称"; color: Theme.text1; font.pixelSize: Theme.fsSmall }

                    Rectangle {
                        width: parent.width
                        height: 34
                        radius: Theme.r2
                        color: Theme.bg3
                        border.color: createInput.activeFocus ? Theme.accent : Theme.line
                        border.width: 1

                        TextInput {
                            id: createInput
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            verticalAlignment: TextInput.AlignVCenter
                            color: Theme.text0
                            font.pixelSize: Theme.fsBody
                            selectByMouse: true
                        }
                    }

                    Rectangle {
                        width: 108
                        height: 32
                        radius: Theme.r2
                        color: createBtn.containsMouse ? Qt.darker(Theme.accent, 1.08) : Theme.accent
                        opacity: (root.hasNet && createInput.text.length > 0) ? 1 : 0.45

                        Text {
                            anchors.centerIn: parent
                            text: "创建频道"
                            color: "#ffffff"
                            font.pixelSize: Theme.fsSmall
                            font.weight: Font.Medium
                        }

                        MouseArea {
                            id: createBtn
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            enabled: root.canManage && createInput.text.length > 0
                            onClicked: {
                                net.createChannel(createInput.text, root.parentId)
                                root.notify("已请求创建「" + createInput.text + "」")
                                createInput.text = ""
                            }
                        }
                    }

                    Text {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: "走真实协议 MSG_CREATE_CHANNEL（parent_id = 0，顶层频道）。"
                            + "服务端返回后频道栏会自动刷新。"
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        lineHeight: 1.3
                    }
                }

                // -------- 删除频道
                Column {
                    visible: root.section === "delete"
                    anchors.top: header.bottom
                    anchors.topMargin: 24
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 22
                    spacing: 12

                    Text {
                        text: root.channelId > 0 ? ("将删除 #" + root.channelName) : "当前没有选中频道"
                        color: Theme.text0
                        font.pixelSize: Theme.fsH1
                        font.weight: Theme.wSemibold
                    }

                    Text {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: "删除频道会走真实协议 MSG_DELETE_CHANNEL，服务端移除后所有客户端的频道栏都会少一项；"
                            + "该频道里的消息历史不会保留。"
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        lineHeight: 1.3
                    }

                    Row {
                        spacing: 8

                        Rectangle {
                            width: 108
                            height: 32
                            radius: Theme.r2
                            color: delBtn.containsMouse ? Qt.darker(Theme.red, 1.1) : Theme.red
                            opacity: root.confirmDelete ? 1 : 0.9

                            Text {
                                anchors.centerIn: parent
                                text: root.confirmDelete ? "确认删除" : "删除频道"
                                color: "#ffffff"
                                font.pixelSize: Theme.fsSmall
                                font.weight: Font.Medium
                            }

                            MouseArea {
                                id: delBtn
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                enabled: root.canManage && root.activeChannelId > 0
                                onClicked: {
                                    if (!root.confirmDelete) {
                                        root.confirmDelete = true
                                        return
                                    }
                                    net.deleteChannel(root.activeChannelId)
                                    root.notify("已请求删除频道")
                                    root.confirmDelete = false
                                }
                            }
                        }

                        Rectangle {
                            visible: root.confirmDelete
                            width: 72
                            height: 32
                            radius: Theme.r2
                            color: cancelBtn.containsMouse ? Theme.bg4 : Theme.bg3
                            border.color: Theme.line
                            border.width: 1

                            Text {
                                anchors.centerIn: parent
                                text: "取消"
                                color: Theme.text1
                                font.pixelSize: Theme.fsSmall
                            }

                            MouseArea {
                                id: cancelBtn
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.confirmDelete = false
                            }
                        }
                    }
                }

                // -------- toast
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 18
                    width: Math.min(parent.width - 60, toastText.implicitWidth + 28)
                    height: 32
                    radius: 16
                    color: Theme.light ? "#f2ffffff" : "#f21c1c1e"
                    border.color: Theme.line
                    border.width: 1
                    opacity: root.toast.length > 0 ? 1 : 0
                    visible: opacity > 0.01
                    Behavior on opacity { NumberAnimation { duration: Theme.anim } }

                    Text {
                        id: toastText
                        anchors.centerIn: parent
                        text: root.toast
                        color: Theme.text0
                        font.pixelSize: Theme.fsSmall
                    }
                }
            }
        }
    }
}
