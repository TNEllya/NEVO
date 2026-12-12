#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include <QVariant>

#include <memory>

#include "screencapture.h"
#include "windowcontrol.h"

#ifdef NEVO_HAVE_CLIENT_CORE
#include <spdlog/spdlog.h>
#include "nevo/core/common/Logger.h"
#endif

#ifdef NEVO_HAVE_CLIENT_CORE
#  include "netsession.h"
#endif

#ifdef Q_OS_WIN
#  include <dwmapi.h>
#  include <windows.h>
#endif

namespace {

/// 加载随包附带的字体（SF Pro Text / PingFang SC 子集）。
/// 目录优先级：NEVO_FONT_DIR → <exe>/assets/fonts → <exe>/../assets/fonts。
QStringList loadBundledFonts()
{
    QStringList dirs;
    const QString envDir = qEnvironmentVariable("NEVO_FONT_DIR");
    if (!envDir.isEmpty())
        dirs << envDir;
    const QDir appDir(QCoreApplication::applicationDirPath());
    dirs << appDir.filePath(QStringLiteral("assets/fonts"))
         << appDir.filePath(QStringLiteral("../assets/fonts"));

    QStringList families;
    for (const QString &dir : dirs) {
        const QDir d(dir);
        if (!d.exists())
            continue;
        const QStringList files = d.entryList({QStringLiteral("*.otf"), QStringLiteral("*.ttf"),
                                               QStringLiteral("*.ttc")},
                                              QDir::Files, QDir::Name);
        if (files.isEmpty())
            continue;
        for (const QString &file : files) {
            const int id = QFontDatabase::addApplicationFont(d.filePath(file));
            if (id < 0) {
                qWarning("font load failed: %s", qPrintable(file));
                continue;
            }
            families += QFontDatabase::applicationFontFamilies(id);
        }
        if (!families.isEmpty()) {
            qInfo("fonts loaded from %s: %s", qPrintable(dir),
                  qPrintable(families.join(QStringLiteral(", "))));
            break;
        }
    }
    return families;
}

/// 给无边框窗口补上 Windows 11 的圆角与深色边框，避免直角硬边。
void applyNativeFrame(QQuickWindow *window, bool dark)
{
#ifdef Q_OS_WIN
    if (!window)
        return;
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd)
        return;

    // DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_ROUND = 2（Win11 22000+）
    constexpr DWORD kCornerPreference = 33;
    int corner = 2;
    DwmSetWindowAttribute(hwnd, kCornerPreference, &corner, sizeof(corner));

    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20（Win10 1809+）
    BOOL immersiveDark = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &immersiveDark, sizeof(immersiveDark));
#else
    Q_UNUSED(window)
    Q_UNUSED(dark)
