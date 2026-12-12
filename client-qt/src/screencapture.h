// ============================================================
// ScreenCapture — 本机屏幕采集（屏幕共享页的数据源）
// ------------------------------------------------------------
// 职责：
//   1. 枚举可用显示器（QScreen），供 QML 的共享源列表使用；
//   2. 按指定帧率抓帧（QScreen::grabWindow），缩放到预览尺寸后供
//      QQuickImageProvider 以 image://screenshare/live 形式喂给 QML；
//   3. 暴露帧率、帧数、单帧耗时、分辨率等统计，便于在界面上显示。
//
// 说明：这是“本机采集 + 预览”，不涉及视频编码与网络发送；
//       频道级视频通道（VideoCallManager）目前只支持 1:1 通话，
//       因此共享开始/停止时通过聊天消息向频道广播状态。
// ============================================================
#pragma once

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QQuickImageProvider>
#include <QString>
#include <QStringList>

class QTimer;

class ScreenCapture : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(int frameCount READ frameCount NOTIFY frameTick)
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY changed)
    Q_PROPERTY(int fps READ fps NOTIFY changed)
    Q_PROPERTY(int lastMs READ lastMs NOTIFY frameTick)
    Q_PROPERTY(QString lastSize READ lastSize NOTIFY frameTick)

public:
    explicit ScreenCapture(QObject* parent = nullptr);

    bool running() const;
    int frameCount() const { return frameCount_; }
    QString sourceName() const { return sourceName_; }
    int fps() const { return fps_; }
    int lastMs() const { return lastMs_; }
    QString lastSize() const { return lastSize_; }

    /// 显示器列表（显示给用户看的名字，顺序与 start(index) 一致）
    Q_INVOKABLE QStringList sources() const;
    /// 抓取一帧缩略图（用于源列表里的静态预览），返回 QImage 供 provider 使用
    Q_INVOKABLE void refreshThumbnails();
    Q_INVOKABLE bool start(int index, int fps);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void setPreviewWidth(int width) { previewWidth_ = width; }
    /// 采集目标分辨率（等比缩放，用于 1080p / 720p / 480p 档位）
    Q_INVOKABLE void setTargetSize(int width, int height, int fps);

    /// 可共享的音频源：第一项固定为「所有应用（系统混音）」，其余为当前有声音的进程
    Q_INVOKABLE QStringList audioSources() const;

    /// 最新一帧（供 QQuickImageProvider 调用，线程安全）
    QImage latest() const;
    /// 指定显示的缩略图
    QImage thumbnail(int index) const;

signals:
    void changed();
    void frameTick();
    void thumbnailsChanged();

private:
    void tick();

    QTimer* timer_ = nullptr;
    int screenIndex_ = 0;
    int fps_ = 8;
    int frameCount_ = 0;
    int lastMs_ = 0;
    int previewWidth_ = 1280;
    int targetWidth_ = 1280;
    int targetHeight_ = 720;
    QString sourceName_;
    QString lastSize_;

    mutable QMutex mutex_;
    QImage latest_;
    QList<QImage> thumbs_;
};

/// QML 侧用 Image { source: "image://screenshare/live?f=<frameCount>" } 拉最新帧
class ScreenImageProvider : public QQuickImageProvider {
public:
    explicit ScreenImageProvider(ScreenCapture* capture);

    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;

private:
    ScreenCapture* capture_ = nullptr;
};
