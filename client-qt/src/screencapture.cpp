#include "screencapture.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMutexLocker>
#include <QPixmap>
#include <QScreen>
#include <QSet>
#include <QTimer>

#ifdef Q_OS_WIN
// WASAPI 会话枚举：只列当前有声音的进程，用于「共享哪个应用的音频」
#include <windows.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <tlhelp32.h>
#endif

ScreenCapture::ScreenCapture(QObject* parent) : QObject(parent) {}

namespace {

#ifdef Q_OS_WIN
QString processNameOf(DWORD pid) {
    if (pid == 0)
        return QString();
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h)
        return QString();
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD size = static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]));
    QString name;
    if (QueryFullProcessImageNameW(h, 0, buf, &size)) {
        const QString full = QString::fromWCharArray(buf, static_cast<int>(size));
        name = full.section(QStringLiteral("\\"), -1);
        if (name.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
            name.chop(4);
    }
    CloseHandle(h);
    return name;
}

QString enumerateRenderSessions(QStringList* out, QSet<QString>* seen) {
    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator),
                                  reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator)
        return QStringLiteral("CoCreateInstance(MMDeviceEnumerator) failed");

    IMMDevice* device = nullptr;
    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    if (FAILED(hr) || !device) {
        enumerator->Release();
        return QStringLiteral("no default render endpoint");
    }

    IAudioSessionManager2* manager = nullptr;
    hr = device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(&manager));
    if (FAILED(hr) || !manager) {
        device->Release();
        enumerator->Release();
        return QStringLiteral("IAudioSessionManager2 unavailable");
    }

    IAudioSessionEnumerator* sessions = nullptr;
    hr = manager->GetSessionEnumerator(&sessions);
    if (SUCCEEDED(hr) && sessions) {
        int count = 0;
        sessions->GetCount(&count);
        // 先收「正在出声 / 最近出过声」的会话：Expired 的跳过，Inactive 的也留着，
        // 否则用户刚把视频暂停就找不到那个应用了。
        for (int i = 0; i < count; ++i) {
            IAudioSessionControl* control = nullptr;
            if (FAILED(sessions->GetSession(i, &control)) || !control)
                continue;
            AudioSessionState state = AudioSessionStateInactive;
            control->GetState(&state);
            IAudioSessionControl2* control2 = nullptr;
            if (state != AudioSessionStateExpired
                && SUCCEEDED(control->QueryInterface(__uuidof(IAudioSessionControl2),
                                                     reinterpret_cast<void**>(&control2)))
                && control2) {
                DWORD pid = 0;
                if (SUCCEEDED(control2->GetProcessId(&pid)) && pid != 0
                    && pid != GetCurrentProcessId()) {
                    const QString name = processNameOf(pid);
                    if (!name.isEmpty() && !seen->contains(name)) {
                        seen->insert(name);
                        out->append(QStringLiteral("%1 (%2)").arg(name).arg(pid));
                    }
                }
                control2->Release();
            }
            control->Release();
        }
    }
    if (sessions)
        sessions->Release();
    manager->Release();
    device->Release();
    enumerator->Release();
    return QString();
}

BOOL CALLBACK collectAudioCandidateWindow(HWND hwnd, LPARAM lparam) {
    auto* pids = reinterpret_cast<QSet<DWORD>*>(lparam);
    if (!IsWindowVisible(hwnd) || GetWindowTextLengthW(hwnd) == 0)
        return TRUE;
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((exStyle & WS_EX_TOOLWINDOW) != 0)
        return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0 && pid != GetCurrentProcessId())
        pids->insert(pid);
    return TRUE;
}

QString audioSessions(QStringList* out) {
    const HRESULT comInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool comOwned = SUCCEEDED(comInit);
    QSet<QString> seen;
    const QString err = enumerateRenderSessions(out, &seen);
    if (comOwned)
        CoUninitialize();
    if (!err.isEmpty())
        return err;

    // 没有音频会话但开着窗口的应用也列出来（用户可能刚打开播放器还没点播放）；
    // 只取可见的顶层窗口，排掉自绘工具窗，按进程去重。
    if (out->size() >= 3)
        return QString();  // 活跃会话够多，直接给这些应用，别再塞窗口进程
    QSet<DWORD> windowPids;
    EnumWindows(&collectAudioCandidateWindow, reinterpret_cast<LPARAM>(&windowPids));
    // 外壳进程不是"用户想共享的那个应用"，按名字挡掉；同名进程只留一条
    static const QSet<QString> kShell = {
        QStringLiteral("explorer"), QStringLiteral("TextInputHost"),
        QStringLiteral("ApplicationFrameHost"), QStringLiteral("ShellExperienceHost"),
        QStringLiteral("StartMenuExperienceHost"), QStringLiteral("SearchHost"),
        QStringLiteral("LockApp"), QStringLiteral("dwm"),
    };
    QSet<QString> seenNames;
    for (DWORD pid : windowPids) {
        if (seen.contains(QStringLiteral("%1").arg(pid)))
            continue;
        const QString name = processNameOf(pid);
        if (name.isEmpty() || kShell.contains(name) || seenNames.contains(name))
            continue;
        seenNames.insert(name);
        out->append(QStringLiteral("%1 (%2)").arg(name).arg(pid));
    }
    return QString();
}
#endif

}  // namespace