#endif
}

} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("NEVO"));
    app.setApplicationDisplayName(QStringLiteral("NEVO"));
    app.setOrganizationName(QStringLiteral("NEVO"));
    app.setApplicationVersion(QStringLiteral("0.0.9"));

    // 任务栏 / Alt-Tab 图标：exe 图标由 assets/icon.rc 嵌入，这里补窗口级图标
    {
        const QString iconPath = QCoreApplication::applicationDirPath() + QStringLiteral("/assets/icon.ico");
        if (QFileInfo::exists(iconPath)) {
            app.setWindowIcon(QIcon(iconPath));
        }
    }

    loadBundledFonts();
    QFont uiFont;
    uiFont.setFamilies({QStringLiteral("SF Pro Text"), QStringLiteral("PingFang SC"),
                        QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Segoe UI")});
    uiFont.setPixelSize(13);
    uiFont.setWeight(QFont::Medium);
    uiFont.setHintingPreference(QFont::PreferNoHinting);
    app.setFont(uiFont);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("NEVO Qt 客户端 — UI 模板"));
    parser.addHelpOption();
    parser.addOption({QStringLiteral("qml"), QStringLiteral("QML 根目录"), QStringLiteral("dir")});
    parser.addOption({QStringLiteral("screenshot"), QStringLiteral("截图到 PNG 后退出"), QStringLiteral("path")});
    parser.addOption({QStringLiteral("delay"), QStringLiteral("截图前等待毫秒"), QStringLiteral("ms"), QStringLiteral("1200")});
    parser.addOption({QStringLiteral("voice"), QStringLiteral("显示语音卡片 1/0"), QStringLiteral("0|1"), QStringLiteral("1")});
    parser.addOption({QStringLiteral("members"), QStringLiteral("显示成员列表 1/0"), QStringLiteral("0|1"), QStringLiteral("1")});
    parser.addOption({QStringLiteral("anim"), QStringLiteral("开启动效（呼吸点/律动条；默认关闭以保持空闲 0% CPU）")});
    parser.addOption({QStringLiteral("light"), QStringLiteral("使用浅色主题（默认深色）")});
    parser.addOption({QStringLiteral("no-glass"), QStringLiteral("禁用系统毛玻璃（Acrylic 背景）")});
    parser.addOption({QStringLiteral("settings"), QStringLiteral("启动时展开设置面板（截图用）")});
    parser.addOption({QStringLiteral("share"), QStringLiteral("启动时打开屏幕共享页（截图用）")});
    parser.addOption({QStringLiteral("admin"), QStringLiteral("启动时打开域设置页（截图用），可带 section: general|roles|logs|members|bans|delete"), QStringLiteral("section"), QStringLiteral("general")});
    parser.addOption({QStringLiteral("share-auto"), QStringLiteral("启动后立即开始采集（截图用）")});
    parser.addOption({QStringLiteral("add-server"), QStringLiteral("启动时打开添加服务器弹窗（截图用）")});
    parser.addOption({QStringLiteral("emoji"), QStringLiteral("启动时展开表情选择器（截图用）")});
    parser.addOption({QStringLiteral("attach"), QStringLiteral("把一个本地文件挂到输入框（联调用）"), QStringLiteral("path")});
    parser.addOption({QStringLiteral("lang"), QStringLiteral("界面语言 zh/en"), QStringLiteral("code"), QStringLiteral("zh")});
    parser.addOption({QStringLiteral("static"), QStringLiteral("强制关闭动效（等同默认行为，保留兼容）")});
    parser.addOption({QStringLiteral("width"), QStringLiteral("窗口宽"), QStringLiteral("px")});
    parser.addOption({QStringLiteral("height"), QStringLiteral("窗口高"), QStringLiteral("px")});
    parser.addOption({QStringLiteral("host"), QStringLiteral("服务器地址（配合 --auto 使用）"), QStringLiteral("addr"), QStringLiteral("192.168.31.39")});
    parser.addOption({QStringLiteral("port"), QStringLiteral("服务器 TCP 端口"), QStringLiteral("port"), QStringLiteral("24430")});
    parser.addOption({QStringLiteral("user"), QStringLiteral("登录用户名"), QStringLiteral("name"), QStringLiteral("qt-guest")});
    parser.addOption({QStringLiteral("password"), QStringLiteral("登录口令（空 = 空密码）"), QStringLiteral("text"), QString()});
    parser.addOption({QStringLiteral("auto"), QStringLiteral("启动后自动连接 --host 指定的服务器（默认不连）")});
    parser.addOption({QStringLiteral("no-auto"), QStringLiteral("兼容旧参数：等价于默认行为")});
    parser.addOption({QStringLiteral("channel"), QStringLiteral("自动进入的频道 id（默认 2=大厅）"), QStringLiteral("id")});
    parser.addOption({QStringLiteral("debug"), QStringLiteral("输出 QML 交互调试日志")});
    parser.addOption({QStringLiteral("mute"), QStringLiteral("进频道后自动静音（联调用）")});
    parser.addOption({QStringLiteral("deafen"), QStringLiteral("进频道后自动闭麦收听（联调用）")});
    parser.addOption({QStringLiteral("leave-after"), QStringLiteral("进频道后 N 毫秒自动挂断（联调用）"), QStringLiteral("ms")});
    parser.addOption({QStringLiteral("switch-after"), QStringLiteral("进频道后 N 毫秒切到另一个频道（联调用，格式 ms:id）"), QStringLiteral("spec")});
    parser.addOption({QStringLiteral("anim-demo"), QStringLiteral("自动演示最大化/还原/最小化窗口动画（联调用）")});
    parser.addOption({QStringLiteral("search"), QStringLiteral("启动时打开聊天搜索面板（联调用）")});
    parser.addOption({QStringLiteral("pick-server"), QStringLiteral("自检：点选本机服务器列表里的第 N 个（从 0 开始）"),
                      QStringLiteral("n")});
    parser.addOption({QStringLiteral("search-cycle"), QStringLiteral("自检：开→关→再开搜索面板（验证二次打开）")});
    parser.addOption({QStringLiteral("seed-demo"),
                      QStringLiteral("自检：写入头像与服务器图标，并预置两条标记后启动")});
    parser.addOption({QStringLiteral("channel-settings"), QStringLiteral("自检：启动时打开频道设置")});
    parser.addOption({QStringLiteral("channel-open"),
                      QStringLiteral("自检：启动后走一遍频道设置入口（与点击同路径）")});
    parser.addOption({QStringLiteral("admin-pass"),
                      QStringLiteral("自检：用给定密码请求管理员权限"), QStringLiteral("password"), QString()});
    parser.addOption({QStringLiteral("channel-menu"),
                      QStringLiteral("启动后模拟右键打开频道菜单（联调用）")});
    parser.addOption({QStringLiteral("paste"),
                      QStringLiteral("启动后模拟一次 Ctrl+V 粘贴剪贴板图片（联调用）")});
    parser.addOption({QStringLiteral("channel-section"),
                      QStringLiteral("频道设置打开时定位到哪个分组（联调用）"), QStringLiteral("key"),
                      QStringLiteral("info")});
    parser.addOption({QStringLiteral("quality"),
                      QStringLiteral("自检：把当前频道采样率设为 N kHz（需管理员）"), QStringLiteral("khz"), QString()});
    parser.addOption({QStringLiteral("search-query"), QStringLiteral("搜索面板的初始关键词（联调用）"),
                      QStringLiteral("text")});
    parser.addOption({QStringLiteral("say"), QStringLiteral("进频道后自动发一条消息（联调用）"), QStringLiteral("text"), QString()});
    parser.addOption({QStringLiteral("server-name"), QStringLiteral("服务器显示名（协议不下发，仅界面使用）"), QStringLiteral("name"), QStringLiteral("NEVO 服务器")});
    parser.addOption({QStringLiteral("input"), QStringLiteral("输入设备名（留空用系统默认）"), QStringLiteral("name")});
    parser.addOption({QStringLiteral("output"), QStringLiteral("输出设备名（留空用系统默认）"), QStringLiteral("name")});
    parser.addOption({QStringLiteral("list-devices"), QStringLiteral("仅列出音频设备后退出")});
    parser.addOption({QStringLiteral("sim-level"), QStringLiteral("回归测试：注入固定电平 0.0-1.0"), QStringLiteral("v")});
    parser.addOption({QStringLiteral("sim-speaking"), QStringLiteral("回归测试：1=一直说话 0=不说话"), QStringLiteral("0|1")});
    parser.addOption({QStringLiteral("audio-sources"),
                      QStringLiteral("自检：打印枚举到的共享音源后退出")});
    parser.process(app);

    if (parser.isSet(QStringLiteral("audio-sources"))) {
        ScreenCapture probe;
        const QStringList list = probe.audioSources();
        qInfo("audio sources (%d):", int(list.size()));
        for (const QString& item : list)
            qInfo("  - %s", qPrintable(item));
        return 0;
    }

    QString qmlRoot = parser.value(QStringLiteral("qml"));
    if (qmlRoot.isEmpty())
        qmlRoot = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("qml"));

    if (!QFileInfo::exists(qmlRoot + QStringLiteral("/Main.qml"))) {
        qWarning("Main.qml not found under: %s", qPrintable(qmlRoot));
        return 2;
    }

    WindowControl windowControl;
    ScreenCapture capture;

