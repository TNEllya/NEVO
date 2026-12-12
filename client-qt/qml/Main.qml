import QtQuick
import QtQuick.Window
import QtQuick.Dialogs
import "theme"
import "components"
import "i18n"

/// NEVO Qt 客户端 — 前端模板
/// 布局：标题栏 / 服务器轨道 / 频道栏 / 聊天区 / 成员栏，无 QtQuick.Controls 依赖。
Window {
    id: win

    // 玻璃态：窗口底色透明，侧栏/标题栏的半透明区域由 DWM Acrylic 填充
    color: Theme.glass ? "transparent" : Theme.bg1

    width: 1180
    height: 760
    minimumWidth: 960
    minimumHeight: 620
    visible: true
    title: "NEVO"
    flags: Qt.Window | Qt.FramelessWindowHint

    readonly property bool voiceOn: typeof appVoiceVisible === "undefined" ? true : appVoiceVisible
    property bool membersOn: typeof appMembersVisible === "undefined" ? true : appMembersVisible

    // --- 协议层（NetSession）可用性：无协议层时列表保持为空（测试版已删除 mock 数据源） ---
    readonly property bool hasNet: typeof net !== "undefined" && typeof net.channels !== "undefined"
    readonly property bool live: hasNet && net.connected
    // 本机记住的服务器（netsession 的 knownServers）；启动不再自动连接，点它才连
    readonly property var serverList: hasNet ? net.knownServers : []
    property int activeServerIndex: -1
    property bool showConnect: false
    property bool showSettings: typeof appShowSettings === "undefined" ? false : appShowSettings
    property bool showShare: typeof appShowShare === "undefined" ? false : appShowShare
    property bool showAddServer: typeof appShowAddServer === "undefined" ? false : appShowAddServer
    property bool showEmoji: typeof appShowEmoji === "undefined" ? false : appShowEmoji
    property bool showAdmin: typeof appShowAdmin === "undefined" ? false : appShowAdmin
    property bool showSearch: typeof appShowSearch === "undefined" ? false : appShowSearch
    property bool showChannelSettings: typeof appShowChannelSettings === "undefined" ? false : appShowChannelSettings
    property bool showChannelMenu: false
    property int menuChannelIndex: -1
    property int menuChannelId: 0
    property string menuChannelName: ""
    property real menuX: 0
    property real menuY: 0
    /// 上传头像/图标后自增，驱动 Image 重新读取同一路径
    property int avatarVersion: 0
    /// 当前频道的本机标记（数组，元素 {id, author, time, body}）

    /// 本机头像路径
    readonly property string avatarPath: winCtl.settingGet("profile/avatar", "")

    /// 当前显示中的频道 id（已进频道优先用服务端 id，否则用列表里选中的那条）
    function currentChannelId() {
        if (win.hasNet && net.activeChannelId > 0)
            return net.activeChannelId;
        var list = win.channelData;
        if (win.activeChannel >= 0 && win.activeChannel < list.length)
            return list[win.activeChannel].id;
        return 0;
    }

    function serverIconFor(host) {
        var key = "server-icon/" + (host && host.length > 0 ? host : "default");
        var raw = winCtl.settingGet(key, "");
        return raw.length > 0 ? winCtl.localUrl(raw) : "";
    }

    /// 当前频道的标记键

    // 提醒级别：all / mention / off，存 settings，无协议支持


    // Ctrl+F 打开聊天搜索（标题栏那个搜索框只是入口）
    Shortcut {
        sequence: "Ctrl+F"
        onActivated: win.showSearch = true
    }
    property bool wasInChannel: false

    /// 频道切换：dir=1 从右滑入（进入更靠后的频道）、-1 从左滑入、0 只淡入


    /// 频道设置：标题、箭头、齿轮三处都走这里，避免各处各写一遍
    /// 自检：从 C++ 侧触发与点击完全相同的路径
    function uiOpenChannelMenu() {
        var idx = win.activeChannel >= 0 ? win.activeChannel : 0
        var row = win.channelData.length > idx ? win.channelData[idx] : null
        console.log("uiOpenChannelMenu idx=", idx, "row=", row ? row.name : "null")
        if (row) win.openChannelMenu(idx, row, 120, 150)
    }

    function uiPaste() {
        if (winCtl.clipboardHasImage()) {
            var label = winCtl.pasteClipboardImage();
            console.log("uiPaste:", label);
            if (label.length > 0) composerItem.setAttachment(label);
        } else {
            console.log("uiPaste: clipboard has no image");
        }
    }

    function uiAdminAuth(password) {
        console.log("uiAdminAuth, len=", String(password).length);
        if (win.hasNet)
            net.authenticateAdmin(String(password));
    }

    function uiSetQuality(khz) {
        console.log("uiSetQuality:", khz, "channel=", win.currentChannelId());
        if (win.hasNet)
            net.setChannelQuality(win.currentChannelId(), Math.round(khz) * 1000);
    }

    function uiOpenChannelSettings() {
        console.log("uiOpenChannelSettings invoked");
        win.openChannelSettings(win.currentChannelId());
    }


    function openChannelMenu(index, item, x, y) {
        win.menuChannelIndex = index;
        win.menuChannelId = (item && item.id) ? item.id : 0;
        win.menuChannelName = (item && item.name) ? item.name : "";
        win.menuX = x;
        win.menuY = y;
        win.showChannelMenu = true;
    }

    function openChannelSettings(targetId, section, name) {
        var id = (targetId === undefined || targetId === null) ? 0 : targetId;
        if (id <= 0 && win.hasNet)
            id = win.currentChannelId();
        if (section !== undefined && section !== null && section.length > 0)
            channelSettings.section = section;
        channelSettings.targetChannelId = id;
        channelSettings.channelNameOverride = (name === undefined || name === null) ? "" : name;
        channelSettings.parentId = (section === "create") ? id : 0;
        win.showChannelSettings = true;
        channelSettings.open();
    }


    function fadeMessages(dir) {
        msgShift.x = (dir === undefined ? 0 : dir) * 18;
        msgSlide.restart();
        msgFade.restart();
    }

    property int lastChannelIndex: -1

    // 进出频道的音效只在一个地方判定，避免「启动自动进频道」和「切频道」重复出声
    property bool soundInChannel: false
    property int soundChannelId: -1

    function syncVoiceSound() {
        if (!win.hasNet) {
            win.soundInChannel = false;
            win.soundChannelId = -1;
            return;
        }
        const now = net.inChannel;
        const id = net.activeChannelId;
        if (now && !win.soundInChannel) {
            winCtl.playSound("join");
        } else if (!now && win.soundInChannel) {
            winCtl.playSound("leave");
        } else if (now && win.soundInChannel && win.soundChannelId > 0 && id !== win.soundChannelId) {
            // 语音中直接换频道：服务端只改当前频道、inChannel 一直是 true，这里只补一声「加入」
            switchSoundTimer.restart();
        }
        win.soundInChannel = now;
        if (now) win.soundChannelId = id;
    }

    Timer {
        id: switchSoundTimer
        interval: 170
        onTriggered: winCtl.playSound("join")
    }

    Connections {
        target: win
        function onActiveChannelChanged() { win.fadeMessages(0); }
    }

    Connections {
        target: win.hasNet ? net : null
        function onActiveChannelChanged() {
            win.fadeMessages(0);
            var found = -1;
            for (var i = 0; i < win.channelData.length; ++i) {
                if (win.channelData[i].id === net.activeChannelId) {
                    found = i;
                    break;
                }
            }
            win.activeChannel = found;
            win.syncVoiceSound();
        }
        function onStateChanged() {
            win.syncVoiceSound();
            // 连上后把服务器栏的高亮对齐到 host 匹配的那台（--auto 或从列表点选都适用）
            if (win.live && win.serverList.length > 0) {
                for (var i = 0; i < win.serverList.length; ++i) {
                    if (win.serverList[i].host === net.hostName) {
                        win.activeServerIndex = i;
                        break;
                    }
                }
            }
        }
    }

    // 连接面板的输入框引用（Repeater 里按 key 回填）
    property var fieldHost: null
    property var fieldPort: null
    property var fieldUser: null
    property var fieldPassword: null

    property int activeChannel: 1

    /// 自检入口：等价于点服务器栏里的第 idx 个服务器（走 connectSaved 同一条路径）
    function uiPickServer(idx) {
        if (idx < 0 || idx >= win.serverList.length)
            return;
        var s = win.serverList[idx];
        win.activeServerIndex = idx;
        net.connectSaved(s.host, s.port, s.user);
    }

    /// 自检入口：开→关→再开搜索面板，验证关闭后还能第二次打开（绑定没被面板内部改坏）
    function uiSearchCycle() {
        win.showSearch = true
        searchCycleTimer.step = 0
        searchCycleTimer.restart()
    }

    Timer {
        id: searchCycleTimer
        interval: 700
        repeat: true
        property int step: 0
        onTriggered: {
            step++
            if (step === 1) {
                win.showSearch = false
            } else if (step === 2) {
                win.showSearch = true
            } else {
                stop()
            }
        }
    }

    /// 自动化/自检入口：模拟用户在输入框输入并回车（走 Composer 的真实提交信号）
    /// 由 --attach 调用：把文件标签挂到输入框
    function uiAttach(label) {
        composerItem.setAttachment(label);
    }

    function uiSend(text) {
        composerItem.sendNow(text);
    }

    // 测试版：只信服务端下发的数据，空就是空，避免显示并不存在的成员/消息
    property var channelData: hasNet ? net.channels : []
    property var messageData: hasNet ? net.messages : []
    property var memberData: hasNet ? net.memberRows : []

    property int memberCount: {
        if (!live)
            return 0;
        let n = 0;
        for (let i = 0; i < net.memberRows.length; ++i)
            if (net.memberRows[i].type !== "header")
                ++n;
        return n;
    }

    property string serverLabel: hasNet ? net.serverTitle : "NEVO 服务器"
    property string channelName: {
        if (live && net.activeChannelName !== "")
            return net.activeChannelName;
        return live ? "未加入频道" : "未连接";
    }
    property string channelTopic: {
        if (!hasNet)
            return "";
        if (!net.connected)
            return net.stateText + " · 点此连接";
        if (!net.inChannel)
            return "未加入 · 点频道行加入";
        if (net.latency < 0)
            return "已连接";
        return (net.latency <= 1 ? "<1 ms" : net.latency + " ms") + " · 已连接";
    }
    property string presenceText: {
        if (!hasNet)
            return "UI 模板 · 未接协议层";
        if (!net.connected)
            return net.stateText + " · 点此连接";
        if (net.latency < 0)
            return net.stateText;
        return net.stateText + " · " + (net.latency <= 1 ? "<1 ms" : net.latency + " ms");
    }

    Rectangle {
        id: frame
        anchors.fill: parent
        color: Theme.bg1
        border.width: 1
        border.color: Theme.line
        clip: true

        // ============================================================ 标题栏
        Rectangle {
            id: titleBar
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 44
            color: Theme.titleBarColor

            // 底部细分隔：标题栏与内容分层
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: Theme.lineSoft
            }

            MouseArea {
                anchors.fill: parent
                onPressed: winCtl.startDrag()
                onDoubleClicked: winCtl.animatedToggleMaximize()
            }

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 14
                y: Math.round((parent.height - height) / 2)
                spacing: 10

                Rectangle {
                    width: 20
                    height: 20
                    radius: 5
                    color: Theme.accent

                    Row {
                        anchors.centerIn: parent
                        spacing: 2.2

                        Repeater {
                            model: [6, 10, 8]
                            Rectangle {
                                width: 2.2
                                radius: 1.1
                                height: modelData
                                color: Theme.text0
                                y: Math.round((parent.height - height) / 2)
                            }
                        }
                    }
                }

                Text {
                    text: "NEVO"
                    color: Theme.text0
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    font.letterSpacing: 2.2
                    y: Math.round((parent.height - height) / 2)
                }

            }

            // Windows 风格窗口按钮：贴右上角，无间距，与系统一致
            Row {
                id: windowButtons
                anchors.right: parent.right
                anchors.top: parent.top
                spacing: 0

                WinButton { icon: "minimize"; onClicked: winCtl.animatedMinimize() }
                WinButton { icon: "maximize"; onClicked: winCtl.animatedToggleMaximize() }
                WinButton { icon: "close"; onClicked: win.close() }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.line
            }
        }

        // ============================================================ 主体
        Row {
            id: body
            anchors.top: titleBar.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom

            // ---------------------------------------------------- 服务器轨道
            Rectangle {
                id: rail
                width: 72
                height: body.height
                color: Theme.railColor

                // 右侧分隔：让服务器轨道与侧栏形成两级表面
                Rectangle {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 1
                    color: Theme.lineSoft
                }

                Column {
                    anchors.top: parent.top
                    anchors.topMargin: 12
                    x: Math.round((parent.width - width) / 2)
                    spacing: 8

                    Repeater {
                        model: win.serverList

                        Item {
                            width: 72
                            height: 44

                            ServerButton {
                                anchors.centerIn: parent
                                label: modelData.label || "?"
                                iconSource: win.serverIconFor(modelData.host)
                                iconVersion: win.avatarVersion
                                /// 同主机多份历史记录时靠配色区分（首字母可能相同）
                                tintOverride: [
                                    ["#0a84ff", "#5e5ce6"],
                                    ["#ff9f0a", "#ff453a"],
                                    ["#30d158", "#30b0c7"],
                                    ["#bf5af2", "#ff375f"]
                                ][index % 4]
                                unread: 0
                                active: win.activeServerIndex === index && win.live
                                onClicked: {
                                    win.showEmoji = false
                                    win.showAddServer = false
                                    win.activeServerIndex = index
                                    net.connectSaved(modelData.host, modelData.port, modelData.user)
                                }
                            }
                        }
                    }

                    Item {
                        width: 72
                        height: 12

                        Rectangle {
                            anchors.centerIn: parent
                            width: 26
                            height: 1
                            color: Theme.line
                        }
                    }

                    Item {
                        width: 72
                        height: 44

                        ServerButton {
                            anchors.centerIn: parent
                            addButton: true
                            onClicked: { win.showEmoji = false; win.showAddServer = true }
                        }
                    }
                }

                // 整个应用的设置入口只在服务器栏最下方（其余位置的齿轮已删除）
                IconButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 10
                    icon: "settings"
                    iconSize: 18
                    buttonSize: 34
                    tip: I18n.t("settingsTip")
                    onClicked: win.showSettings = true
                }
            }

            // ---------------------------------------------------- 频道栏
            Rectangle {
                id: channelPanel
                width: 236
                height: body.height
                color: Theme.sidebarColor

                Rectangle {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 1
                    color: Theme.lineSoft
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: Theme.glassLine
                    opacity: 0.5
                }

                Item {
                    id: chHeader
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 52

                    Column {
                        anchors.left: parent.left
                        anchors.leftMargin: 16
                        y: Math.round((parent.height - height) / 2)
                        spacing: 3

                        Row {
                            spacing: 5

                            Text {
                                text: win.serverLabel
                                color: Theme.text0
                                font.pixelSize: 13
                                font.weight: Font.Medium
                            }

                            Icon {
                                name: "chevron-down"
                                size: 14
                                color: Theme.text2
                                y: Math.round((parent.height - height) / 2)
                            }
                        }

                        Text {
                            text: win.presenceText
                            color: win.live ? Theme.green : Theme.text2
                            font.pixelSize: Theme.fsTiny
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.showConnect = !win.showConnect
                    }

                    IconButton {
                        icon: "settings"
                        iconSize: 15
                        buttonSize: 26
                        anchors.right: parent.right
                        anchors.rightMargin: 6
                        y: Math.round((parent.height - height) / 2)
                        tip: "域设置"
                        onClicked: {
                            win.showConnect = false;
                            win.showAdmin = true;
                        }
                    }

                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: 1
                        color: Theme.lineSoft
                    }
                }

                Text {
                    visible: win.channelData.length === 0
                    anchors.top: chFlick.top
                    anchors.topMargin: 26
                    anchors.horizontalCenter: chFlick.horizontalCenter
                    text: win.live ? "没有可见频道" : "未连接服务器"
                    color: Theme.text2
                    font.pixelSize: Theme.fsSmall
                }

                Flickable {
                    id: chFlick
                    anchors.top: chHeader.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: sidebarVoice.visible ? sidebarVoice.top : userCard.top
                    anchors.topMargin: 6
                    contentHeight: chColumn.height + 12
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    Column {
                        id: chColumn
                        width: chFlick.width
                        spacing: 1

                        Repeater {
                            model: win.channelData

                            Item {
                                id: chItem
                                width: chColumn.width
                                height: modelData.kind === "category" ? categoryRow.height : channelRow.height

                                Item {
                                    id: categoryRow
                                    visible: modelData.kind === "category"
                                    width: parent.width
                                    height: 24

                                    Row {
                                        anchors.left: parent.left
                                        anchors.leftMargin: 15
                                        anchors.bottom: parent.bottom
                                        anchors.bottomMargin: 3
                                        spacing: 3

                                        Icon {
                                            name: "caret-down"
                                            size: 12
                                            weight: 1.7
                                            color: Theme.text2
                                            y: Math.round((parent.height - height) / 2)
                                        }

                                        Text {
                                            text: modelData.name.toUpperCase()
                                            color: Theme.text2
                                            font.pixelSize: 11
                                            font.weight: Font.Medium
                                            font.letterSpacing: 0.8
                                            y: Math.round((parent.height - height) / 2)
                                        }
                                    }
                                }

                                ChannelRow {
                                    id: channelRow
                                    visible: modelData.kind !== "category"
                                    anchors.fill: parent
                                    kind: modelData.kind
                                    name: modelData.name
                                    unread: modelData.unread || 0
                                    locked: modelData.locked || false
                                    voiceUsers: modelData.voiceUsers || 0
                                    voiceNames: modelData.voiceNames || []
                                    muted: false
                                    active: win.live ? modelData.id === net.activeChannelId
                                                     : index === win.activeChannel

                                    onClicked: {
                                        if (Qt.application.arguments.indexOf("--debug") >= 0)
                                            console.log("channel click", modelData.name, modelData.id);
                                        if (modelData.kind === "category")
                                            return;
                                        // 单击只选中（预览频道），加入要双击
                                        win.activeChannel = index;
                                        var dir = win.lastChannelIndex < 0 ? 0
                                                : (index > win.lastChannelIndex ? 1 : -1);
                                        win.lastChannelIndex = index;
                                        win.fadeMessages(dir);
                                    }

                                    onDoubleClicked: {
                                        if (Qt.application.arguments.indexOf("--debug") >= 0)
                                            console.log("channel double-click", modelData.name, modelData.id);
                                        if (modelData.kind === "category")
                                            return;
                                        win.activeChannel = index;
                                        if (win.hasNet && net.connected)
                                            net.openChannel(modelData.id);
                                    }

                                    onContextMenuRequested: function (lx, ly) {
                                        if (modelData.kind === "category")
                                            return;
                                        var p = channelRow.mapToItem(null, lx, ly);
                                        win.openChannelMenu(index, modelData, p.x, p.y);
                                    }
                                }
                            }
                        }
                    }
                }

                SidebarVoiceCard {
                    id: sidebarVoice
                    visible: win.voiceOn && (!win.hasNet || net.inChannel)
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: userCard.top
                    height: visible ? 78 : 0
                    channelName: win.channelName
                    connected: win.hasNet ? net.inChannel : true
                    level: win.hasNet ? net.inputLevel : 0
                    speaking: win.hasNet ? net.selfSpeaking : false
                    latencyMs: win.hasNet ? net.latency : -1
                    muted: win.hasNet ? net.muted : false
                    deafened: win.hasNet ? net.deafened : false
                    onHangupRequested: if (win.hasNet) net.leaveChannelNow()
                    onShareRequested: win.showShare = true
                    onMuteToggled: if (win.hasNet) net.setMuted(!net.muted)
                    onDeafenToggled: if (win.hasNet) net.setDeafened(!net.deafened)
                }

                Rectangle {
                    id: userCard
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 56
                    color: Theme.bg0

                    Rectangle {
                        anchors.top: parent.top
                        width: parent.width
                        height: 1
                        color: Theme.line
                    }

                    Row {
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        y: Math.round((parent.height - height) / 2)
                        spacing: 9

                        Item {
                            width: 32
                            height: 32

                            Avatar {
                                size: 32
                                name: win.hasNet ? (net.displayName || "guest") : "YG"
                                showStatus: true
                                ringColor: Theme.bg0
                                speaking: win.hasNet && net.selfSpeaking
                            }

                            Rectangle {
                                anchors.fill: parent
                                radius: 16
                                clip: true
                                visible: win.avatarPath.length > 0
                                color: "transparent"

                                Image {
                                    anchors.fill: parent
                                    source: win.avatarPath.length > 0
                            ? (winCtl.localUrl(win.avatarPath) + "?v=" + win.avatarVersion) : ""
                                    sourceSize.width: 64
                                    sourceSize.height: 64
                                    fillMode: Image.PreserveAspectCrop
                                    cache: false
                                    asynchronous: true
                                }
                            }
                        }

                        Column {
                            spacing: 1
                            y: Math.round((parent.height - height) / 2)

                            Text {
                                text: win.hasNet ? (net.displayName || "guest") : "YG"
                                color: Theme.text0
                                font.pixelSize: 12
                                font.weight: Font.Medium
                            }

                            Text {
                                text: win.live ? net.stateText : "未连接"
                                color: win.live ? Theme.green : Theme.text2
                                font.pixelSize: Theme.fsTiny
                            }
                        }
                    }

                }

                Rectangle {
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.right: parent.right
                    width: 1
                    color: Theme.line
                }
            }

            // ---------------------------------------------------- 聊天区
            Item {
                id: mainArea
                width: body.width - rail.width - channelPanel.width - members.width
                height: body.height

                // 顶部频道头
                Rectangle {
                    id: chatHeader
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 48
                    color: Theme.bg1

                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: 1
                        color: Theme.lineSoft
                    }

                    Row {
                        anchors.left: parent.left
                        anchors.leftMargin: 20
                        y: Math.round((parent.height - height) / 2)
                        spacing: 9

                        Icon {
                            name: "hash"
                            size: 17
                            weight: 1.7
                            color: Theme.text1
                            y: Math.round((parent.height - height) / 2)
                        }

                        Text {
                            id: channelTitle
                            text: win.channelName
                            color: channelTitleHover.containsMouse ? Theme.accent : Theme.text0
                            font.pixelSize: Theme.fsH1
                            font.weight: Font.DemiBold
                            y: Math.round((parent.height - height) / 2)
                            Behavior on color { ColorAnimation { duration: Theme.animFast } }

                            MouseArea {
                                id: channelTitleHover
                                anchors.fill: parent
                                anchors.margins: -4
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    win.openChannelSettings(win.currentChannelId())
                                }
                            }
                        }

                        IconButton {
                            icon: "chevron-down"
                            iconSize: 12
                            buttonSize: 20
                            tip: "频道设置"
                            onClicked: win.openChannelSettings(win.currentChannelId())
                        }

                        IconButton {
                            icon: "settings"
                            iconSize: 13
                            buttonSize: 22
                            tip: "频道设置"
                            onClicked: win.openChannelSettings(win.currentChannelId())
                        }

                        Rectangle {
                            width: 1
                            height: 16
                            color: Theme.line
                            y: Math.round((parent.height - height) / 2)
                        }

                        Text {
                            text: win.channelTopic
                            color: Theme.text1
                            font.pixelSize: Theme.fsSmall
                            y: Math.round((parent.height - height) / 2)
                        }
                    }

                    Row {
                        anchors.right: parent.right
                        anchors.rightMargin: 12
                        y: Math.round((parent.height - height) / 2)
                        spacing: 2

                        IconButton {
                            icon: "users"
                            iconSize: 18
                            buttonSize: 30
                            selected: win.membersOn
                            onClicked: win.membersOn = !win.membersOn
                        }

                        Item {
                            width: 6
                            height: 1
                        }

                        Rectangle {
                            id: searchBox
                            width: 176
                            height: 26
                            radius: Theme.r2
                            color: searchHover.containsMouse ? Theme.bg4 : Theme.bg3
                            y: Math.round((parent.height - height) / 2)
                            Behavior on color { ColorAnimation { duration: Theme.animFast } }

                            Row {
                                anchors.left: parent.left
                                anchors.leftMargin: 9
                                y: Math.round((parent.height - height) / 2)
                                spacing: 7

                                Icon { name: "search"; size: 14; color: Theme.text2 }
                                Text {
                                    text: "搜索"
                                    color: Theme.text2
                                    font.pixelSize: Theme.fsSmall
                                    font.family: Theme.fontFamily
                                    y: Math.round((parent.height - height) / 2 - 0.5)
                                }
                                Text {
                                    text: "Ctrl+F"
                                    color: Theme.text2
                                    font.pixelSize: Theme.fsTiny
                                    font.family: Theme.fontFamily
                                    opacity: 0.65
                                    y: Math.round((parent.height - height) / 2)
                                }
                            }

                            MouseArea {
                                id: searchHover
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: win.showSearch = true
                            }
                        }
                    }

                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: 1
                        color: Theme.line
                    }
                }

                // 消息列表
                Flickable {
                    id: msgFlick
                    // 切换频道：内容横向滑入 + 淡入（一次性动画，跑完即停）
                    transform: Translate { id: msgShift }

                    NumberAnimation {
                        id: msgSlide
                        target: msgShift
                        property: "x"
                        to: 0
                        duration: 210
                        easing.type: Easing.OutCubic
                    }

                    NumberAnimation {
                        id: msgFade
                        target: msgFlick
                        property: "opacity"
                        from: 0.35
                        to: 1.0
                        duration: 170
                        easing.type: Easing.OutCubic
                    }
                    anchors.top: chatHeader.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: voiceWrap.top
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    contentHeight: Math.max(msgColumn.y + msgColumn.height + 10, height)

                    Component.onCompleted: contentY = Math.max(0, contentHeight - height)

                    Column {
                        id: msgColumn
                        width: msgFlick.width
                        spacing: 0
                        // 内容不足一屏时贴底显示，符合聊天惯例
                        y: Math.max(0, msgFlick.height - msgColumn.height - 10)

                        Item {
                            width: msgColumn.width
                            height: win.messageData.length > 0 ? 34 : 0
                            visible: win.messageData.length > 0

                            Rectangle {
                                anchors.centerIn: parent
                                width: msgColumn.width - 60
                                height: 1
                                color: Theme.lineSoft
                            }

                            Rectangle {
                                anchors.centerIn: parent
                                width: dateLabel.implicitWidth + 18
                                height: 17
                                radius: 9
                                color: Theme.bg1

                                Text {
                                    id: dateLabel
                                    anchors.centerIn: parent
                                    text: "今天"
                                    color: Theme.text2
                                    font.pixelSize: Theme.fsTiny
                                }
                            }
                        }

                        Item {
                            width: msgColumn.width
                            height: win.messageData.length === 0 ? 64 : 0
                            visible: win.messageData.length === 0

                            Text {
                                anchors.centerIn: parent
                                text: win.live ? "还没有消息 · 说点什么吧" : (win.hasNet ? "未连接服务器 · 点左上角连接" : "")
                                color: Theme.text2
                                font.pixelSize: Theme.fsMeta
                            }
                        }

                        Repeater {
                            model: win.messageData

                            MessageRow {
                                width: msgColumn.width
                                height: implicitHeight
                                author: modelData.author
                                avatarName: modelData.author
                                time: modelData.time
                                body: modelData.body
                                bodyHtml: modelData.bodyHtml || ""
                                mine: modelData.mine === true
                                showHeader: modelData.showHeader
                                mentionsMe: modelData.mentionsMe === true
                                authorColor: modelData.authorColor || Theme.text0
                                attachmentName: modelData.attachmentName || ""
                                attachmentSize: modelData.attachmentSize || ""
                                fileName: modelData.fileName || ""
                                fileSize: modelData.fileSize || ""
                            }
                        }

                        Item {
                            width: msgColumn.width
                            height: 32

                            Text {
                                anchors.left: parent.left
                                anchors.leftMargin: 68
                                y: 8
                                text: win.live ? net.typing : ""
                                color: Theme.text2
                                font.pixelSize: Theme.fsTiny
                                font.italic: true
                            }
                        }
                    }
                }

                ScrollThumb {
                    anchors.top: msgFlick.top
                    anchors.bottom: msgFlick.bottom
                    anchors.right: parent.right
                    anchors.rightMargin: 5
                    target: msgFlick
                }

                Item {
                    id: voiceWrap
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: composerWrap.top
                    height: 0
                }

                // 输入区
                // 底部渐隐遮罩：让消息在输入栏上方柔和收束（不拦截鼠标）
                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: composerWrap.top
                    height: 26
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: "transparent" }
                        GradientStop { position: 1.0; color: Theme.bg1 }
                    }
                }

                Item {
                    id: composerWrap
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 68

                    Composer {
                        id: composerItem
                        anchors.fill: parent
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        anchors.topMargin: 6
                        anchors.bottomMargin: 12
                        active: !win.hasNet || net.inChannel
                        placeholder: win.hasNet && !net.inChannel ? "先点左侧频道加入，再发消息"
                                                                  : ("给 #" + win.channelName + " 发消息")
                        onSubmitted: function (text) {
                            if (win.hasNet && net.connected)
                                net.sendMessage(text);
                        }
                        onAttachRequested: fileDialog.open()
                        onEmojiRequested: win.showEmoji = !win.showEmoji
                    }
                }
                EmojiPicker {
                    id: emojiPicker
                    anchors.right: parent.right
                    anchors.rightMargin: 16
                    anchors.bottom: composerWrap.top
                    anchors.bottomMargin: 6
                    opened: win.showEmoji
                    onPicked: function (e) { composerItem.insertText(e) }
                    onClosed: win.showEmoji = false
                }
            }

            // ---------------------------------------------------- 成员栏
            Rectangle {
                id: members
                width: win.membersOn ? 208 : 0
                height: body.height
                color: Theme.bg1
                clip: true

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 1
                    color: Theme.lineSoft
                }

                Behavior on width { NumberAnimation { duration: Theme.animSlow; easing.type: Easing.OutCubic } }

                // 展开/收起时内容跟着滑一小段 + 淡入淡出，收起不会「啪」地一下消失
                opacity: win.membersOn ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.animSlow; easing.type: Easing.OutCubic } }
                transform: Translate {
                    x: win.membersOn ? 0 : 18
                    Behavior on x { NumberAnimation { duration: Theme.animSlow; easing.type: Easing.OutCubic } }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 1
                    color: Theme.line
                }

                Item {
                    id: memHeader
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 48

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 16
                        y: Math.round((parent.height - height) / 2)
                        text: "成员 " + win.memberCount
                        color: Theme.text1
                        font.pixelSize: Theme.fsSmall
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.3
                    }

                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: 1
                        color: Theme.line
                    }
                }

                Flickable {
                    id: memFlick
                    anchors.top: memHeader.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.topMargin: 6
                    contentHeight: memColumn.height + 12
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    Column {
                        id: memColumn
                        width: memFlick.width

                        Repeater {
                            model: win.memberData

                            Item {
                                width: memColumn.width
                                height: modelData.type === "header" ? 24 : 38

                                Text {
                                    visible: modelData.type === "header"
                                    anchors.left: parent.left
                                    anchors.leftMargin: 16
                                    anchors.bottom: parent.bottom
                                    anchors.bottomMargin: 3
                                    text: modelData.label || ""
                                    color: Theme.text2
                                    font.pixelSize: 11
                                    font.weight: Font.Medium
                                    font.letterSpacing: 0.8
                                }

                                MemberRow {
                                    visible: modelData.type !== "header"
                                    anchors.fill: parent
                                    name: modelData.name || ""
                                    subtitle: modelData.subtitle || ""
                                    online: modelData.online === true
                                    speaking: modelData.speaking === true
                        muted: modelData.muted || false
                        deafened: modelData.deafened || false
                                    nameColor: modelData.admin === true ? Theme.roleAdmin : Theme.text0
                                }
                            }
                        }
                    }
                }
            }
        }

        // ============================================================ 连接面板
        Item {
            id: connectOverlay
            anchors.fill: parent
            z: 50
            visible: win.showConnect && !win.live

            MouseArea {
                anchors.fill: parent
                onClicked: win.showConnect = false
            }

            // 卡片投影：两层柔和落影，营造 macOS 浮层感
            Rectangle {
                anchors.centerIn: connectCard
                width: connectCard.width
                height: connectCard.height
                y: connectCard.y + 10
                radius: Theme.r4 + 2
                color: Theme.light ? Theme.shadowSoft : "#4d000000"
                opacity: connectCard.opacity
            }

            Rectangle {
                id: connectCard
                anchors.centerIn: parent
                width: 332
                height: cardColumn.implicitHeight + 44
                radius: Theme.r4
                color: Theme.bg2
                border.width: 1
                border.color: Theme.line
                // 出现动画：轻微放大淡入（160 ms，跑完即停）
                opacity: connectOverlay.visible ? 1.0 : 0.0
                scale: connectOverlay.visible ? 1.0 : 0.96
                Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }
                Behavior on scale { NumberAnimation { duration: Theme.animSlow; easing.type: Easing.OutCubic } }

                MouseArea {
                    anchors.fill: parent
                }

                Column {
                    id: cardColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 20
                    anchors.rightMargin: 20
                    anchors.topMargin: 20
                    spacing: 10

                    Text {
                        text: "连接到 NEVO 服务器"
                        color: Theme.text0
                        font.pixelSize: Theme.fsH1
                        font.weight: Font.DemiBold
                    }

                    Text {
                        text: win.hasNet ? "TCP 直连 · 空口令即空密码账号（首次登录自动注册）"
                                        : "当前构建未链接协议层，仅 UI 预览"
                        color: Theme.text2
                        font.pixelSize: Theme.fsTiny
                        wrapMode: Text.WordWrap
                        width: parent.width
                    }

                    Repeater {
                        model: [
                            { label: "地址", value: "192.168.31.39", key: "host" },
                            { label: "端口", value: "24430", key: "port" },
                            { label: "用户名", value: "qt-guest", key: "user" },
                            { label: "口令", value: "", key: "password" }
                        ]

                        Column {
                            width: cardColumn.width
                            spacing: 4

                            Text {
                                text: modelData.label
                                color: Theme.text1
                                font.pixelSize: Theme.fsTiny
                            }

                            Rectangle {
                                width: parent.width
                                height: 32
                                radius: Theme.r2
                                color: Theme.bg3
                                border.width: 1
                                border.color: field.activeFocus ? Theme.accent : Theme.line
                                Behavior on border.color { ColorAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }

                                TextInput {
                                    id: field
                                    anchors.fill: parent
                                    anchors.leftMargin: 9
                                    anchors.rightMargin: 9
                                    verticalAlignment: TextInput.AlignVCenter
                                    color: Theme.text0
                                    font.pixelSize: Theme.fsBody
                                    selectByMouse: true
                                    text: modelData.value
                                    echoMode: modelData.key === "password" ? TextInput.Password : TextInput.Normal
                                    Component.onCompleted: {
                                        if (modelData.key === "host")
                                            win.fieldHost = field;
                                        else if (modelData.key === "port")
                                            win.fieldPort = field;
                                        else if (modelData.key === "user")
                                            win.fieldUser = field;
                                        else
                                            win.fieldPassword = field;
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        visible: win.hasNet && net.errorText !== ""
                        text: win.hasNet ? net.errorText : ""
                        color: Theme.red
                        font.pixelSize: Theme.fsTiny
                        wrapMode: Text.WordWrap
                        width: parent.width
                    }

                    Rectangle {
                        width: parent.width
                        height: 34
                        radius: Theme.r2
                        color: connectMouse.containsMouse ? Qt.lighter(Theme.accent, 1.1) : Theme.accent

                        Text {
                            anchors.centerIn: parent
                            text: win.hasNet ? (net.state === "connecting" ? "连接中…" : "连接") : "未链接协议层"
                            color: "#ffffff"
                            font.pixelSize: Theme.fsBody
                            font.weight: Font.Medium
                        }

                        MouseArea {
                            id: connectMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            enabled: win.hasNet && net.state !== "connecting"
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                net.connectTo(win.fieldHost ? win.fieldHost.text : "192.168.31.39",
                                              win.fieldPort ? parseInt(win.fieldPort.text) : 24430,
                                              win.fieldUser ? win.fieldUser.text : "qt-guest",
                                              win.fieldPassword ? win.fieldPassword.text : "");
                            }
                        }
                    }
                }
            }
        }

        // ============================================================ 无边框缩放热区
        MouseArea {
            width: 5
            height: parent.height - 8
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.topMargin: 4
            cursorShape: Qt.SizeHorCursor
            onPressed: winCtl.startResize(Qt.LeftEdge)
        }
        MouseArea {
            width: 5
            height: parent.height - 8
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: 4
            cursorShape: Qt.SizeHorCursor
            onPressed: winCtl.startResize(Qt.RightEdge)
        }
        MouseArea {
            height: 5
            width: parent.width - 8
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.leftMargin: 4
            cursorShape: Qt.SizeVerCursor
            onPressed: winCtl.startResize(Qt.TopEdge)
        }
        MouseArea {
            height: 5
            width: parent.width - 8
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.leftMargin: 4
            cursorShape: Qt.SizeVerCursor
            onPressed: winCtl.startResize(Qt.BottomEdge)
        }
        MouseArea {
            width: 8
            height: 8
            anchors.left: parent.left
            anchors.top: parent.top
            cursorShape: Qt.SizeFDiagCursor
            onPressed: winCtl.startResize(Qt.TopEdge | Qt.LeftEdge)
        }
        MouseArea {
            width: 8
            height: 8
            anchors.right: parent.right
            anchors.top: parent.top
            cursorShape: Qt.SizeBDiagCursor
            onPressed: winCtl.startResize(Qt.TopEdge | Qt.RightEdge)
        }
        MouseArea {
            width: 8
            height: 8
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            cursorShape: Qt.SizeBDiagCursor
            onPressed: winCtl.startResize(Qt.BottomEdge | Qt.LeftEdge)
        }
        MouseArea {
            width: 8
            height: 8
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            cursorShape: Qt.SizeFDiagCursor
            onPressed: winCtl.startResize(Qt.BottomEdge | Qt.RightEdge)
        }

    // ============================================================ 设置面板
    SettingsPanel {
        id: settingsPanel
        anchors.fill: parent
        opened: win.showSettings
        onClosed: win.showSettings = false
    }

    // ============================================================ 添加服务器
    AddServerDialog {
        id: addServerDialog
        anchors.fill: parent
        opened: win.showAddServer
        onClosed: win.showAddServer = false
    }

    // ============================================================ 服务器设置（内嵌页，不遮标题栏）
    SearchPanel {
        id: searchPanel
        anchors.fill: parent
        opened: win.showSearch
        onClosed: win.showSearch = false
    }

    ServerAdminPage {
        id: adminPage
        anchors.fill: parent
        onIconChanged: win.avatarVersion += 1
        opened: win.showAdmin
        serverHost: {
            if (win.hasNet && net.hostName.length > 0)
                return net.hostName;
            var list = win.hasNet ? net.knownServers : [];
            if (win.activeServerIndex >= 0 && win.activeServerIndex < list.length)
                return list[win.activeServerIndex].host;
            return "";
        }
        onClosed: win.showAdmin = false
    }

    // ============================================================ 已标记（图钉）

    // ============================================================ 频道右键菜单
    ChannelContextMenu {
        id: channelMenu
        anchors.fill: parent
        opened: win.showChannelMenu
        anchorX: win.menuX
        anchorY: win.menuY
        channelName: win.menuChannelName
        canDelete: win.hasNet && net.isAdmin
        onCreateRequested: {
            win.showChannelMenu = false;
            win.openChannelSettings(win.menuChannelId, "create", win.menuChannelName);
        }
        onSettingsRequested: {
            win.showChannelMenu = false;
            win.openChannelSettings(win.menuChannelId, "info", win.menuChannelName);
        }
        onDeleteRequested: {
            win.showChannelMenu = false;
            win.openChannelSettings(win.menuChannelId, "delete", win.menuChannelName);
        }
        onClosed: win.showChannelMenu = false
    }

    // ============================================================ 频道设置
    ChannelSettingsPage {
        id: channelSettings
        channelRows: win.channelData
        anchors.fill: parent
        opened: win.showChannelSettings
        hasNet: win.hasNet
        channelId: win.currentChannelId()
        channelName: win.channelName
        onClosed: win.showChannelSettings = false
    }

    // ============================================================ 屏幕共享
    ScreenSharePage {
        id: sharePage
        anchors.fill: parent
        opened: win.showShare
        onClosed: win.showShare = false
    }

    FileDialog {
        id: fileDialog
        title: "选择要发送的文件"
        onAccepted: composerItem.setAttachment(winCtl.fileLabel(selectedFile))
    }
    }
}
