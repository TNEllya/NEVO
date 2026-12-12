import QtQuick
import "../theme"

/// 带标题的输入行（添加服务器对话框用）。
Item {
    id: root

    property string label: ""
    property string text: ""
    property string placeholder: ""
    property bool password: false

    /// 用户编辑后回调（单向：控件不反写 root.text，避免绑定回环）
    signal edited(string value)

    implicitHeight: 54

    Text {
        id: caption
        text: root.label
        color: Theme.text2
        font.pixelSize: Theme.fsSmall
        y: 0
    }

    Rectangle {
        y: 20
        width: parent.width
        height: 32
        radius: Theme.r2
        color: Theme.bg3
        border.width: 1
        border.color: input.activeFocus ? Theme.accent : Theme.line
        Behavior on border.color { ColorAnimation { duration: Theme.animFast } }

        TextInput {
            id: input
            anchors.fill: parent
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            verticalAlignment: TextInput.AlignVCenter
            color: Theme.text0
            font.pixelSize: Theme.fsMeta
            selectionColor: Theme.accent
            selectedTextColor: "#ffffff"
            echoMode: root.password ? TextInput.Password : TextInput.Normal
            selectByMouse: true
            clip: true
            onTextChanged: root.edited(text)

            Component.onCompleted: input.text = root.text

            Text {
                visible: input.text.length === 0
                text: root.placeholder
                color: Theme.text2
                font: input.font
                y: Math.round((parent.height - height) / 2)
            }
        }
    }
}