#ifdef NEVO_HAVE_CLIENT_CORE
    // NEVO_DEBUG=1 时打开协议层调试日志（联调用）
    if (qEnvironmentVariableIsSet("NEVO_DEBUG")) {
        nevo::LoggerManager::instance().initialize("", spdlog::level::debug);
    }
    NetSession netSession;
    netSession.setAutoJoin(true);
    if (parser.isSet(QStringLiteral("channel"))) {
        netSession.setAutoJoinChannel(parser.value(QStringLiteral("channel")).toULongLong());
    }
    if (parser.isSet(QStringLiteral("sim-level"))) {
        bool ok = false;
        const float lv = parser.value(QStringLiteral("sim-level")).toFloat(&ok);
        if (ok) netSession.setSimulatedLevel(lv);
    }
    if (parser.isSet(QStringLiteral("sim-speaking"))) {
        netSession.setSimulatedSpeaking(parser.value(QStringLiteral("sim-speaking")).toInt());
    }
    if (parser.isSet(QStringLiteral("input"))) netSession.selectInput(parser.value(QStringLiteral("input")));
    if (parser.isSet(QStringLiteral("output"))) netSession.selectOutput(parser.value(QStringLiteral("output")));
    if (parser.isSet(QStringLiteral("server-name"))) {
        netSession.setServerName(parser.value(QStringLiteral("server-name")));
    }
