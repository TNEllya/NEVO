#include "windowcontrol.h"

#include <QCoreApplication>
#include <QEasingCurve>
#include <QClipboard>
#include <QMimeData>
#include <QDir>
#include <QFile>
#include <QDateTime>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QSysInfo>
#include <memory>
#include <QElapsedTimer>
#include <QVariantAnimation>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#include <QOperatingSystemVersion>

namespace {
/// DWMWA_SYSTEMBACKDROP_TYPE（Win11 22H2+）：1=None 2=Mica 3=Acrylic 4=Tabbed
constexpr DWORD kBackdropType = 38;

HWND hwndOf(QQuickWindow *w)
{
    return w ? reinterpret_cast<HWND>(w->winId()) : nullptr;
}
} // namespace
#endif

namespace {
QQuickItem *contentOf(QWindow *w)
{
    auto *qw = qobject_cast<QQuickWindow *>(w);
    return qw ? qw->contentItem() : nullptr;
}
} // namespace

WindowControl::WindowControl(QObject *parent) : QObject(parent) {}

void WindowControl::attach(QQuickWindow *window)
{
    m_window = window;
    if (!window)
        return;

    // 从任务栏还原：内容从 0.66 放大 + 淡入（不逐帧改窗口几何，避免交换链重建卡顿）
    connect(window, &QWindow::visibilityChanged, this, [this](QWindow::Visibility v) {
        if (v != QWindow::Windowed || !m_minimizedByUs || !m_window)
            return;
        m_minimizedByUs = false;
        if (m_restoreGeometry.isValid())
            m_window->setGeometry(m_restoreGeometry);
        animateZoom(0.66, 1.0, 0.0, 1.0, 170, nullptr);
    });
}

