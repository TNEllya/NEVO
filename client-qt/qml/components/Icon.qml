import QtQuick
import QtQuick.Shapes

/// 矢量线性图标（24x24 网格，描边风格）。全部内置路径，不依赖图标字体或图片资源。
Item {
    id: root

    property string name: "mic"
    property color color: Theme.text0
    property real size: 20
    property real weight: 1.6

    implicitWidth: size
    implicitHeight: size

    readonly property var glyphs: ({
        "hash": ["M9.7 3.8 7.7 20.2", "M16.3 3.8 14.3 20.2", "M4 8.9h16", "M4 15.1h16"],

        "mic": ["M12 3.6a2.85 2.85 0 0 1 2.85 2.85v4.9a2.85 2.85 0 0 1-5.7 0v-4.9A2.85 2.85 0 0 1 12 3.6z",
                "M6.5 11.2a5.5 5.5 0 0 0 11 0", "M12 16.7v3.6", "M9 20.3h6"],
        "mic-off": ["M9.2 5.4a2.85 2.85 0 0 1 5.6 1.05v3.1", "M14.8 14.1a2.85 2.85 0 0 1-5.6-1.2v-2",
                    "M6.5 11.2a5.5 5.5 0 0 0 8.6 4.7", "M12 16.7v3.6", "M9 20.3h6", "M3.5 3.5 20.5 20.5"],

        "headphones": ["M4.9 14.6v-2.9a7.1 7.1 0 0 1 14.2 0v2.9",
                       "M4.9 13.7h2.3v5.6H4.9z", "M16.8 13.7h2.3v5.6h-2.3z"],
        "headphones-off": ["M4.9 13.4v-2.2a7.1 7.1 0 0 1 14.2 0v2.2",
                           "M4.9 13.4h2.3v5.4H4.9z", "M16.8 13.4h2.3v5.4h-2.3z", "M4.4 5.6 19.6 20.4"],

        "speaker": ["M4.6 9.6h3.1l3.9-3.6v12l-3.9-3.6H4.6z",
                    "M15 9.6a3.4 3.4 0 0 1 0 4.8", "M17.4 7.1a7 7 0 0 1 0 9.8"],

        "settings": ["M3.6 8.6h6.4", "M14.4 8.6h6", "M3.6 15.4h2.8", "M10.8 15.4h9.6",
                     "M12.2 6.6a2 2 0 1 1 0 4a2 2 0 1 1 0-4",
                     "M8.6 13.4a2 2 0 1 1 0 4a2 2 0 1 1 0-4"],

        "search": ["M10.9 4.1a6.7 6.7 0 1 0 0 13.4a6.7 6.7 0 0 0 0-13.4", "M15.7 15.7 20.3 20.3"],
        "plus": ["M12 5v14", "M5 12h14"],
        "plus-circle": ["M12 4.2a7.8 7.8 0 1 0 0 15.6a7.8 7.8 0 0 0 0-15.6", "M12 8.4v7.2", "M8.4 12h7.2"],
        "send": ["M20.8 3.4 3.6 10.3l6 2.3 2.3 6z", "M9.6 12.6 20.8 3.4"],
        "users": ["M9.2 4.2a3.4 3.4 0 1 0 0 6.8a3.4 3.4 0 0 0 0-6.8",
                  "M2.9 19.6a6.3 6.3 0 0 1 12.6 0",
                  "M15.7 5.2a3.1 3.1 0 0 1 0 5.8", "M16.8 14.6a5.4 5.4 0 0 1 4.4 5"],
        "bookmark": ["M7.2 3.8h9.6v16.4l-4.8-3.5-4.8 3.5z"],
        "bell": ["M12 3.8a5.5 5.5 0 0 1 5.5 5.5v3.4l1.7 3.1H4.8l1.7-3.1V9.3A5.5 5.5 0 0 1 12 3.8z",
                 "M9.8 16.6a2.2 2.2 0 0 0 4.4 0"],
        "pin": ["M8.9 3.7h6.2l-.8 5.4 3.5 2.7v1.5h-4.6v6.9h-1.6v-6.9H6.9v-1.5l3.5-2.7z"],
        "emoji": ["M12 3.7a8.3 8.3 0 1 0 0 16.6a8.3 8.3 0 0 0 0-16.6",
                  "M9.1 9.9v0.01", "M14.9 9.9v0.01", "M8.4 14.3a4.2 4.2 0 0 0 7.2 0"],
        "attach": ["M16.9 8.3 9.5 15.7a2.9 2.9 0 0 1-4.1-4.1l7.8-7.8a4.4 4.4 0 0 1 6.2 6.2l-7.5 7.5a2.2 2.2 0 0 1-3.1-3.1l6.7-6.7"],
        "file": ["M7 3.8h6.4l3.6 3.6v12.8H7z", "M13.2 3.8v4h3.8"],
        "screen": ["M3.7 5.4h16.6v11.2H3.7z", "M8.4 20.2h7.2", "M12 16.6v3.6"],
        "logout": ["M14.6 4.4h4.2v15.2h-4.2", "M10.4 8.2 6.6 12l3.8 3.8", "M6.6 12h8.6"],
        "phone-off": ["M6.7 3.6c.7-.7 1.9-.6 2.5.2l1.8 2.5c.5.7.4 1.7-.3 2.3l-.8.7c-.3.25-.4.65-.2 1a8.9 8.9 0 0 0 3.1 3.1c.35.2.75.1 1-.2l.7-.8c.6-.7 1.6-.8 2.3-.3l2.5 1.8c.8.6.9 1.8.2 2.5l-1 1c-.85.85-2.1 1.15-3.25.75-2.4-.8-4.6-2.2-6.5-4.1-1.9-1.9-3.3-4.1-4.1-6.5-.4-1.15-.1-2.4.75-3.25z", "M5 5 19 19"],
        "close": ["M6.5 6.5 17.5 17.5", "M17.5 6.5 6.5 17.5"],
        "minimize": ["M6.5 12h11"],
        "maximize": ["M5.8 5.8h12.4v12.4H5.8z"],
        "chevron-down": ["M7.8 10.1 12 14.3l4.2-4.2"],
        "chevron-right": ["M10.1 7.8 14.3 12l-4.2 4.2"],
        // 分类行折叠箭头：占满 viewBox，避免小尺寸下退化成圆点
        "caret-down": ["M5.2 9.2 12 16l6.8-6.8"],
        "lock": ["M6.8 10.4h10.4v9.4H6.8z", "M9.2 10.4V8a2.8 2.8 0 0 1 5.6 0v2.4"],
        "wave": ["M4 12v-2", "M8 12v-5", "M12 12v-8", "M16 12v-6", "M20 12v-3"]
    })

    readonly property var glyph: glyphs[name] !== undefined ? glyphs[name] : []

    Repeater {
        model: root.glyph
        Item {
            width: 24
            height: 24
            scale: root.size / 24
            transformOrigin: Item.TopLeft

            Shape {
                anchors.fill: parent
                ShapePath {
                    strokeColor: root.color
                    strokeWidth: root.weight * 24 / root.size
                    capStyle: ShapePath.RoundCap
                    joinStyle: ShapePath.RoundJoin
                    fillColor: "transparent"
                    PathSvg { path: modelData }
                }
            }
        }
    }
}