#else
    QObject netSession;  // 无协议层时占位，保持 QML 里 net.* 表达式可解析
#endif

    QQmlApplicationEngine engine;
    engine.addImportPath(qmlRoot);
    engine.rootContext()->setContextProperty(QStringLiteral("winCtl"), &windowControl);
    engine.rootContext()->setContextProperty(QStringLiteral("net"), &netSession);
    engine.rootContext()->setContextProperty(QStringLiteral("appVoiceVisible"),
                                             parser.value(QStringLiteral("voice")) != QLatin1String("0"));
    engine.rootContext()->setContextProperty(QStringLiteral("appMembersVisible"),
                                             parser.value(QStringLiteral("members")) != QLatin1String("0"));
    engine.rootContext()->setContextProperty(QStringLiteral("appQmlRoot"), qmlRoot);
    engine.rootContext()->setContextProperty(QStringLiteral("appShowSettings"),
                                             parser.isSet(QStringLiteral("settings")));

    // 屏幕采集：image://screenshare/live?f=<frameCount> 供共享页预览
    engine.addImageProvider(QStringLiteral("screenshare"), new ScreenImageProvider(&capture));
    engine.rootContext()->setContextProperty(QStringLiteral("capture"), &capture);
    engine.rootContext()->setContextProperty(QStringLiteral("appShowAdmin"),
                                              parser.isSet(QStringLiteral("admin")));
    // `--admin` 是带值选项：写成裸 `--admin` 时 Qt 会把后面那面旗标吃成值（例如 "--delay"），
    // 这里统一兜底成 general，避免默认落到「删除服务器」这种危险页
    QString adminSection = parser.value(QStringLiteral("admin"));
    if (adminSection.isEmpty() || adminSection.startsWith(QLatin1Char('-')))
        adminSection = QStringLiteral("general");
    engine.rootContext()->setContextProperty(QStringLiteral("appAdminSection"), adminSection);
    engine.rootContext()->setContextProperty(QStringLiteral("appShowShare"),
                                             parser.isSet(QStringLiteral("share")) ||
                                                 parser.isSet(QStringLiteral("share-auto")));
    engine.rootContext()->setContextProperty(QStringLiteral("appShowAddServer"),
                                             parser.isSet(QStringLiteral("add-server")));
    engine.rootContext()->setContextProperty(QStringLiteral("appShowEmoji"),
                                             parser.isSet(QStringLiteral("emoji")));
    engine.rootContext()->setContextProperty(QStringLiteral("appShowSearch"),
                                             parser.isSet(QStringLiteral("search")));
    engine.rootContext()->setContextProperty(QStringLiteral("appSearchQuery"),
                                             parser.value(QStringLiteral("search-query")));
    engine.rootContext()->setContextProperty(QStringLiteral("appShowChannelSettings"),
                                             parser.isSet(QStringLiteral("channel-settings")));
    engine.rootContext()->setContextProperty(QStringLiteral("appChannelSection"),
                                             parser.value(QStringLiteral("channel-section")));
    engine.rootContext()->setContextProperty(QStringLiteral("appLang"),
                                             parser.value(QStringLiteral("lang")));

    // 自检：把随包图标写进头像/服务器图标槽位，并预置两条本机标记，
    // 用于在没有点击自动化的情况下验证「上传 + 设置持久化 + 标记列表渲染」。
    if (parser.isSet(QStringLiteral("seed-demo"))) {
        const QString seedImage = QCoreApplication::applicationDirPath()
                                  + QStringLiteral("/assets/icon.png");
        const QString avatar = windowControl.importImage(QUrl::fromLocalFile(seedImage),
                                                         QStringLiteral("user-avatar"));
        const QString serverIcon = windowControl.importImage(QUrl::fromLocalFile(seedImage),
                                                             QStringLiteral("server-icon-default"));
        if (!avatar.isEmpty())
            windowControl.settingSet(QStringLiteral("profile/avatar"), avatar);
        if (!serverIcon.isEmpty())
            windowControl.settingSet(QStringLiteral("server-icon/default"), serverIcon);
        qInfo("seed-demo: avatar=%s icon=%s", qPrintable(avatar), qPrintable(serverIcon));
    }

    engine.load(QUrl::fromLocalFile(qmlRoot + QStringLiteral("/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 3;

    if (parser.isSet(QStringLiteral("channel-open"))) {
        QObject* const root = engine.rootObjects().constFirst();
        QTimer::singleShot(900, root, [root]() {
            QMetaObject::invokeMethod(root, "uiOpenChannelSettings");
        });
    }

    if (parser.isSet(QStringLiteral("search-cycle"))) {
        QObject* const root = engine.rootObjects().constFirst();
        QTimer::singleShot(700, root, [root]() {
            QMetaObject::invokeMethod(root, "uiSearchCycle");
        });
    }

    if (parser.isSet(QStringLiteral("pick-server"))) {
        const int pickIndex = parser.value(QStringLiteral("pick-server")).toInt();
        QObject* const root = engine.rootObjects().constFirst();
        QTimer::singleShot(900, root, [root, pickIndex]() {
            QMetaObject::invokeMethod(root, "uiPickServer", Q_ARG(QVariant, pickIndex));
        });
    }

    if (parser.isSet(QStringLiteral("channel-menu"))) {
        QObject* const menuRoot = engine.rootObjects().constFirst();
        QTimer::singleShot(1200, menuRoot, [menuRoot]() {
            QMetaObject::invokeMethod(menuRoot, "uiOpenChannelMenu");
        });
    }

    if (parser.isSet(QStringLiteral("paste"))) {
        QObject* const pasteRoot = engine.rootObjects().constFirst();
        QTimer::singleShot(1600, pasteRoot, [pasteRoot]() {
            QMetaObject::invokeMethod(pasteRoot, "uiPaste");
        });
    }

    if (parser.isSet(QStringLiteral("admin-pass"))) {
        const QString adminPass = parser.value(QStringLiteral("admin-pass"));
        QObject* const root = engine.rootObjects().constFirst();
        QTimer::singleShot(1200, root, [root, adminPass]() {
            QMetaObject::invokeMethod(root, "uiAdminAuth", Q_ARG(QVariant, adminPass));
        });
    }

    if (parser.isSet(QStringLiteral("quality"))) {
        const int khz = parser.value(QStringLiteral("quality")).toInt();
        QObject* const root = engine.rootObjects().constFirst();
        QTimer::singleShot(2600, root, [root, khz]() {
            QMetaObject::invokeMethod(root, "uiSetQuality", Q_ARG(QVariant, khz));
        });
    }

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (!window)
        return 4;

    windowControl.attach(window);
    applyNativeFrame(window, !parser.isSet(QStringLiteral("light")));

    // 毛玻璃：窗口底色透明 + DWM Acrylic，侧栏/标题栏半透明时才能透出模糊背景
    const bool glassRequested = !parser.isSet(QStringLiteral("no-glass"));
    const bool glassOk = glassRequested && windowControl.setBackdrop(true);
    if (glassOk)
        window->setColor(Qt::transparent);
    engine.rootContext()->setContextProperty(QStringLiteral("appGlassAvailable"), glassOk);
    qInfo("backdrop: requested=%d available=%d", glassRequested ? 1 : 0, glassOk ? 1 : 0);

    // --anim-demo：无人值守验证窗口动画（与是否自动连接无关）
    if (parser.isSet(QStringLiteral("anim-demo"))) {
        QTimer::singleShot(1500, &windowControl, [&windowControl]() { windowControl.animatedToggleMaximize(); });
        QTimer::singleShot(3200, &windowControl, [&windowControl]() { windowControl.animatedToggleMaximize(); });
        QTimer::singleShot(4800, &windowControl, [&windowControl]() { windowControl.animatedMinimize(); });
        // 从最小化还原：验证 visibilityChanged 触发的回弹动画
        QTimer::singleShot(6200, window, [window]() { window->showNormal(); });
    }

    // 屏幕采集源缩略图（共享页左侧列表的静态预览）
    QTimer::singleShot(420, &capture, [&capture]() { capture.refreshThumbnails(); });
    if (parser.isSet(QStringLiteral("share-auto"))) {
        capture.setPreviewWidth(1280);
        capture.setTargetSize(1920, 1080, 30);
        capture.start(0, 30);
        qInfo().noquote() << "screen capture auto-started:" << capture.sourceName();
    }

#ifdef NEVO_HAVE_CLIENT_CORE
    // 音频设备列表（未连接也能枚举；设置面板打开时会再刷新）
    QTimer::singleShot(360, &netSession, [&netSession]() { netSession.refreshDevices(); });

    if (parser.isSet(QStringLiteral("auto"))) {
        const QString host = parser.value(QStringLiteral("host"));
        const int port = parser.value(QStringLiteral("port")).toInt();
        const QString user = parser.value(QStringLiteral("user"));
        const QString password = parser.value(QStringLiteral("password"));
        QTimer::singleShot(120, &netSession, [&netSession, host, port, user, password]() {
            netSession.connectTo(host, port, user, password);
        });

        // --say：等进入频道后自动说一句话，走 QML 输入框的真实提交路径（发一条即结束）
        QObject* const rootObject = engine.rootObjects().constFirst();
        if (parser.isSet(QStringLiteral("mute"))) {
            auto muteFired = std::make_shared<bool>(false);
            QObject::connect(&netSession, &NetSession::stateChanged, &netSession,
                             [&netSession, muteFired]() {
                                 if (*muteFired || !netSession.inChannel())
                                     return;
                                 *muteFired = true;
                                 netSession.setMuted(true);
                             });
        }
        if (parser.isSet(QStringLiteral("deafen"))) {
            auto deafFired = std::make_shared<bool>(false);
            QObject::connect(&netSession, &NetSession::stateChanged, &netSession,
                             [&netSession, deafFired]() {
                                 if (*deafFired || !netSession.inChannel())
                                     return;
                                 *deafFired = true;
                                 netSession.setDeafened(true);
                             });
        }
    if (parser.isSet(QStringLiteral("leave-after"))) {
            const int delayMs = parser.value(QStringLiteral("leave-after")).toInt();
            auto leaveFired = std::make_shared<bool>(false);
            QObject::connect(&netSession, &NetSession::stateChanged, &netSession,
                             [&netSession, leaveFired, delayMs]() {
                                 if (*leaveFired || !netSession.inChannel())
                                     return;
                                 *leaveFired = true;
                                 QTimer::singleShot(delayMs, &netSession, [&netSession]() {
                                     netSession.leaveChannelNow();
                                 });
                             });
        }
        if (parser.isSet(QStringLiteral("switch-after"))) {
            const QStringList parts = parser.value(QStringLiteral("switch-after")).split(QLatin1Char(':'));
            const int delayMs = parts.value(0).toInt();
            const quint64 targetId = parts.value(1).toULongLong();
            auto switchFired = std::make_shared<bool>(false);
            QObject::connect(&netSession, &NetSession::stateChanged, &netSession,
                             [&netSession, switchFired, delayMs, targetId]() {
                                 if (*switchFired || !netSession.inChannel() || targetId == 0)
                                     return;
                                 *switchFired = true;
                                 QTimer::singleShot(delayMs, &netSession, [&netSession, targetId]() {
                                     qInfo("switch-after: openChannel(%llu)",
                                           static_cast<unsigned long long>(targetId));
                                     netSession.openChannel(targetId);
                                 });
                             });
        }
        const QString attachPath = parser.value(QStringLiteral("attach"));
        const QString sayText = parser.value(QStringLiteral("say"));
        if (!attachPath.isEmpty() && rootObject) {
            const QString label = windowControl.fileLabel(QUrl::fromLocalFile(attachPath));
            // 先挂附件，再把消息交给 QML 走真实提交流程，保证 "[文件]" 一定拼进正文
            QTimer::singleShot(900, rootObject, [rootObject, label, sayText]() {
                if (!QMetaObject::invokeMethod(rootObject, "uiAttach", Q_ARG(QVariant, label))) {
                    qWarning("uiAttach not available on root object");
                    return;
                }
                if (sayText.isEmpty())
                    return;
                QTimer::singleShot(220, rootObject, [rootObject, sayText]() {
                    if (!QMetaObject::invokeMethod(rootObject, "uiSend", Q_ARG(QVariant, sayText)))
                        qWarning("uiSend not available on root object");
                });
            });
        }
        if (!sayText.isEmpty() && attachPath.isEmpty()) {
            auto fired = std::make_shared<bool>(false);
            QObject::connect(&netSession, &NetSession::stateChanged, &netSession,
                             [&netSession, rootObject, sayText, fired]() {
                                 if (*fired || !netSession.inChannel())
                                     return;
                                 *fired = true;
                                 // 走 QML 输入框的真实提交路径（uiSend → Composer.submit → signal submitted）
                                 QTimer::singleShot(300, rootObject, [rootObject, sayText]() {
                                     if (!rootObject
                                         || !QMetaObject::invokeMethod(rootObject, "uiSend",
                                                                       Q_ARG(QVariant, sayText))) {
                                         qWarning("uiSend not available on root object");
                                     }
                                 });
                             });
        }
    }
#endif

    if (parser.isSet(QStringLiteral("width")))
        window->resize(parser.value(QStringLiteral("width")).toInt(), window->height());
    if (parser.isSet(QStringLiteral("height")))
        window->resize(window->width(), parser.value(QStringLiteral("height")).toInt());

    const QString shotPath = parser.value(QStringLiteral("screenshot"));
    if (!shotPath.isEmpty()) {
        const int delay = qMax(100, parser.value(QStringLiteral("delay")).toInt());
        QTimer::singleShot(delay, window, [window, shotPath]() {
            const QImage image = window->grabWindow();
            if (image.isNull() || !image.save(shotPath)) {
                qWarning("failed to write screenshot: %s", qPrintable(shotPath));
                QCoreApplication::exit(5);
                return;
            }
            qInfo("screenshot: %s  %dx%d", qPrintable(shotPath), image.width(), image.height());
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
