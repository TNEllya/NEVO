#!/usr/bin/env python
"""把模板的配色与排版切换到 Apple 系统色 + SF Pro Text / PingFang SC。

一次性脚本：读 UTF-8 / 写 UTF-8（LF），替换硬编码色值、字体族与几处权重。
"""
import os
import re

QML = os.path.join(
    os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
    "qml",
)

GLOBAL = [
    ("font.family: Theme.fontFamily", "font.families: Theme.fontFamilies"),
]

PER_FILE = {
    "Main.qml": [
        ('border.color: "#252d3a"', "border.color: Theme.line"),
        ('color: "#0b0e13"', "color: Theme.bg0"),
        ('ringColor: "#0b0e13"', "ringColor: Theme.bg0"),
        ('color: "#ffffff"', "color: Theme.text0"),
    ],
    "components/Composer.qml": [
        ('"#3a4658"', "Theme.accent"),
        ('selectedTextColor: "#0b0e13"', 'selectedTextColor: "#ffffff"'),
    ],
    "components/VoiceCard.qml": [
        ('border.color: "#232b38"', "border.color: Theme.line"),
        ("color: Theme.bg2", "color: Theme.bg3"),
        ('["#c93f44", "#e5484d"]', "[Qt.darker(Theme.red, 1.12), Theme.red]"),
    ],
    "components/WinButton.qml": [
        ('(root.danger ? "#e5484d" : Theme.hover)', "(root.danger ? Theme.red : Theme.hover)"),
    ],
    "components/Icon.qml": [
        ('property color color: "#e8edf5"', "property color color: Theme.text0"),
    ],
    "components/MemberRow.qml": [
        ('"#4b5563"', "Theme.text2"),
    ],
    "components/MessageRow.qml": [
        ('"#0d6d8cff"', "Theme.accentDim"),
        ("color: Theme.bg2", "color: Theme.bg3"),
    ],
    "components/ChannelRow.qml": [
        ("color: root.active ? Theme.bg4", "color: root.active ? Theme.selected"),
        ("ringColor: root.active ? Theme.bg4 : Theme.bg1",
         "ringColor: root.active ? Theme.selected : Theme.bg2"),
    ],
    "components/ScrollThumb.qml": [
        ('property color thumbColor: "#1fffffff"',
         'property color thumbColor: Theme.light ? "#22000000" : "#1fffffff"'),
    ],
    "components/ServerButton.qml": [
        ("font.weight: Font.Bold", "font.weight: Font.DemiBold"),
    ],
}

AVATAR_PAIRS = [
    ('["#0a84ff", "#5e5ce6"]'),
    ('["#32d74b", "#30b0c7"]'),
    ('["#ff9f0a", "#ff453a"]'),
    ('["#bf5af2", "#5e5ce6"]'),
    ('["#64d2ff", "#0a84ff"]'),
    ('["#ffd60a", "#ff9f0a"]'),
    ('["#ff375f", "#bf5af2"]'),
    ('["#30d158", "#32d74b"]'),
]
SERVER_TRIPLES = [
    ('["#0a84ff", "#5e5ce6", "#64d2ff"]'),
    ('["#bf5af2", "#ff375f", "#ff9f0a"]'),
    ('["#30d158", "#32d74b", "#64d2ff"]'),
    ('["#ff9f0a", "#ff453a", "#bf5af2"]'),
    ('["#30b0c7", "#0a84ff", "#5e5ce6"]'),
    ('["#5e5ce6", "#bf5af2", "#0a84ff"]'),
]


def replace_gradient_block(text, count, new_entries):
    """把形如 ["#a", "#b"] 的连续条目整体换成 new_entries（保持缩进与逗号）。"""
    pattern = re.compile(r'\[("(?:#[0-9a-fA-F]{3,8})"(?:\s*,\s*"#[0-9a-fA-F]{3,8}"){%d})\]' % (count - 1))
    matches = list(pattern.finditer(text))
    if len(matches) < len(new_entries):
        return text, 0
    out = []
    last = 0
    for m, new in zip(matches, new_entries):
        out.append(text[last:m.start()])
        out.append(new)
        last = m.end()
    out.append(text[last:])
    return "".join(out), len(new_entries)


def main():
    changed = []
    for rel, pairs in PER_FILE.items():
        path = os.path.join(QML, rel)
        src = open(path, encoding="utf-8").read()
        dst = src
        for old, new in GLOBAL + pairs:
            dst = dst.replace(old, new)
        if rel == "components/Avatar.qml":
            dst, n = replace_gradient_block(dst, 2, AVATAR_PAIRS)
            print("  avatar gradients replaced:", n)
        if rel == "components/ServerButton.qml":
            dst, n = replace_gradient_block(dst, 3, SERVER_TRIPLES)
            print("  server gradients replaced:", n)
        if dst != src:
            open(path, "w", encoding="utf-8", newline="\n").write(dst)
            changed.append(rel)

    # 侧栏（频道栏）改用 bg2，与内容区拉开层次
    main_qml = os.path.join(QML, "Main.qml")
    text = open(main_qml, encoding="utf-8").read()
    panel = re.search(r"id: channelPanel[\s\S]{0,400}?color: Theme\.bg1", text)
    if panel:
        text = text[:panel.start()] + panel.group(0).replace("color: Theme.bg1", "color: Theme.bg2", 1) + text[panel.end():]
        open(main_qml, "w", encoding="utf-8", newline="\n").write(text)
        print("  channelPanel -> bg2")

    print("changed files:", changed)


if __name__ == "__main__":
    main()
