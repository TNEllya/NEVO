import QtQuick
import "../theme"
import "../i18n"

/// 添加/切换服务器：地址 + 端口 + 用户名 + 口令 → net.connectTo()。
/// 协议层不存在时（纯 UI 构建）只提示不可用。
Item {
    id: root

    property bool opened: false
    property bool hasNet: typeof net !== "undefined" && typeof net.channels !== "undefined"

    property string host: "192.168.31.39"
    property int port: 24430
    property string user: "qt-guest"
    property string password: ""

    signal closed()

    anchors.fill: parent
    visible: opacity > 0.01
    opacity: opened ? 1 : 0
    z: 82
    Behavior on opacity { NumberAnimation { duration: Theme.anim; easing.type: Easing.OutCubic } }

    function open() {
        root.opened = true;
        hostField.forceActiveFocus();
    }

    // 连接成功即收起
    Connections {
        target: root.hasNet ? net : null
        function onStateChanged() {
            if (root.opened && net.connected)
                root.opened = false;
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.light ? "#33000000" : "#66000000"
        MouseArea { anchors.fill: parent; onClicked: root.closed() }
    }

    Rectangle {
        id: card
        width: 392
        height: cardCol.implicitHeight + 40
        anchors.centerIn: parent
        radius: Theme.r4
        color: Theme.bg2
        border.width: 1
        border.color: Theme.line
        scale: root.opened ? 1.0 : 0.96
        Behavior on scale { NumberAnimation { duration: Theme.animSlow; easing.type: Easing.OutCubic } }

        // 落影
        Rectangle {
            anchors.fill: parent
            anchors.topMargin: 12
            radius: parent.radius
            color: Theme.light ? Theme.shadowSoft : "#4d000000"
            z: -1
        }

        Column {
            id: cardCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 20
            spacing: 10

            Item {
                width: cardCol.width
                height: 22

                Text {
                    text: I18n.t("addServer")
                    color: Theme.text0
                    font.pixelSize: Theme.fsH1
                    font.weight: Font.DemiBold
                    y: 1
                }

                IconButton {
                    anchors.right: parent.right
                    y: -5
                    buttonSize: 24
                    iconSize: 12
                    icon: "close"
                    iconColor: Theme.text1
                    onClicked: root.closed()
                }
            }

            LabeledField {
                id: hostField
                width: cardCol.width
                label: I18n.t("address")
                text: root.host
                placeholder: "192.168.31.39"
                onEdited: function (v) { root.host = v }
            }

            LabeledField {
                width: cardCol.width
                label: I18n.t("port")
                text: String(root.port)
                placeholder: "24430"
                onEdited: function (v) { root.port = parseInt(v) || 24430 }
            }

            LabeledField {
                width: cardCol.width
                label: I18n.t("user")
                text: root.user
                placeholder: "qt-guest"
                onEdited: function (v) { root.user = v }
            }

            LabeledField {
                width: cardCol.width
                label: I18n.t("password")
                password: true
                placeholder: "••••"
                onEdited: function (v) { root.password = v }
            }

            Text {
                width: cardCol.width
                visible: text.length > 0
                text: !root.hasNet ? I18n.t("previewOnly")
                                   : (net.connected ? net.stateText + " · " + net.displayName
                                                    : (net.errorText.length > 0 ? net.errorText
                                                                                : (net.state === "connecting"
                                                                                   ? I18n.t("connecting")
                                                                                   : I18n.t("notConnected"))))
                color: (root.hasNet && net.errorText.length > 0) ? Theme.red : Theme.text2
                font.pixelSize: Theme.fsSmall
                elide: Text.ElideRight
            }

            Row {
                width: cardCol.width
                spacing: 8

                Item { width: parent.width - 92 - 92 - 8; height: 1 }

                Rectangle {
                    width: 92
                    height: 32
                    radius: Theme.r2
                    color: cancelHover.containsMouse ? Theme.hover : "transparent"
                    border.width: 1
                    border.color: Theme.line

                    Text {
                        anchors.centerIn: parent
                        text: I18n.t("cancel")
                        color: Theme.text1
                        font.pixelSize: Theme.fsMeta
                    }

                    MouseArea {
                        id: cancelHover
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.closed()
                    }
                }

                Rectangle {
                    width: 92
                    height: 32
                    radius: Theme.r2
                    color: connectHover.containsMouse ? Qt.lighter(Theme.accent, 1.08) : Theme.accent

                    Text {
                        anchors.centerIn: parent
                        text: I18n.t("connect")
                        color: "#ffffff"
                        font.pixelSize: Theme.fsMeta
                        font.weight: Font.Medium
                    }

                    MouseArea {
                        id: connectHover
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            if (root.hasNet)
                                net.connectTo(root.host, root.port, root.user, root.password);
                        }
                    }
                }
            }
        }
    }
}
