// ============================================================
// NetSession — Qt(QML) 与 C++ 客户端核心之间的会话桥
// ------------------------------------------------------------
// 职责：
//   1. 在后台线程驱动 boost::asio::io_context，持有 nevo::ClientCore；
//   2. 把 ClientCore 的回调（状态 / 频道目录 / 成员 / 聊天 / 延迟）整理成
//      QML 直接可用的 QVariantList 模型并投递到 Qt 主线程；
//   3. 把 QML 的交互（连接、进频道、发消息、静音）投递回 io 线程执行。
//
// 线程约定：所有 QVariantList / 字符串状态只在 Qt 主线程读写；
//          所有 ClientCore 调用都通过 asio::post 序列化到 io 线程。
// ============================================================
#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>

namespace nevo {
class ClientCore;
struct ChannelDirectoryEntry;
}  // namespace nevo

class NetSession : public QObject {
    Q_OBJECT

    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY stateChanged)
    Q_PROPERTY(bool inChannel READ inChannel NOTIFY stateChanged)
    Q_PROPERTY(QString stateText READ stateText NOTIFY stateChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)

    Q_PROPERTY(QString serverName READ serverName NOTIFY infoChanged)
    Q_PROPERTY(QString hostName READ hostName NOTIFY infoChanged)
    Q_PROPERTY(QString displayName READ displayName NOTIFY infoChanged)
    Q_PROPERTY(QVariantList channels READ channels NOTIFY channelsChanged)
    Q_PROPERTY(QVariantList memberRows READ memberRows NOTIFY membersChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(QString typing READ typing NOTIFY typingChanged)

    Q_PROPERTY(quint64 activeChannelId READ activeChannelId NOTIFY activeChannelChanged)
    Q_PROPERTY(QString activeChannelName READ activeChannelName NOTIFY activeChannelChanged)
    Q_PROPERTY(int unreadTotal READ unreadTotal NOTIFY channelsChanged)

    Q_PROPERTY(int latency READ latency NOTIFY latencyChanged)
    Q_PROPERTY(bool muted READ muted NOTIFY audioChanged)
    Q_PROPERTY(bool deafened READ deafened NOTIFY audioChanged)

    // 本地麦克风实时峰值电平（0.0–1.0），由音频线程采样、Qt 主线程 60 ms 轮询
    Q_PROPERTY(float inputLevel READ inputLevel NOTIFY inputLevelChanged)
    // 本地 VAD 判定的“正在说话”（同时上报给服务器，用于远端高亮）
    Q_PROPERTY(bool selfSpeaking READ selfSpeaking NOTIFY inputLevelChanged)

    // 音频设备枚举（设置面板的输入/输出设备下拉）
    Q_PROPERTY(QStringList inputDevices READ inputDevices NOTIFY devicesChanged)
    Q_PROPERTY(QStringList outputDevices READ outputDevices NOTIFY devicesChanged)
    Q_PROPERTY(QString currentInputDevice READ currentInputDevice NOTIFY devicesChanged)
    Q_PROPERTY(QString currentOutputDevice READ currentOutputDevice NOTIFY devicesChanged)

    // 管理页：全服务器成员（跨频道并集）、客户端事件日志、本次会话的封禁记录、域备注
    Q_PROPERTY(QVariantList allMembers READ allMembers NOTIFY membersChanged)
    Q_PROPERTY(QStringList logs READ logs NOTIFY logsChanged)
    Q_PROPERTY(QVariantList bans READ bans NOTIFY bansChanged)
    Q_PROPERTY(QString serverNickname READ serverNickname WRITE setServerNickname NOTIFY profileChanged)
    Q_PROPERTY(QString serverIntro READ serverIntro WRITE setServerIntro NOTIFY profileChanged)
    // 服务器显示名：本机改名优先，否则回退服务端名称（仅本地生效）
    Q_PROPERTY(QString serverTitle READ serverTitle WRITE setServerTitle NOTIFY infoChanged)
    // 本机记住的服务器列表（启动后由用户点选，不再自动连接）
    Q_PROPERTY(QVariantList knownServers READ knownServers NOTIFY knownServersChanged)
    Q_PROPERTY(bool isAdmin READ isAdmin NOTIFY adminChanged)
    Q_PROPERTY(QString adminState READ adminState NOTIFY adminChanged)

public:
    explicit NetSession(QObject* parent = nullptr);
    ~NetSession() override;

    QString state() const { return state_; }
    bool connected() const {
        return state_ == QLatin1String("connected") || state_ == QLatin1String("inChannel");
    }
    bool inChannel() const { return state_ == QLatin1String("inChannel"); }
    QString stateText() const;
    QString errorText() const { return errorText_; }

    QString serverName() const { return serverName_; }
    QString hostName() const { return host_; }
    QString displayName() const { return displayName_; }
    QVariantList channels() const { return channels_; }
    QVariantList memberRows() const { return memberRows_; }
    QVariantList messages() const { return messages_; }
    QString typing() const { return typing_; }

    quint64 activeChannelId() const { return activeChannelId_; }
    QString activeChannelName() const { return activeChannelName_; }
    int unreadTotal() const { return unreadTotal_; }

    int latency() const { return latency_; }

    float inputLevel() const { return inputLevel_; }
    bool selfSpeaking() const { return selfSpeaking_; }
    bool muted() const { return muted_; }
    bool deafened() const { return deafened_; }

    QStringList inputDevices() const { return inputDevices_; }
    QStringList outputDevices() const { return outputDevices_; }
    QString currentInputDevice() const { return currentInput_; }
    QString currentOutputDevice() const { return currentOutput_; }

    /// 连接并登录（异步；结果通过 stateChanged / errorTextChanged 反映）
    Q_INVOKABLE void connectTo(const QString& host, int port, const QString& user,
                               const QString& password = QString());
    Q_INVOKABLE void disconnectFromServer();

    /// 进入频道（同一频道同时承载文字与语音）
    Q_INVOKABLE void openChannel(qint64 channelId);
    Q_INVOKABLE void leaveChannelNow();
    /// 向当前频道发送文字消息
    Q_INVOKABLE void sendMessage(const QString& text);

    Q_INVOKABLE void setMuted(bool muted);
    Q_INVOKABLE void setDeafened(bool deafened);

    /// 仅用于自动化回归：绕过真实麦克风注入电平/说话状态（-1 表示关闭模拟）
    Q_INVOKABLE void setSimulatedLevel(float level);
    Q_INVOKABLE void setSimulatedSpeaking(int speaking);

    /// 按名称选择音频设备（连接成功后生效；名称为空则用系统默认）
    Q_INVOKABLE void selectInput(const QString& name);
    Q_INVOKABLE void selectOutput(const QString& name);

    /// 重新枚举音频设备；结果通过 devicesChanged 通知（未连接也可调用）
    Q_INVOKABLE void refreshDevices();
    /// 设备列表语义的别名（QML 设置面板使用）
    Q_INVOKABLE void selectInputDevice(const QString& name) { selectInput(name); }
    Q_INVOKABLE void selectOutputDevice(const QString& name) { selectOutput(name); }
    Q_INVOKABLE void clearError();

    // --- 管理动作（服务端有权限校验，动作失败会通过 adminResult 回报） ---
    QVariantList allMembers() const { return allMemberRows_; }
    QStringList logs() const { return logs_; }
    QVariantList bans() const { return banRows_; }
    QString serverNickname() const;
    void setServerNickname(const QString& value);
    QString serverIntro() const;
    void setServerIntro(const QString& value);
    QString serverTitle() const;
    void setServerTitle(const QString& value);
    QVariantList knownServers() const { return knownServers_; }
    bool isAdmin() const { return isAdmin_; }
    QString adminState() const { return adminState_; }
    Q_INVOKABLE void connectSaved(const QString& host, int port, const QString& user);
    Q_INVOKABLE void forgetSaved(const QString& host);
    // 频道设置：改名/新建/删除（走真实协议），其余项仅本机
    Q_INVOKABLE void renameChannel(qint64 id, const QString& name);
    Q_INVOKABLE void createChannel(const QString& name, qint64 parentId = 0);
    Q_INVOKABLE void authenticateAdmin(const QString& password);
    Q_INVOKABLE void clearAdmin();
    Q_INVOKABLE void deleteChannel(qint64 id);

    /// 设置频道采样率（仅管理员，服务端保存并广播给所有客户端）
    Q_INVOKABLE void setChannelQuality(qint64 id, int sampleRate);
    Q_INVOKABLE void clearLogs();
    Q_INVOKABLE void kickUser(qint64 userId, const QString& reason = QString());
    Q_INVOKABLE void banUser(qint64 userId, const QString& reason = QString());
    Q_INVOKABLE void setAdminFlag(qint64 userId, bool on);
    Q_INVOKABLE void unban(qint64 userId);
    Q_INVOKABLE void forgetServer();

signals:


    void inputLevelChanged();    void stateChanged();
    void errorTextChanged();
    void infoChanged();
    void channelsChanged();
    void membersChanged();
    void messagesChanged();
    void typingChanged();
    void activeChannelChanged();
    void latencyChanged();
    void audioChanged();
    void devicesChanged();
    void logsChanged();
    void bansChanged();
    void profileChanged();
    void knownServersChanged();
    void adminResult(bool ok, const QString& message);
    void adminChanged();

    /// 调试日志（QML 可挂日志面板）
    void logged(const QString& line);

public:
    /// 由 main.cpp 调用：连接成功后自动进入第一个子频道
    void setAutoJoin(bool on) { autoJoin_ = on; }

    /// 自动进入指定频道（0 表示沿用默认的大厅优先策略）
    void setAutoJoinChannel(quint64 channelId) { autoJoinChannel_ = channelId; }

    /// 服务器显示名（服务端协议不下发，由命令行/界面注入）
    void setServerName(const QString& name) {
        if (name.isEmpty()) return;
        serverName_ = name;
    }

private:
    struct ChatLine {
        quint64 channelId = 0;
        quint64 senderId = 0;
        quint64 timestamp = 0;
        QString author;
        QString body;
        QString time;
        bool mine = false;
    };

    struct UnreadEntry {
        quint64 channelId = 0;
        int count = 0;
    };

    void ensureCore();
    void startIo();
    void stopIo();

    void onStateFromCore(int newState);
    void onDirectoryFromCore(std::vector<nevo::ChannelDirectoryEntry> dir);
    void onChatFromCore(quint64 senderId, QString senderName, quint64 channelId, QString text,
                        quint64 timestamp);
    void onLatencyFromCore(int ms);
    void onErrorFromCore(int code, QString message);
    void onSpeakingFromCore(quint64 userId, bool speaking);

    void pollAudio();
    void startLevelTimer();
    void stopLevelTimer();

    void publishChannels();
    void publishMembers();
    void publishAllMembers();
    void appendLog(const QString& text);
    void publishMessages();
    void appendSystemLine(const QString& text);
    void setState(const QString& state);
    void setError(const QString& text);

    QString formatTime(quint64 epochMs) const;

    // --- io 线程 ---
    boost::asio::io_context io_;
    std::vector<std::thread> ioThreads_;
    std::unique_ptr<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>> work_;
    std::unique_ptr<nevo::ClientCore> core_;
    std::atomic<bool> closed_{false};
    bool reportedInChannel_ = false;
    qint64 lastSpeakReportMs_ = 0;
    bool autoJoin_ = false;
    quint64 autoJoinChannel_ = 0;

    // --- Qt 线程状态 ---
    QString state_ = QStringLiteral("disconnected");
    QString errorText_;
    QString serverName_ = QStringLiteral("NEVO 服务器");
    QString displayName_;
    QVariantList channels_;
    QVariantList memberRows_;
    QVariantList allMemberRows_;
    QStringList logs_;
    QVariantList banRows_;
    QString serverNickname_;
    QString serverIntro_;
    QString serverTitle_;
    QVariantList knownServers_;
    bool isAdmin_ = false;
    QString adminState_ = QStringLiteral("未验证");
    void reloadKnownServers();
    QVariantList messages_;
    QString typing_;
    quint64 activeChannelId_ = 0;
    QString activeChannelName_;
    int unreadTotal_ = 0;
    int latency_ = -1;
    bool muted_ = false;
    bool deafened_ = false;

    QString inputName_;
    QStringList inputDevices_;
    QStringList outputDevices_;
    QString currentInput_;
    QString currentOutput_;
    QString outputName_;

    QTimer* levelTimer_ = nullptr;
    float simLevel_ = -1.0f;
    int simSpeaking_ = -1;

    float inputLevel_ = 0.0f;
    bool selfSpeaking_ = false;

    std::vector<nevo::ChannelDirectoryEntry> directory_;
    std::vector<ChatLine> chats_;
    std::vector<UnreadEntry> unreadByChannel_;
    QString host_;
    int port_ = 24430;
};
