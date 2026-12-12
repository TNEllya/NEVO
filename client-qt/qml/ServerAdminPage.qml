import QtQuick
import QtQuick.Shapes
import QtQuick.Dialogs
import "theme"
import "components"

// 服务器设置（本机改名 / 成员 / 封禁 / 日志 / 移除服务器）
// 说明：服务端没有备注、封禁列表、审计日志的接口，所以
//   - 备注：存在本机 QSettings（NetSession::serverNickname/serverIntro）
//   - 日志：客户端会话内的事件流（连接、加入频道、管理动作结果）
//   - 封禁列表：只记录本次会话里自己发起的封禁
// 成员、踢出、封禁、设管理员都走真实协议（MSG_KICK_USER / MSG_BAN_USER / MSG_SET_ADMIN）。
Item {
    id: root

    property bool opened: false
    property string section: "general"       // general | roles | logs | members | bans | delete
    readonly property var sections: ["general", "admin", "roles", "logs", "members", "bans", "delete"]
    property string initialSection: typeof appAdminSection === "undefined" ? "general" : appAdminSection
    property bool confirmDelete: false
    property string editName: ""
    property string editIntro: ""

    /// 服务器图标（只存本机，按 host 分槽）
    property int iconVersion: 0
    readonly property string hostKey: (typeof net !== "undefined" && hasNet && net.hostName.length > 0)
                                      ? net.hostName : "default"
    readonly property string iconPath: winCtl.settingGet("server-icon/" + hostKey, "")

    signal iconChanged()
    property string toast: ""
    /// 当前选中/连接的服务器 host（未连接时也要能本地删除）
    property string serverHost: ""

    signal closed()

    visible: opacity > 0.001
    opacity: opened ? 1 : 0
    z: 92
    Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }

    readonly property var hasNet: typeof net !== "undefined"
    readonly property string serverTitle: hasNet ? net.serverTitle : "NEVO 服务器"

    Component.onCompleted: {
        if (initialSection && sections.indexOf(initialSection) >= 0)
            root.section = initialSection;
    }

    /// 把密码交给服务端校验（MSG_ADMIN_AUTH_REQUEST），成功即变管理员
    function activateAdmin() {
        if (!root.hasNet) {
            root.notify("未连接服务器");
            return;
        }
        if (net.isAdmin) {
            root.notify("当前账号已经是管理员");
            return;
        }
        if (adminPass.text.length === 0) {
            root.notify("请输入管理员密码");
            return;
        }
        net.authenticateAdmin(adminPass.text);
        adminPass.text = "";
        root.notify("已提交管理员密码，等待服务端校验");
    }

    function open() {
        root.editName = root.hasNet ? net.serverTitle : "";
        root.editIntro = root.hasNet ? net.serverIntro : "";
        root.confirmDelete = false;
        root.section = "general";
        // 不写 root.opened（见 SearchPanel 同名注释），关闭再打开由 Main 驱动
    }

    function notify(text) {
        root.toast = text;
        toastTimer.restart();
    }

    Timer { id: toastTimer; interval: 2200; onTriggered: root.toast = "" }

    // ------------------------------------------------ 遮罩（点空白关闭）
    Rectangle {
        anchors.fill: parent
        color: Theme.light ? "#22000000" : "#4d000000"
        opacity: root.opened ? 1 : 0
        visible: opacity > 0.001
        Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }

        MouseArea { anchors.fill: parent; onClicked: root.closed() }
    }

    // ------------------------------------------------ 右侧抽屉（和设置面板同一套设计语言）
    // 抽屉投影：让圆角与浮动感在深色下也看得出来（卡片底色比窗口底色亮一档）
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
        Behavior on radius { NumberAnimation { duration: Theme.anim } }

        Row {
            anchors.fill: parent

            // -------------------------------- 左导航
            // 卡片本身是圆角 + clip，但矩形导航会把自己的直角压在卡片圆角上，
            // 所以用 Shape 画出「左上/左下圆角」的填充，右两角保持直角。
            Item {
                id: adminNav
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
                                + " H " + adminNav.width
                                + " V " + adminNav.height
                                + " H " + Theme.r4
                                + " A " + Theme.r4 + " " + Theme.r4 + " 0 0 1 0 " + (adminNav.height - Theme.r4)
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
                            text: "服务器设置"
                            color: Theme.text0
                            font.pixelSize: Theme.fsH1
                            font.weight: Theme.wSemibold
                        }
                    }

                    Repeater {
                        model: [
                            { key: "general", label: "基础设置", glyph: "settings" },
                            { key: "admin",   label: "管理员",   glyph: "lock" },
                            { key: "roles",   label: "身份组",   glyph: "users" },
                            { key: "logs",    label: "管理日志", glyph: "file" },
                            { key: "members", label: "成员",     glyph: "users" },
                            { key: "bans",    label: "封禁",     glyph: "lock" }
                        ]

                        Rectangle {
                            width: parent.width
                            height: 34
                            radius: Theme.r2
                            color: root.section === modelData.key ? Theme.selected : "transparent"

                            Icon {
                                name: modelData.glyph
                                size: 15
                                weight: 1.7
                                color: root.section === modelData.key ? Theme.text0 : Theme.text1
                                x: 9
                                y: Math.round((parent.height - height) / 2)
                            }
                            Text {
                                x: 32
                                y: Math.round((parent.height - height) / 2)
                                text: modelData.label
                                color: root.section === modelData.key ? Theme.text0 : Theme.text1
                                font.pixelSize: Theme.fsBody
                                font.weight: root.section === modelData.key ? Theme.wMedium : Theme.wRegular
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    root.section = modelData.key;
                                    root.confirmDelete = false;
                                }
                            }
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: 34
                        radius: Theme.r2
                        color: deleteHover.containsMouse ? Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.14) : "transparent"

                        Icon { name: "logout"; size: 15; weight: 1.7; color: Theme.red; x: 9; y: Math.round((parent.height - height) / 2) }
                        Text {
                            x: 32
                            y: Math.round((parent.height - height) / 2)
                            text: "删除服务器"
                            color: Theme.red
                            font.pixelSize: Theme.fsBody
                            font.weight: Theme.wMedium
                        }
                        MouseArea {
                            id: deleteHover
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                root.section = "delete";
                                root.confirmDelete = true;
                            }
                        }
                    }
                }
            }

            // -------------------------------- 右侧内容
            Item {
                width: parent.width - 196
                height: parent.height

                // 标题行
                Item {
                    id: header
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 62

                    Text {
                        x: 24
                        y: 20
                        text: {
                            if (root.section === "general") return "基础设置";
                            if (root.section === "admin") return "管理员";
        if (root.section === "roles") return "身份组";
                            if (root.section === "logs") return "管理日志";
                            if (root.section === "members") return "成员";
                            if (root.section === "bans") return "封禁";
                            return "删除服务器";
                        }
                        color: Theme.text0
                        font.pixelSize: Theme.fsTitle
                        font.weight: Theme.wSemibold
                    }

                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: 1
                        color: Theme.lineSoft
                    }
                }

                // ---------------- 基础设置
                // ---------------- 管理员权限
                Flickable {
                    id: adminAuthView
                    anchors.top: header.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    visible: root.section === "admin"
                    clip: true
                    contentHeight: adminAuthCol.height + 40
                    boundsBehavior: Flickable.StopAtBounds

                    Column {
                        id: adminAuthCol
                        x: 24
                        y: 18
                        width: parent.width - 48
                        spacing: 14

                        Text {
                            text: "管理员权限"
                            color: Theme.text0
                            font.pixelSize: Theme.fsH1
                            font.weight: Theme.wSemibold
                        }

                        Text {
                            width: parent.width
                            text: "输入服务端设置的管理员密码后，本账号会被服务端提升为管理员（group_id = 1）。"
                                  + "只有管理员能上传服务器图标、创建 / 改名 / 删除频道、踢人与封禁。"
                            color: Theme.text2
                            font.pixelSize: Theme.fsSmall
                            wrapMode: Text.WordWrap
                            lineHeight: 1.3
                        }

                        Rectangle {
                            width: parent.width
                            height: 36
                            radius: Theme.r2
                            color: Theme.bg3
                            border.color: adminPass.activeFocus ? Theme.accent : Theme.line
                            border.width: 1

                            TextInput {
                                id: adminPass
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                verticalAlignment: TextInput.AlignVCenter
                                echoMode: TextInput.Password
                                color: Theme.text0
                                font.pixelSize: Theme.fsBody
                                selectByMouse: true
                                enabled: !(root.hasNet && net.isAdmin)
                                onAccepted: root.activateAdmin()
                            }
                        }

                        Row {
                            spacing: 10
                            width: parent.width

                            Rectangle {
                                width: 120
                                height: 32
                                radius: Theme.r2
                                color: activateMouse.containsMouse ? Qt.darker(Theme.accent, 1.08) : Theme.accent
                                opacity: (root.hasNet && !net.isAdmin) ? 1.0 : 0.45

                                Text {
                                    anchors.centerIn: parent
                                    text: "激活管理员"
                                    color: "#ffffff"
                                    font.pixelSize: Theme.fsSmall
                                    font.weight: Theme.wMedium
                                }

                                MouseArea {
                                    id: activateMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    enabled: root.hasNet && !net.isAdmin
                                    onClicked: root.activateAdmin()
                                }
                            }

                            Rectangle {
                                visible: root.hasNet && net.isAdmin
                                width: 104
                                height: 32
                                radius: Theme.r2
                                color: Theme.bg3
                                border.color: Theme.line
                                border.width: 1

                                Text {
                                    anchors.centerIn: parent
                                    text: "退出管理员"
                                    color: Theme.text1
                                    font.pixelSize: Theme.fsSmall
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        net.clearAdmin();
                                        root.notify("已退出管理员模式（服务端权限保留）");
                                    }
                                }
                            }
                        }

                        Text {
                            width: parent.width
                            text: root.hasNet
                                  ? ("状态：" + net.adminState + (net.isAdmin ? " · 当前账号已是管理员" : ""))
                                  : "未连接服务器"
                            color: (root.hasNet && net.isAdmin) ? Theme.green : Theme.text2
                            font.pixelSize: Theme.fsSmall
                            wrapMode: Text.WordWrap
                        }
                    }
                }

                Flickable {
                    id: generalView
                    anchors.top: header.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    visible: root.section === "general"
                    clip: true
                    contentHeight: generalCol.height + 40
                    boundsBehavior: Flickable.StopAtBounds

                    Column {
                        id: generalCol
                        x: 24
                        y: 18
                        width: parent.width - 48
                        spacing: 22

                        // 域头像
                        Row {
                            spacing: 18
                            width: parent.width

                            Rectangle {
                                width: 76
                                height: 76
                                radius: 20
                                clip: true
                                gradient: Gradient {
                                    GradientStop { position: 0.0; color: "#0a84ff" }
                                    GradientStop { position: 1.0; color: "#5e5ce6" }
                                }
                                Text {
                                    anchors.centerIn: parent
                                    visible: root.iconPath.length === 0
                                    text: root.serverTitle.length > 0 ? root.serverTitle.charAt(0) : "N"
                                    color: "#ffffff"
                                    font.pixelSize: 30
                                    font.weight: Theme.wSemibold
                                }

                                Image {
                                    anchors.fill: parent
                                    visible: root.iconPath.length > 0
                                    source: root.iconPath.length > 0
                                            ? (winCtl.localUrl(root.iconPath) + "?v=" + root.iconVersion) : ""
                                    sourceSize.width: 152
                                    sourceSize.height: 152
                                    fillMode: Image.PreserveAspectCrop
                                    cache: false
                                }
                            }

                            Column {
                                width: parent.width - 96
                                spacing: 4
                                Text { text: "服务器头像"; color: Theme.text0; font.pixelSize: Theme.fsH1; font.weight: Theme.wSemibold }
                                Text {
                                    width: parent.width
                                    text: "只在本机显示，不上传到服务端；换机器需要重新上传"
                                    color: Theme.text2
                                    font.pixelSize: Theme.fsSmall
                                    wrapMode: Text.WordWrap
                                }
                                Row {
                                    spacing: 8

                                    Rectangle {
                                        width: 88
                                        height: 28
                                        radius: Theme.r1
                                        color: pickIcon.containsMouse && net.isAdmin ? Theme.bg4 : Theme.bg3
                                        opacity: net.isAdmin ? 1.0 : 0.45
                                        border.color: Theme.line
                                        Text {
                                            anchors.centerIn: parent
                                            text: root.iconPath.length > 0 ? "更换图标" : "上传图标"
                                            color: Theme.text0
                                            font.pixelSize: Theme.fsSmall
                                        }
                                        MouseArea {
                                            id: pickIcon
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                if (!net.isAdmin) {
                                                    root.notify("只有管理员可以上传服务器图标");
                                                    return;
                                                }
                                                iconDialog.open();
                                            }
                                        }
                                    }

                                    Rectangle {
                                        width: 56
                                        height: 28
                                        radius: Theme.r1
                                        visible: root.iconPath.length > 0
                                        color: clearIcon.containsMouse ? Theme.hover : "transparent"
                                        border.color: Theme.line
                                        Text {
                                            anchors.centerIn: parent
                                            text: "移除"
                                            color: Theme.text1
                                            font.pixelSize: Theme.fsSmall
                                        }
                                        MouseArea {
                                            id: clearIcon
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                winCtl.settingSet("server-icon/" + root.hostKey, "");
                                                root.iconVersion += 1;
                                                root.iconChanged();
                                                root.notify("服务器图标已移除");
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // 域名称
                        Column {
                            width: parent.width
                            spacing: 8
                            Text { text: "服务器名称"; color: Theme.text0; font.pixelSize: Theme.fsH1; font.weight: Theme.wSemibold }
                            Text {
                                text: root.hasNet ? net.serverTitle : "—"
                                color: Theme.text1
                                font.pixelSize: Theme.fsBody
                            }
                            Text {
                                text: "只改本机显示名，不发送到服务端；别人的客户端仍看到服务端名称"
                                width: parent.width
                                wrapMode: Text.WordWrap
                                color: Theme.text2
                                font.pixelSize: Theme.fsTiny
                            }
                            Row {
                                spacing: 8
                                width: parent.width
                                Rectangle {
                                    width: parent.width - 76
                                    height: 32
                                    radius: Theme.r2
                                    color: Theme.bg3
                                    border.color: nameInput.activeFocus ? Theme.accent : Theme.line
                                    TextInput {
                                        id: nameInput
                                        anchors.fill: parent
                                        anchors.leftMargin: 10
                                        anchors.rightMargin: 10
                                        verticalAlignment: TextInput.AlignVCenter
                                        color: Theme.text0
                                        font.pixelSize: Theme.fsBody
                                        selectByMouse: true
                                        text: root.editName
                                        onTextChanged: root.editName = text
                                        clip: true
                                    }
                                    Text {
                                        visible: nameInput.text.length === 0
                                        anchors.left: parent.left
                                        anchors.leftMargin: 10
                                        y: Math.round((parent.height - height) / 2)
                                        text: "给这台服务器起个名字"
                                        color: Theme.text2
                                        font.pixelSize: Theme.fsBody
                                    }
                                }
                                Rectangle {
                                    width: 68
                                    height: 32
                                    radius: Theme.r2
                                    color: Theme.accent
                                    Text { anchors.centerIn: parent; text: "保存"; color: "#ffffff"; font.pixelSize: Theme.fsSmall; font.weight: Theme.wMedium }
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            if (root.hasNet) net.serverTitle = root.editName;
                                            root.notify("服务器名称已保存（仅本机生效）");
                                        }
                                    }
                                }
                            }
                        }

                        // 域介绍
                        Column {
                            width: parent.width
                            spacing: 8
                            Text { text: "服务器介绍"; color: Theme.text0; font.pixelSize: Theme.fsH1; font.weight: Theme.wSemibold }
                            Rectangle {
                                width: parent.width
                                height: 74
                                radius: Theme.r2
                                color: Theme.bg3
                                border.color: introInput.activeFocus ? Theme.accent : Theme.line
                                TextEdit {
                                    id: introInput
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    color: Theme.text0
                                    font.pixelSize: Theme.fsBody
                                    wrapMode: TextEdit.Wrap
                                    selectByMouse: true
                                    text: root.editIntro
                                    onTextChanged: root.editIntro = text
                                    clip: true
                                }
                                Text {
                                    visible: introInput.text.length === 0
                                    anchors.left: parent.left
                                    anchors.leftMargin: 12
                                    anchors.top: parent.top
                                    anchors.topMargin: 11
                                    text: "暂无介绍"
                                    color: Theme.text2
                                    font.pixelSize: Theme.fsBody
                                }
                            }
                            Rectangle {
                                width: 68
                                height: 30
                                radius: Theme.r2
                                color: Theme.bg4
                                Text { anchors.centerIn: parent; text: "保存"; color: Theme.text0; font.pixelSize: Theme.fsSmall }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        if (root.hasNet) net.serverIntro = root.editIntro;
                                        root.notify("介绍已保存到本机");
                                    }
                                }
                            }
                        }

                    }
                }

                // ---------------- 删除域
                Item {
                    anchors.top: header.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    visible: root.section === "delete"

                    Column {
                        x: 24
                        y: 18
                        width: parent.width - 48
                        spacing: 10

                        Text {
                            width: parent.width
                            text: "从客户端列表移除这台服务器，并清除本机保存的名称、介绍与图标。"
                                      + "已连接时顺带断开；未连接也能直接删除，立即生效。"
                                      + "服务端没有删除服务器的协议，不会影响任何人在服务端的数据。"
                            color: Theme.text2
                            font.pixelSize: Theme.fsSmall
                            wrapMode: Text.WordWrap
                        }
                        Row {
                            spacing: 8
                            Rectangle {
                                width: 108
                                height: 32
                                radius: Theme.r2
                                color: root.confirmDelete ? Theme.red : Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.16)
                                Text {
                                    anchors.centerIn: parent
                                    text: root.confirmDelete ? "确认移除" : "删除服务器"
                                    color: root.confirmDelete ? "#ffffff" : Theme.red
                                    font.pixelSize: Theme.fsSmall
                                    font.weight: Theme.wMedium
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        if (!root.confirmDelete) {
                                            root.confirmDelete = true;
                                            root.notify("再点一次确认删除");
                                            return;
                                        }
                                        if (root.hasNet && net.connected) {
                                            net.forgetServer();
                                        } else {
                                            var host = root.serverHost.length > 0 ? root.serverHost
                                                                                 : (root.hasNet ? net.hostName : "");
                                            if (host.length > 0)
                                                net.forgetSaved(host);
                                        }
                                        root.closed();
                                    }
                                }
                            }
                            Rectangle {
                                visible: root.confirmDelete
                                width: 68
                                height: 32
                                radius: Theme.r2
                                color: Theme.bg3
                                Text { anchors.centerIn: parent; text: "取消"; color: Theme.text1; font.pixelSize: Theme.fsSmall }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.confirmDelete = false
                                }
                            }
                        }
                    }
                }

                // ---------------- 成员
                Item {
                    anchors.top: header.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    visible: root.section === "members"

                    Text {
                        x: 24
                        y: 14
                        text: root.hasNet ? (net.allMembers.length + " 人 · 全部频道") : "未连接"
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                    }

                    ListView {
                        id: memberList
                        anchors.top: parent.top
                        anchors.topMargin: 40
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        clip: true
                        model: root.hasNet ? net.allMembers : []
                        spacing: 2

                        delegate: Rectangle {
                            id: memberEntry
                            width: memberList.width
                            height: 46
                            radius: Theme.r2
                            color: memberHover.containsMouse ? Theme.hover : "transparent"

                            property var entry: modelData

                            Avatar {
                                id: mAvatar
                                x: 8
                                y: Math.round((parent.height - height) / 2)
                                size: 28
                                name: memberEntry.entry.name
                                speaking: false
                            }

                            Column {
                                x: 46
                                y: Math.round((parent.height - height) / 2)
                                spacing: 1
                                Text {
                                    text: memberEntry.entry.name
                                    color: Theme.text0
                                    font.pixelSize: Theme.fsBody
                                    font.weight: memberEntry.entry.admin ? Theme.wSemibold : Theme.wRegular
                                }
                                Text {
                                    text: memberEntry.entry.channel + (memberEntry.entry.admin ? " · 管理员" : "")
                                    color: memberEntry.entry.admin ? Theme.roleAdmin : Theme.text2
                                    font.pixelSize: Theme.fsTiny
                                }
                            }

                            Row {
                                anchors.right: parent.right
                                anchors.rightMargin: 10
                                y: Math.round((parent.height - height) / 2)
                                spacing: 6
                                visible: !memberEntry.entry.self && net.isAdmin

                                Repeater {
                                    model: [
                                        { key: "kick", label: "踢出" },
                                        { key: "ban", label: "封禁" },
                                        { key: memberEntry.entry.admin ? "unadmin" : "admin",
                                          label: memberEntry.entry.admin ? "取消管理" : "设管理员" }
                                    ]
                                    Rectangle {
                                        width: actionText.implicitWidth + 18
                                        height: 26
                                        radius: Theme.r1
                                        color: actionMouse.containsMouse ? Theme.bg4 : Theme.bg3
                                        Text {
                                            id: actionText
                                            anchors.centerIn: parent
                                            text: modelData.label
                                            color: modelData.key === "ban" ? Theme.red : Theme.text1
                                            font.pixelSize: Theme.fsTiny
                                        }
                                        MouseArea {
                                            id: actionMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                if (!root.hasNet) return;
                                                const uid = memberEntry.entry.id;
                                                if (modelData.key === "kick") net.kickUser(uid, "管理员操作");
                                                else if (modelData.key === "ban") net.banUser(uid, "管理员操作");
                                                else if (modelData.key === "admin") net.setAdminFlag(uid, true);
                                                else net.setAdminFlag(uid, false);
                                            }
                                        }
                                    }
                                }
                            }

                            MouseArea { id: memberHover; anchors.fill: parent; hoverEnabled: true; z: -1 }
                        }
                    }
                }

                // ---------------- 封禁
                Item {
                    anchors.top: header.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    visible: root.section === "bans"

                    Text {
                        x: 24
                        y: 14
                        text: "本次会话内你发起的封禁（服务端没有封禁列表查询接口）"
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                    }

                    ListView {
                        anchors.top: parent.top
                        anchors.topMargin: 40
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        clip: true
                        model: root.hasNet ? net.bans : []
                        spacing: 2

                        delegate: Rectangle {
                            width: parent.width
                            height: 44
                            radius: Theme.r2
                            color: Theme.bg2

                            Text {
                                x: 12
                                y: Math.round((parent.height - height) / 2)
                                text: modelData.name
                                color: Theme.text0
                                font.pixelSize: Theme.fsBody
                            }
                            Text {
                                x: 160
                                y: Math.round((parent.height - height) / 2)
                                text: modelData.reason + " · " + modelData.time
                                color: Theme.text2
                                font.pixelSize: Theme.fsTiny
                            }
                            Rectangle {
                                anchors.right: parent.right
                                anchors.rightMargin: 10
                                y: Math.round((parent.height - height) / 2)
                                width: 56
                                height: 26
                                radius: Theme.r1
                                color: Theme.bg4
                                Text { anchors.centerIn: parent; text: "解除"; color: Theme.text1; font.pixelSize: Theme.fsTiny }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: if (root.hasNet) net.unban(modelData.id)
                                }
                            }
                        }
                    }
                }

                // ---------------- 日志
                Item {
                    anchors.top: header.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    visible: root.section === "logs"

                    Row {
                        x: 24
                        y: 12
                        spacing: 8
                        Text {
                            y: Math.round((parent.height - height) / 2)
                            text: root.hasNet ? (net.logs.length + " 条") : "未连接"
                            color: Theme.text2
                            font.pixelSize: Theme.fsSmall
                        }
                        Rectangle {
                            width: 56
                            height: 24
                            radius: Theme.r1
                            color: clearMouse.containsMouse ? Theme.bg4 : Theme.bg3
                            Text { anchors.centerIn: parent; text: "清空"; color: Theme.text1; font.pixelSize: Theme.fsTiny }
                            MouseArea {
                                id: clearMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: if (root.hasNet) net.clearLogs()
                            }
                        }
                    }

                    ListView {
                        id: logList
                        anchors.top: parent.top
                        anchors.topMargin: 44
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.leftMargin: 24
                        anchors.rightMargin: 16
                        clip: true
                        model: root.hasNet ? net.logs : []
                        spacing: 1

                        delegate: Text {
                            width: logList.width
                            text: modelData
                            color: Theme.text1
                            font.pixelSize: Theme.fsSmall
                            font.family: "SF Pro Text"
                            elide: Text.ElideRight
                        }

                        onCountChanged: if (count > 0) positionViewAtEnd()
                    }
                }

                // ---------------- 身份组
                Column {
                    anchors.top: header.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 24
                    visible: root.section === "roles"
                    spacing: 10

                    Text {
                        width: parent.width
                        text: "身份组由服务端分配（group_id）：1 / 2 = 管理员，3 = 普通成员。客户端可以申请把某人设为管理员或取消（MSG_SET_ADMIN），但没有创建自定义身份组的协议。"
                        color: Theme.text1
                        font.pixelSize: Theme.fsBody
                        wrapMode: Text.WordWrap
                        lineHeight: 1.35
                    }
                    Text {
                        width: parent.width
                        text: "想改名字/颜色/权限位，需要先在 proto/control.proto 增加身份组消息与服务端实现。"
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }

        // ---------------- toast
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 18
            width: toastText.implicitWidth + 28
            height: 32
            radius: 16
            visible: root.toast.length > 0
            color: Theme.light ? "#e61d1d1f" : "#e62c2c2e"
            Text {
                id: toastText
                anchors.centerIn: parent
                text: root.toast
                color: "#ffffff"
                font.pixelSize: Theme.fsSmall
            }
        }
    }

    FileDialog {
        id: iconDialog
        title: "选择服务器图标"
        nameFilters: ["图片 (*.png *.jpg *.jpeg *.webp *.bmp *.ico)"]
        onAccepted: {
            var p = winCtl.importImage(selectedFile, "server-icon-" + root.hostKey);
            if (p.length > 0) {
                winCtl.settingSet("server-icon/" + root.hostKey, p);
                root.iconVersion += 1;
                root.iconChanged();
                root.notify("服务器图标已更新（仅本机显示）");
            }
        }
    }
}