void WindowControl::animateTo(const QRect &target, qreal opacity, int durationMs,
                              std::function<void()> onDone)
{
    if (!m_window)
        return;

    if (m_anim) {
        m_anim->stop();
        m_anim = nullptr;
    }

    const QRect start = m_window->geometry();
    const qreal startOpacity = m_window->opacity();

    auto *anim = new QVariantAnimation(this);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->setDuration(qMax(40, durationMs));
    anim->setEasingCurve(QEasingCurve::OutCubic);

    connect(anim, &QVariantAnimation::valueChanged, this,
            [this, start, target, startOpacity, opacity](const QVariant &v) {
                if (!m_window)
                    return;
                const qreal t = v.toReal();
                m_window->setGeometry(QRect(qRound(start.x() + (target.x() - start.x()) * t),
                                            qRound(start.y() + (target.y() - start.y()) * t),
                                            qRound(start.width() + (target.width() - start.width()) * t),
                                            qRound(start.height() + (target.height() - start.height()) * t)));
                m_window->setOpacity(startOpacity + (opacity - startOpacity) * t);
            });

    connect(anim, &QVariantAnimation::finished, this, [this, target, opacity, onDone]() {
        m_anim = nullptr;
        if (!m_window)
            return;
        m_window->setGeometry(target);
        m_window->setOpacity(opacity);
        if (onDone)
            onDone();
    });

    m_anim = anim;
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

// 内容层缩放动画：只改 QQuickItem 的 scale/opacity（GPU 变换，不触发窗口 resize），
// 窗口几何在动画开始前一次到位，因此不会每帧重建 D3D11 交换链、也不会卡在 DWM 合成上。
void WindowControl::animateZoom(qreal fromScale, qreal toScale, qreal fromOpacity, qreal toOpacity,
                                int durationMs, std::function<void()> onDone)
{
    if (!m_window)
        return;

    if (m_anim) {
        m_anim->stop();
        m_anim = nullptr;
    }

    QQuickItem *content = contentOf(m_window);
    if (!content) {
        if (onDone)
            onDone();
        return;
    }

    content->setTransformOrigin(QQuickItem::Center);
    content->setScale(fromScale);
    content->setOpacity(fromOpacity);

    auto *anim = new QVariantAnimation(this);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->setDuration(qMax(60, durationMs));
    anim->setEasingCurve(QEasingCurve::OutCubic);

    auto wall = std::make_shared<QElapsedTimer>();
    wall->start();
    auto lastAt = std::make_shared<qint64>(0);
    auto maxDelta = std::make_shared<qint64>(0);
    auto frames = std::make_shared<int>(0);

    connect(anim, &QVariantAnimation::valueChanged, this,
            [content, fromScale, toScale, fromOpacity, toOpacity, frames, wall, lastAt, maxDelta](
                const QVariant &v) {
                const qreal t = v.toReal();
                content->setScale(fromScale + (toScale - fromScale) * t);
                content->setOpacity(fromOpacity + (toOpacity - fromOpacity) * t);
                ++(*frames);
                const qint64 at = wall->elapsed();
                *maxDelta = qMax(*maxDelta, at - *lastAt);
                *lastAt = at;
            });

    connect(anim, &QVariantAnimation::finished, this,
            [this, content, fromScale, toScale, fromOpacity, toOpacity, onDone, frames, wall, maxDelta,
             durationMs]() {
                m_anim = nullptr;
                if (content) {
                    content->setScale(toScale);
                    content->setOpacity(toOpacity);
                }
                qInfo("window zoom done: scale %.2f->%.2f opacity %.2f->%.2f | %d frames, requested %dms, "
                      "wall %lldms, maxFrameDelta %lldms",
                      fromScale, toScale, fromOpacity, toOpacity, *frames, durationMs,
                      static_cast<long long>(wall->elapsed()), static_cast<long long>(*maxDelta));
                if (onDone)
                    onDone();
            });

    m_anim = anim;
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void WindowControl::animatedToggleMaximize()
{
    if (!m_window)
        return;

    const bool maximized = m_window->visibility() == QWindow::Maximized;
    qInfo("animatedToggleMaximize: from %s", maximized ? "maximized" : "normal");

    QScreen *scr = m_window->screen();
    const QRect avail = scr ? scr->availableGeometry() : m_window->geometry();
    const QRect start = m_window->geometry();

    if (maximized) {
        const QRect target = m_normalGeometry.isValid()
                                 ? m_normalGeometry
                                 : QRect(avail.center().x() - avail.width() / 4,
                                         avail.center().y() - avail.height() / 4, avail.width() / 2,
                                         avail.height() / 2);
        m_window->showNormal();
        // showNormal() 已把窗口还原到 normal geometry；只有确实不一致时才再设一次，
        // 否则等于多触发一次全场景重排（实测这一下要 ~110 ms）
        if (m_window->geometry() != target)
            m_window->setGeometry(target);
        m_normalGeometry = target;
        const qreal from = qBound(qreal(0.6), qreal(start.width()) / qreal(qMax(1, target.width())),
                                  qreal(1.6));
        animateZoom(from, 1.0, 1.0, 1.0, 190, nullptr);
    } else {
        m_normalGeometry = start;
        m_window->setGeometry(avail);
        const qreal from =
            qBound(qreal(0.4), qreal(start.width()) / qreal(qMax(1, avail.width())), qreal(1.0));
        animateZoom(from, 1.0, 0.92, 1.0, 190, [this]() {
            if (m_window)
                m_window->showMaximized();
        });
    }
}

void WindowControl::animatedMinimize()
{
    if (!m_window)
        return;
    qInfo("animatedMinimize");

    m_restoreGeometry = m_window->geometry();
    m_minimizedByUs = true;
    animateZoom(1.0, 0.55, 1.0, 0.0, 150, [this]() {
        if (!m_window)
            return;
        QQuickItem *content = contentOf(m_window);
        if (content) {
            content->setScale(1.0);
            content->setOpacity(1.0);
        }
        m_window->setOpacity(1.0);
        if (m_restoreGeometry.isValid())
            m_window->setGeometry(m_restoreGeometry);
        m_window->showMinimized();
    });
}


void WindowControl::startDrag()
{
    if (!m_window)
        return;
    m_window->startSystemMove();
}

void WindowControl::startResize(int edges)
{
    if (!m_window)
        return;
    m_window->startSystemResize(static_cast<Qt::Edges>(edges));
}

void WindowControl::toggleMaximize()
{
    if (!m_window)
        return;
    if (m_window->visibility() == QWindow::Maximized)
        m_window->showNormal();
    else
        m_window->showMaximized();
}

bool WindowControl::isMaximized() const
{
    return m_window && m_window->visibility() == QWindow::Maximized;
}

bool WindowControl::setBackdrop(bool enabled)
{
#ifdef Q_OS_WIN
    HWND hwnd = hwndOf(m_window);
    if (!hwnd)
        return false;

    int mode = enabled ? 3 : 1; // 3 = Acrylic（比 Mica 更"毛玻璃"），1 = None
    HRESULT hr = DwmSetWindowAttribute(hwnd, kBackdropType, &mode, sizeof(mode));
    if (FAILED(hr)) {
        m_backdrop = false;
        return false;
    }

    // 让 DWM 背景铺满整个客户区，透明区域才会显示毛玻璃
    MARGINS margins = enabled ? MARGINS{-1, -1, -1, -1} : MARGINS{0, 0, 0, 0};
    DwmExtendFrameIntoClientArea(hwnd, &margins);

    // ExtendFrame 会覆盖圆角偏好，这里重新声明一次 Windows 11 圆角
    constexpr DWORD kCornerPreference = 33; // DWMWA_WINDOW_CORNER_PREFERENCE
    int corner = 2;                         // 2 = DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, kCornerPreference, &corner, sizeof(corner));

    m_backdrop = enabled;
    return true;
#else
    Q_UNUSED(enabled)
    return false;
#endif
}

bool WindowControl::backdropSupported() const
{
#ifdef Q_OS_WIN
    return QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows11;
#else
    return false;
#endif
}

QString WindowControl::platformInfo() const
{
    return QStringLiteral("%1 / Qt %2").arg(QSysInfo::prettyProductName(), QString::fromLatin1(qVersion()));
}

bool WindowControl::clipboardHasImage() const
{
    const QClipboard* cb = QGuiApplication::clipboard();
    return cb && cb->mimeData() && cb->mimeData()->hasImage();
}

QString WindowControl::pasteClipboardImage()
{
    const QClipboard* cb = QGuiApplication::clipboard();
    if (!cb || !cb->mimeData() || !cb->mimeData()->hasImage()) {
        return QString();
    }
    const QImage image = cb->image();
    if (image.isNull()) {
        return QString();
    }

    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                        + QStringLiteral("/images");
    QDir().mkpath(dir);
    const QString name = QStringLiteral("paste-%1.png")
                             .arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz"));
    const QString path = dir + QLatin1Char('/') + name;
    if (!image.save(path, "PNG")) {
        qWarning("clipboard image save failed: %s", qPrintable(path));
        return QString();
    }
    qInfo("clipboard image pasted: %s (%dx%d)", qPrintable(path), image.width(), image.height());
    return fileLabel(QUrl::fromLocalFile(path));
}

QString WindowControl::fileLabel(const QUrl& url) const {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    const QFileInfo info(path);
    if (!info.exists())
        return info.fileName().isEmpty() ? path : info.fileName();

    const double bytes = static_cast<double>(info.size());
    QString size;
    if (bytes < 1024.0)
        size = QStringLiteral("%1 B").arg(info.size());
    else if (bytes < 1024.0 * 1024.0)
        size = QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    else if (bytes < 1024.0 * 1024.0 * 1024.0)
        size = QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    else
        size = QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    return QStringLiteral("%1 · %2").arg(info.fileName(), size);
}


QString WindowControl::settingGet(const QString& key, const QString& fallback) const {
    QSettings settings(QStringLiteral("NEVO"), QStringLiteral("client-qt"));
    return settings.value(key, fallback).toString();
}

void WindowControl::settingSet(const QString& key, const QString& value) {
    QSettings settings(QStringLiteral("NEVO"), QStringLiteral("client-qt"));
    if (value.isEmpty())
        settings.remove(key);
    else
        settings.setValue(key, value);
    settings.sync();
}

QString WindowControl::localUrl(const QString& path) const
{
    if (path.isEmpty())
        return QString();
    // 兼容历史值：可能已经存成 file:// 形式
    if (path.startsWith(QStringLiteral("file:")))
        return path;
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile())
        return QString();
    return QUrl::fromLocalFile(info.absoluteFilePath()).toString();
}

QString WindowControl::importImage(const QUrl& url, const QString& slot) {
    if (url.isEmpty() || slot.isEmpty())
        return QString();

    const QString src = url.isLocalFile() ? url.toLocalFile() : url.toString();
    const QFileInfo info(src);
    if (!info.exists() || !info.isFile())
        return QString();

    QString ext = info.suffix().toLower();
    if (ext.isEmpty())
        ext = QStringLiteral("png");

    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                        + QStringLiteral("/images");
    if (!QDir().mkpath(dir))
        return QString();

    // 同一个 slot 只留一份：先清掉旧扩展名的副本
    QDir target(dir);
    const QStringList stale = target.entryList({slot + QStringLiteral(".*")}, QDir::Files);
    for (const QString& f : stale)
        QFile::remove(target.filePath(f));

    const QString dst = target.filePath(slot + QStringLiteral(".") + ext);
    if (!QFile::copy(src, dst))
        return QString();

    qInfo("image imported: %s", qPrintable(dst));
    return QDir::toNativeSeparators(dst);
}

void WindowControl::playSound(const QString& name) {
#ifdef Q_OS_WIN
    const QString rel = QStringLiteral("assets/sounds/%1.wav").arg(name);
    const QString base = QCoreApplication::applicationDirPath();
    QString path = base + QLatin1Char('/') + rel;
    if (!QFileInfo::exists(path)) path = base + QStringLiteral("/../") + rel;
    if (!QFileInfo::exists(path)) {
        qWarning("sound: %s not found", qUtf8Printable(rel));
        return;
    }
    qInfo("sound: %s", qUtf8Printable(path));
    std::wstring w = path.toStdWString();
    PlaySoundW(w.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
#else
    Q_UNUSED(name);
#endif
}
