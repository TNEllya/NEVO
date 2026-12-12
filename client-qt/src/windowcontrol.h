#pragma once

#include <QObject>
#include <QRect>
#include <QString>
#include <QUrl>

#include <functional>

class QVariantAnimation;
class QQuickWindow;

/// 无边框窗口需要的少量窗口操作：拖动、边缘缩放、最大化切换。
/// QML 的 Window 已提供 showMinimized / showMaximized / close，这里只补缺口。
class WindowControl : public QObject
{
    Q_OBJECT

public:
    explicit WindowControl(QObject *parent = nullptr);

    void attach(QQuickWindow *window);

    Q_INVOKABLE void startDrag();
    Q_INVOKABLE void startResize(int edges);
    Q_INVOKABLE void toggleMaximize();
    Q_INVOKABLE bool isMaximized() const;
    Q_INVOKABLE QString platformInfo() const;

    /// 平滑最大化 / 还原：几何插值到目标矩形，结束后再切换窗口状态
    Q_INVOKABLE void animatedToggleMaximize();
    /// 平滑最小化：向屏幕底部中央收缩 + 淡出，然后交给系统最小化；还原时反向播一次
    Q_INVOKABLE void animatedMinimize();

    /// 系统级毛玻璃（Windows 11 Mica / Acrylic）。成功后窗口客户区需保持半透明才可见。
    /// 返回 false 表示当前系统不支持（例如 Windows 10 或 DWM 调用失败）。
    Q_INVOKABLE bool setBackdrop(bool enabled);
    Q_INVOKABLE bool backdropSupported() const;

    /// 文件选择结果的可读标签："name.ext · 12.3 KB"（QML 侧 FileDialog 用）
    Q_INVOKABLE QString fileLabel(const QUrl& url) const;

    /// 剪贴板里是否有位图（Ctrl+V 粘贴图片用）
    Q_INVOKABLE bool clipboardHasImage() const;
    /// 把剪贴板位图存成 png，返回 "文件名 · 大小"
    Q_INVOKABLE QString pasteClipboardImage();

    /// 把用户选的图片复制到本机数据目录（AppData/images/<slot>.<ext>），返回本地路径；失败返回空。
    /// slot 例如 "user-avatar" / "server-icon"，同一 slot 只保留一份。
    Q_INVOKABLE QString importImage(const QUrl& url, const QString& slot);
    /// 把本机路径转成 QML Image 能直接吃的 file:// URL（不存在则返回空串）
    Q_INVOKABLE QString localUrl(const QString& path) const;

    /// 轻量键值存储（QSettings "NEVO/client-qt"）：给 QML 存本机偏好用
    Q_INVOKABLE QString settingGet(const QString& key, const QString& fallback = QString()) const;
    Q_INVOKABLE void settingSet(const QString& key, const QString& value);

    // 用 winmm 播 WAV（本机没有 Qt Multimedia）；name = "join" / "leave"
    Q_INVOKABLE void playSound(const QString& name);

private:
    void animateTo(const QRect &target, qreal opacity, int durationMs, std::function<void()> onDone);
    void animateZoom(qreal fromScale, qreal toScale, qreal fromOpacity, qreal toOpacity, int durationMs,
                     std::function<void()> onDone);

    QQuickWindow *m_window = nullptr;
    bool m_backdrop = false;
    QRect m_normalGeometry;      // 最大化前的窗口几何
    QRect m_restoreGeometry;     // 最小化前的窗口几何
    bool m_minimizedByUs = false;
    QVariantAnimation *m_anim = nullptr;
};
