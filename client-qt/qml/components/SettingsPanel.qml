import QtQuick
import QtQuick.Dialogs
import "../theme"
import "../i18n"

/// 设置面板：从右侧滑入的浮层。
/// 分组：外观 / 界面 / 音频设备 / 语言 / 关于。
Item {
    id: root

    property bool opened: false
    property bool glassAvailable: typeof appGlassAvailable !== "undefined" && appGlassAvailable

    /// 上传后自增，用于刷新 Image（同路径重新读取）
    property int imageVersion: 0
    readonly property string avatarPath: winCtl.settingGet("profile/avatar", "")
    readonly property string displayLetter: {
        var name = hasNet ? (net.displayName || "guest") : "YG";
        return name.length > 0 ? name.substring(0, 1).toUpperCase() : "?";
    }

    readonly property bool hasNet: typeof net !== "undefined" && typeof net.channels !== "undefined"
    readonly property var inputs: hasNet ? net.inputDevices : []
    readonly property var outputs: hasNet ? net.outputDevices : []

    signal closed()

    /// 关于表格（依赖协议状态与平台信息，状态变化时自动重算）
    readonly property var aboutRows: [
        { "k": I18n.t("client"), "v": "NEVO Qt Client 0.5" },
        { "k": I18n.t("renderer"), "v": "Qt Quick · d3d11" },
        { "k": I18n.t("protocol"), "v": hasNet
                                       ? (net.connected ? net.stateText + " · " + net.displayName
                                                        : I18n.t("notConnected"))
                                       : I18n.t("previewOnly") },
        { "k": I18n.t("platform"), "v": winCtl.platformInfo() }
    ]

    /// 当前设备名在列表里的下标（找不到返回 -1 → 显示“系统默认”）
    function deviceIndex(list, name) {
        for (let i = 0; i < list.length; ++i)
            if (list[i] === name)
                return i;
        return -1;
    }

    anchors.fill: parent
    visible: opacity > 0.01
    opacity: opened ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }
    z: 60

    onOpened: if (opened && hasNet) net.refreshDevices()

    // 遮罩：点击关闭
    Rectangle {
        anchors.fill: parent
        color: Theme.light ? "#20000000" : "#40000000"
        MouseArea {
            anchors.fill: parent
            onClicked: root.closed()
        }
    }

    // 抽屉容器（整体滑入，含投影）
    Item {
        id: drawer
        width: 336
        height: parent.height - 64
        y: 52
        x: root.opened ? parent.width - width - 12 : parent.width + 12
        Behavior on x { NumberAnimation { duration: Theme.animSlow; easing.type: Easing.OutCubic } }

        Rectangle {
            width: drawer.width
            height: drawer.height
            y: 10
            radius: Theme.r4 + 2
            color: Theme.light ? Theme.shadowSoft : "#4d000000"
        }

        Rectangle {
            id: panel
            anchors.fill: parent
            radius: Theme.r4
            color: Theme.bg2
            border.width: 1
            border.color: Theme.line

            Column {
                id: headCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 18

                Item {
                    width: headCol.width
                    height: 24

                    Text {
                        text: I18n.t("settings")
                        color: Theme.text0
                        font.pixelSize: Theme.fsTitle
                        font.weight: Font.DemiBold
                        y: 1
                    }

                    IconButton {
                        anchors.right: parent.right
                        y: -4
                        buttonSize: 26
                        iconSize: 13
                        icon: "close"
                        iconColor: Theme.text1
                        onClicked: root.closed()
                    }
                }

                Rectangle { width: headCol.width; height: 1; color: Theme.lineSoft }
            }

            // 内容可滚动：设备列表较长时不会溢出面板
            Flickable {
                id: scroll
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: headCol.bottom
                anchors.bottom: parent.bottom
                anchors.topMargin: 12
                anchors.bottomMargin: 14
                anchors.leftMargin: 18
                anchors.rightMargin: 10
                clip: true
                contentHeight: col.implicitHeight + 8
                boundsBehavior: Flickable.StopAtBounds

                Column {
                    id: col
                    width: scroll.width
                    spacing: 14

                    // ---- 个人资料（头像上传）
                    Text {
                        text: "个人资料"
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        font.letterSpacing: 0.6
                    }

                    Row {
                        width: col.width
                        spacing: 12

                        Rectangle {
                            width: 46
                            height: 46
                            radius: 23
                            clip: true
                            color: Theme.bg3
                            border.color: Theme.line
                            border.width: 1

                            Image {
                                anchors.fill: parent
                                visible: root.avatarPath.length > 0
                                source: root.avatarPath.length > 0
                        ? (winCtl.localUrl(root.avatarPath) + "?v=" + root.imageVersion) : ""
                                sourceSize.width: 92
                                sourceSize.height: 92
                                fillMode: Image.PreserveAspectCrop
                                cache: false
                                asynchronous: true
                            }

                            Text {
                                anchors.centerIn: parent
                                visible: root.avatarPath.length === 0
                                text: root.displayLetter
                                color: "#ffffff"
                                font.pixelSize: 18
                                font.weight: Font.Medium
                            }
                        }

                        Column {
                            width: parent.width - 58
                            spacing: 6

                            Text {
                                text: hasNet ? ("显示名 " + (net.displayName.length > 0 ? net.displayName : "guest")) : "未连接（本机设置）"
                                color: Theme.text0
                                font.pixelSize: Theme.fsBody
                            }

                            Row {
                                spacing: 8

                                Rectangle {
                                    width: 72
                                    height: 26
                                    radius: Theme.r1
                                    color: pickAvatar.containsMouse ? Theme.bg4 : "transparent"
                                    border.color: Theme.line
                                    border.width: 1

                                    Text {
                                        anchors.centerIn: parent
                                        text: "上传头像"
                                        color: Theme.text0
                                        font.pixelSize: Theme.fsSmall
                                    }

                                    MouseArea {
                                        id: pickAvatar
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: avatarDialog.open()
                                    }
                                }

                                Rectangle {
                                    width: 56
                                    height: 26
                                    radius: Theme.r1
                                    color: clearAvatar.containsMouse ? Theme.hover : "transparent"
                                    border.color: Theme.line
                                    border.width: 1

                                    Text {
                                        anchors.centerIn: parent
                                        text: "移除"
                                        color: Theme.text1
                                        font.pixelSize: Theme.fsSmall
                                    }

                                    MouseArea {
                                        id: clearAvatar
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            winCtl.settingSet("profile/avatar", "");
                                            root.imageVersion += 1;
                                            win.avatarVersion += 1;
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Rectangle { width: col.width; height: 1; color: Theme.lineSoft }


                    // ---- 外观
                    Text {
                        text: I18n.t("appearance")
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        font.letterSpacing: 0.6
                    }

                    Row {
                        width: col.width
                        spacing: 8

                        Repeater {
                            model: [{ label: I18n.t("dark"), dark: true }, { label: I18n.t("light"), dark: false }]

                            Rectangle {
                                width: (col.width - 8) / 2
                                height: 34
                                radius: Theme.r2
                                color: (modelData.dark === !Theme.light)
                                       ? Theme.accentDim
                                       : (mouse.containsMouse ? Theme.hover : "transparent")
                                border.width: 1
                                border.color: (modelData.dark === !Theme.light) ? Theme.accent : Theme.line

                                Behavior on color { ColorAnimation { duration: Theme.animFast } }

                                Text {
                                    anchors.centerIn: parent
                                    text: modelData.label
                                    color: (modelData.dark === !Theme.light) ? Theme.accent : Theme.text1
                                    font.pixelSize: Theme.fsMeta
                                }

                                MouseArea {
                                    id: mouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: Theme.light = !modelData.dark
                                }
                            }
                        }
                    }

                    // ---- 界面
                    Text {
                        text: I18n.t("interface")
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        font.letterSpacing: 0.6
                    }

                    SwitchRow {
                        width: col.width
                        title: I18n.t("glass")
                        subtitle: root.glassAvailable ? I18n.t("glassOn") : I18n.t("glassOff")
                        checked: Theme.glass
                        enabled: root.glassAvailable
                        onToggled: function (on) {
                            Theme.glass = on;
                            winCtl.setBackdrop(on);
                        }
                    }

                    SwitchRow {
                        width: col.width
                        title: I18n.t("motion")
                        subtitle: I18n.t("motionSub")
                        checked: Theme.motion
                        onToggled: function (on) { Theme.motion = on; }
                    }

                    SwitchRow {
                        width: col.width
                        title: I18n.t("members")
                        subtitle: I18n.t("membersSub")
                        checked: win.membersOn
                        onToggled: function (on) { win.membersOn = on; }
                    }

                    Rectangle { width: col.width; height: 1; color: Theme.lineSoft }

                    // ---- 音频
                    Text {
                        text: I18n.t("audio")
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        font.letterSpacing: 0.6
                    }

                    Text {
                        width: col.width
                        text: I18n.t("inputDevice")
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                    }

                    Dropdown {
                        width: col.width
                        items: root.inputs
                        index: root.deviceIndex(root.inputs, root.hasNet ? net.currentInputDevice : "")
                        placeholder: root.hasNet && root.inputs.length > 0
                                     ? net.currentInputDevice.length > 0 ? net.currentInputDevice : I18n.t("systemDefault")
                                     : I18n.t("systemDefault")
                        onActivated: function (idx) {
                            if (!root.hasNet || idx < 0 || idx >= root.inputs.length) return;
                            net.selectInputDevice(root.inputs[idx]);
                            net.refreshDevices();
                        }
                    }

                    Text {
                        width: col.width
                        text: I18n.t("outputDevice")
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                    }

                    Dropdown {
                        width: col.width
                        items: root.outputs
                        index: root.deviceIndex(root.outputs, root.hasNet ? net.currentOutputDevice : "")
                        placeholder: root.hasNet && root.outputs.length > 0
                                     ? net.currentOutputDevice.length > 0 ? net.currentOutputDevice : I18n.t("systemDefault")
                                     : I18n.t("systemDefault")
                        onActivated: function (idx) {
                            if (!root.hasNet || idx < 0 || idx >= root.outputs.length) return;
                            net.selectOutputDevice(root.outputs[idx]);
                            net.refreshDevices();
                        }
                    }

                    // 麦克风电平 + 重新扫描
                    Item {
                        width: col.width
                        height: 30

                        Text {
                            text: I18n.t("micLevel")
                            color: Theme.text2
                            font.pixelSize: Theme.fsSmall
                            y: 4
                        }

                        Rectangle {
                            id: levelTrack
                            x: 96
                            width: parent.width - 96 - 92
                            height: 6
                            radius: 3
                            y: 7
                            color: Theme.bg4

                            Rectangle {
                                width: Math.max(0, Math.min(1, root.hasNet ? net.inputLevel : 0)) * levelTrack.width
                                height: parent.height
                                radius: parent.radius
                                color: root.hasNet && net.selfSpeaking ? Theme.green : Theme.accent
                                Behavior on width { NumberAnimation { duration: 60 } }
                            }
                        }

                        Rectangle {
                            anchors.right: parent.right
                            width: 84
                            height: 24
                            radius: Theme.r1
                            color: rescanHover.containsMouse ? Theme.hover : "transparent"
                            border.width: 1
                            border.color: Theme.line

                            Text {
                                anchors.centerIn: parent
                                text: I18n.t("rescan")
                                color: Theme.text1
                                font.pixelSize: Theme.fsSmall
                            }

                            MouseArea {
                                id: rescanHover
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: if (root.hasNet) net.refreshDevices()
                            }
                        }
                    }

                    Rectangle { width: col.width; height: 1; color: Theme.lineSoft }

                    // ---- 语言
                    Text {
                        text: I18n.t("language")
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        font.letterSpacing: 0.6
                    }

                    Dropdown {
                        width: col.width
                        items: ["中文", "English"]
                        index: I18n.lang === "zh" ? 0 : 1
                        placeholder: I18n.lang === "zh" ? "中文" : "English"
                        onActivated: function (idx) { I18n.setLang(idx === 0 ? "zh" : "en") }
                    }

                    Rectangle { width: col.width; height: 1; color: Theme.lineSoft }

                    // ---- 关于
                    Text {
                        text: I18n.t("about")
                        color: Theme.text2
                        font.pixelSize: Theme.fsSmall
                        font.letterSpacing: 0.6
                    }

                    Column {
                        width: col.width
                        spacing: 4

                        Repeater {
                            model: root.aboutRows

                            Row {
                                width: col.width
                                spacing: 8

                                Text {
                                    text: modelData.k
                                    width: 68
                                    color: Theme.text2
                                    font.pixelSize: Theme.fsSmall
                                }

                                Text {
                                    text: modelData.v
                                    width: parent.width - 76
                                    color: Theme.text1
                                    font.pixelSize: Theme.fsSmall
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: avatarDialog
        title: "选择头像图片"
        nameFilters: ["图片 (*.png *.jpg *.jpeg *.webp *.bmp)"]
        onAccepted: {
            var p = winCtl.importImage(selectedFile, "user-avatar");
            if (p.length > 0) {
                winCtl.settingSet("profile/avatar", p);
                root.imageVersion += 1;
                win.avatarVersion += 1;
            }
        }
    }

}