QStringList ScreenCapture::audioSources() const {
    QStringList out;
    out << QStringLiteral("所有应用（系统混音）");
#ifdef Q_OS_WIN
    QStringList procs;
    const QString err = audioSessions(&procs);
    if (!err.isEmpty()) {
        qWarning("audio session enumeration failed: %s", qPrintable(err));
        return out;
    }
    out << procs;
#endif
    return out;
}

bool ScreenCapture::running() const { return timer_ && timer_->isActive(); }

QStringList ScreenCapture::sources() const {
    QStringList out;
    const auto screens = QGuiApplication::screens();
    for (int i = 0; i < screens.size(); ++i) {
        QScreen* s = screens.at(i);
        const QRect g = s->geometry();
        QString label = QStringLiteral("%1 · %2×%3").arg(s->name()).arg(g.width()).arg(g.height());
        if (s == QGuiApplication::primaryScreen())
            label += QStringLiteral(" · 主显示器");
        out << label;
    }
    if (out.isEmpty())
        out << QStringLiteral("未检测到显示器");
    return out;
}

void ScreenCapture::refreshThumbnails() {
    QList<QImage> next;
    const auto screens = QGuiApplication::screens();
    for (QScreen* s : screens) {
        const QPixmap pm = s->grabWindow(0);
        if (pm.isNull()) {
            next << QImage();
            continue;
        }
        next << pm.scaledToWidth(360, Qt::SmoothTransformation).toImage();
    }
    {
        QMutexLocker lock(&mutex_);
        thumbs_ = next;
    }
    emit thumbnailsChanged();
}

QImage ScreenCapture::thumbnail(int index) const {
    QMutexLocker lock(&mutex_);
    if (index < 0 || index >= thumbs_.size()) return QImage();
    return thumbs_.at(index);
}

void ScreenCapture::setTargetSize(int width, int height, int fps)
{
    targetWidth_ = qMax(160, width);
    targetHeight_ = qMax(90, height);
    if (timer_ && timer_->isActive()) {
        const int idx = screenIndex_;
        stop();
        start(idx, fps);
    }
}

bool ScreenCapture::start(int index, int fps) {
    const auto screens = QGuiApplication::screens();
    if (screens.isEmpty()) return false;
    if (index < 0 || index >= screens.size()) index = 0;

    screenIndex_ = index;
    fps_ = qBound(1, fps, 60);
    if (!timer_) {
        timer_ = new QTimer(this);
        timer_->setTimerType(Qt::PreciseTimer);
        connect(timer_, &QTimer::timeout, this, &ScreenCapture::tick);
    }
    timer_->setInterval(qMax(8, 1000 / fps_));
    timer_->start();

    QScreen* s = screens.at(index);
    sourceName_ = QStringLiteral("%1 (%2×%3)")
                      .arg(s->name())
                      .arg(s->geometry().width())
                      .arg(s->geometry().height());
    frameCount_ = 0;
    lastMs_ = 0;
    tick();  // 立刻出第一帧，避免界面空一拍
    emit changed();
    return true;
}

void ScreenCapture::stop() {
    if (timer_ && timer_->isActive()) timer_->stop();
    emit changed();
}

void ScreenCapture::tick() {
    const auto screens = QGuiApplication::screens();
    if (screenIndex_ < 0 || screenIndex_ >= screens.size()) {
        stop();
        return;
    }
    QScreen* s = screens.at(screenIndex_);

    QElapsedTimer t;
    t.start();
    const QPixmap pm = s->grabWindow(0);
    if (pm.isNull()) {
        lastSize_ = QStringLiteral("无信号");
        emit frameTick();
        return;
    }

    // 先按目标分辨率等比缩放（1080p / 720p / 480p 档位），再压到预览宽度
    QImage img = pm.toImage();
    if (targetWidth_ > 0 && targetHeight_ > 0 && img.width() > targetWidth_)
        img = img.scaled(targetWidth_, targetHeight_, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const QString captureSize = QStringLiteral("%1×%2").arg(img.width()).arg(img.height());
    if (img.width() > previewWidth_)
        img = img.scaledToWidth(previewWidth_, Qt::SmoothTransformation);
    lastSize_ = captureSize;
    lastMs_ = static_cast<int>(t.elapsed());
    {
        QMutexLocker lock(&mutex_);
        latest_ = img;
    }
    ++frameCount_;
    emit frameTick();
}

QImage ScreenCapture::latest() const {
    QMutexLocker lock(&mutex_);
    return latest_;
}

ScreenImageProvider::ScreenImageProvider(ScreenCapture* capture)
    : QQuickImageProvider(QQuickImageProvider::Image), capture_(capture) {}

QImage ScreenImageProvider::requestImage(const QString& /*id*/, QSize* size,
                                         const QSize& requestedSize) {
    QImage img = capture_ ? capture_->latest() : QImage();
    if (size) *size = img.size();
    if (!requestedSize.isEmpty() && !img.isNull() &&
        (requestedSize.width() != img.width() || requestedSize.height() != img.height())) {
        img = img.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return img;
}
