import QtQuick
import "../theme"
import "../i18n"

/// 消息输入区：圆角输入框、附件/表情入口、发送按钮（有内容时点亮）。
Rectangle {
    id: root

    property string placeholder: I18n.t("sendMessage")
    /// 已选附件（"文件名 · 12.3 KB"）；为空表示没有附件
    property string attachment: ""
    /// 未加入频道时置灰：输入框仍可打字，但提交会被前端拦下并给提示
    property bool active: true
    readonly property bool hasText: input.text.length > 0 || root.attachment.length > 0

    /// 提交（回车或点发送按钮都会触发）
    signal submitted(string text)
    /// 请求打开文件选择器 / 表情面板（由 Main.qml 处理，避免控件依赖 QtQuick.Controls）
    signal attachRequested()
    signal emojiRequested()

    readonly property bool uiDebug: Qt.application.arguments.indexOf("--debug") >= 0

    /// 自动化/自检入口：填入文本并走与用户完全相同的提交流程
    function sendNow(text) {
        input.text = text;
        submit();
    }

    /// 在光标处插入文本（表情）
    function insertText(t) {
        input.insert(input.cursorPosition, t);
        input.forceActiveFocus();
    }

    /// 设置/清除附件标签
    function setAttachment(label) {
        root.attachment = label;
        if (label.length > 0)
            input.forceActiveFocus();
    }

    function submit() {
        if (uiDebug) console.log("composer submit, text=", input.text, "attach=", root.attachment)
        if (!hasText || !root.active)
            return;
        let t = input.text;
        if (root.attachment.length > 0) {
            const line = "\n[文件] " + root.attachment;
            t = t.length > 0 ? t + line : line.substring(1);
        }
        input.text = "";
        root.attachment = "";
        root.submitted(t);
    }

    implicitHeight: 48
    radius: Theme.r4
    color: Theme.bg3
    border.width: 1
    border.color: !root.active ? Theme.line : (input.activeFocus ? Theme.accent : Theme.line)
    Behavior on border.color { ColorAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }

    // 聚焦光晕：焦点在输入框时向外扩一圈强调色，提示「这里可以打字」
    Rectangle {
        anchors.fill: parent
        anchors.margins: -3
        radius: parent.radius + 3
        color: Theme.glow
        opacity: input.activeFocus && root.active ? 1.0 : 0.0
        z: -1
        Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }
    }

    IconButton {
        id: plusBtn
        anchors.left: parent.left
        anchors.leftMargin: 8
        y: Math.round((parent.height - height) / 2)
        icon: "plus-circle"
        iconSize: 19
        buttonSize: 32
        tip: I18n.t("attach")
        onClicked: root.attachRequested()
    }

    // 附件 chip：悬浮在输入框上方，带删附件按钮
    Rectangle {
        id: chip
        visible: root.attachment.length > 0
        x: 10
        y: -36
        width: Math.min(chipRow.implicitWidth + 26, root.width - 20)
        height: 28
        radius: Theme.r2
        color: Theme.bg2
        border.width: 1
        border.color: Theme.line

        Row {
            id: chipRow
            anchors.left: parent.left
            anchors.leftMargin: 9
            y: Math.round((parent.height - height) / 2)
            spacing: 6

            Icon { name: "file"; size: 13; weight: 1.6; color: Theme.accent; y: 1 }

            Text {
                text: root.attachment
                color: Theme.text0
                font.pixelSize: Theme.fsSmall
                width: Math.min(implicitWidth, root.width - 76)
                elide: Text.ElideMiddle
                y: 1
            }
        }

        IconButton {
            anchors.right: parent.right
            anchors.rightMargin: 2
            y: Math.round((parent.height - 20) / 2)
            buttonSize: 20
            iconSize: 9
            icon: "close"
            iconColor: Theme.text2
            onClicked: root.attachment = ""
        }
    }

    TextInput {
        id: input
        anchors.left: plusBtn.right
        anchors.leftMargin: 2
        anchors.right: rightRow.left
        anchors.rightMargin: 6
        y: Math.round((parent.height - height) / 2)
        color: Theme.text0
        font.pixelSize: Theme.fsBody
        selectionColor: Theme.accent
        selectedTextColor: "#ffffff"
        enabled: root.active
        clip: true
        selectByMouse: true
        onAccepted: root.submit()

        Keys.onPressed: function (event) {
            if (event.key === Qt.Key_V && (event.modifiers & Qt.ControlModifier)) {
                if (winCtl.clipboardHasImage()) {
                    var label = winCtl.pasteClipboardImage();
                    if (label.length > 0) {
                        root.setAttachment(label);
                        event.accepted = true;
                    }
                }
            }
        }

        Text {
            visible: input.text.length === 0
            text: root.placeholder
            color: Theme.text2
            font: input.font
            y: Math.round((parent.height - height) / 2)
            anchors.left: parent.left
        }
    }

    Row {
        id: rightRow
        anchors.right: parent.right
        anchors.rightMargin: 8
        y: Math.round((parent.height - height) / 2)
        spacing: 0

        IconButton {
            icon: "emoji"
            iconSize: 18
            buttonSize: 32
            tip: I18n.t("emoji")
            onClicked: root.emojiRequested()
        }

        Rectangle {
            width: 1
            height: 20
            color: Theme.line
            y: Math.round((parent.height - height) / 2)
        }

        IconButton {
            icon: "send"
            iconSize: 18
            buttonSize: 32
            selected: root.hasText && root.active
            iconColor: root.hasText && root.active ? Theme.accent : Theme.text2
            onClicked: root.submit()
        }
    }
}
