#include "netsession.h"

#include <QDateTime>
#include <QMetaObject>
#include <QSet>
#include <QSettings>
#include <QTime>
#include <QTimer>
#include <QtDebug>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/post.hpp>

#include <algorithm>
#include <utility>

#include "nevo/client/ClientCore.h"
#include "nevo/core/common/Types.h"

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString stateKey(nevo::ClientState s) {
    switch (s) {
        case nevo::ClientState::Connecting: return QStringLiteral("connecting");
        case nevo::ClientState::Connected: return QStringLiteral("connected");
        case nevo::ClientState::InChannel: return QStringLiteral("inChannel");
        case nevo::ClientState::Disconnected:
        default: return QStringLiteral("disconnected");
    }
}

}  // namespace

NetSession::NetSession(QObject* parent) : QObject(parent) { reloadKnownServers(); }

NetSession::~NetSession() {
    closed_ = true;
    if (core_ && !ioThreads_.empty()) {
        boost::asio::post(io_, [this] {
            if (core_) core_->disconnect();
        });
    }
    stopIo();
    core_.reset();
}

// ---------------------------------------------------------------- 生命周期

void NetSession::ensureCore() {
    if (core_) return;

    core_ = std::make_unique<nevo::ClientCore>(io_);

    core_->onStateChanged = [this](nevo::ClientState new_state, nevo::ClientState /*old*/) {
        const int s = static_cast<int>(new_state);
        QMetaObject::invokeMethod(this, [this, s] { onStateFromCore(s); }, Qt::QueuedConnection);
    };

    core_->onChannelDirectory = [this](const std::vector<nevo::ChannelDirectoryEntry>& dir) {
        auto copy = dir;
        QMetaObject::invokeMethod(
            this, [this, copy]() mutable { onDirectoryFromCore(std::move(copy)); }, Qt::QueuedConnection);
    };

    core_->onChatMessage = [this](uint64_t sender_id, const std::string& sender_name, uint64_t channel_id,
                                  const std::string& text, uint64_t timestamp) {
        const QString name = qs(sender_name);
        const QString body = qs(text);
        QMetaObject::invokeMethod(
            this,
            [this, sender_id, name, channel_id, body, timestamp] {
                onChatFromCore(sender_id, name, channel_id, body, timestamp);
            },
            Qt::QueuedConnection);
    };

    core_->onLatencyUpdate = [this](int ms) {
        QMetaObject::invokeMethod(this, [this, ms] { onLatencyFromCore(ms); }, Qt::QueuedConnection);
    };

    core_->onError = [this](nevo::ResultCode code, const std::string& message) {
        const int c = static_cast<int>(code);
        const QString msg = qs(message);
        QMetaObject::invokeMethod(this, [this, c, msg] { onErrorFromCore(c, msg); }, Qt::QueuedConnection);
    };

    core_->onUserSpeaking = [this](nevo::UserId user_id, bool speaking) {
        const quint64 id = user_id.value;
        QMetaObject::invokeMethod(this, [this, id, speaking] { onSpeakingFromCore(id, speaking); },
                                  Qt::QueuedConnection);
    };

    core_->onServerMessage = [this](const std::string& message) {
        const QString msg = qs(message);
        QMetaObject::invokeMethod(this, [this, msg] { appendSystemLine(msg); }, Qt::QueuedConnection);
    };

    // 管理动作的最终结果（服务端会做权限校验，失败也必须让界面看到）
    core_->onAdminActionResult = [this](bool ok, const std::string& message) {
        const QString msg = qs(message);
        QMetaObject::invokeMethod(
            this,
            [this, ok, msg] {
                if (!msg.isEmpty()) appendLog(QStringLiteral("%1 · %2").arg(ok ? QStringLiteral("成功") : QStringLiteral("失败"), msg));
                emit adminResult(ok, msg);
            },
            Qt::QueuedConnection);
    };

    // 管理员密码校验结果：成功即进入管理员模式（服务端把 group_id 提升为 1）
    core_->onAdminAuthResult = [this](bool ok, const std::string& message) {
        const QString msg = qs(message);
        QMetaObject::invokeMethod(
            this,
            [this, ok, msg] {
                isAdmin_ = ok;
                adminState_ = ok ? QStringLiteral("已激活")
                                 : (msg.isEmpty() ? QStringLiteral("激活失败") : msg);
                appendLog(ok ? QStringLiteral("管理员权限已激活")
                             : QStringLiteral("管理员激活失败 · %1").arg(msg));
                emit adminChanged();
            },
            Qt::QueuedConnection);
    };
}

void NetSession::startIo() {
    if (!ioThreads_.empty()) return;
    if (io_.stopped()) io_.restart();
    work_ = std::make_unique<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>>(
        boost::asio::make_work_guard(io_));
    // ClientCore::connect() 用 std::future::wait_for 等登录响应，会阻塞调用它的
    // 线程；单线程 io_context 会因此饿死读循环（表现为登录必然超时），
    // 所以这里起一个小线程池，让 I/O 与等待并行。
    for (int i = 0; i < 4; ++i) {
        ioThreads_.emplace_back([this] {
            try {
                io_.run();
            } catch (const std::exception& e) {
                qWarning() << "NetSession io thread stopped:" << e.what();
            }
        });
    }
}

void NetSession::stopIo() {
    if (work_) work_->reset();
    io_.stop();
    for (auto& t : ioThreads_) {
        if (t.joinable()) t.join();
    }
    ioThreads_.clear();
    work_.reset();
}

// ---------------------------------------------------------------- QML 入口

void NetSession::connectTo(const QString& host, int port, const QString& user, const QString& password) {
    if (state_ != QLatin1String("disconnected")) {
        return;
    }

    ensureCore();
    startIo();

    host_ = host;
    port_ = port;
    displayName_ = user;
    setError(QString());
    setState(QStringLiteral("connecting"));
    emit infoChanged();

    // 每个域一份本地备注（服务端没有备注字段，只能存本地）
    QSettings profile(QStringLiteral("NEVO"), QStringLiteral("client-qt"));
    const QString key = QStringLiteral("servers/%1").arg(host);
    serverNickname_ = profile.value(key + QStringLiteral("/nickname")).toString();
    serverIntro_ = profile.value(key + QStringLiteral("/intro")).toString();
    serverTitle_ = profile.value(key + QStringLiteral("/name")).toString();
    emit profileChanged();

    // 记住这台服务器：下次启动不再自动连接，由用户在服务器栏里点选
    profile.setValue(key + QStringLiteral("/port"), port);
    profile.setValue(key + QStringLiteral("/user"), user);
    profile.setValue(key + QStringLiteral("/seen"), QDateTime::currentDateTime().toString(Qt::ISODate));
    profile.sync();
    reloadKnownServers();

    appendLog(QStringLiteral("连接 %1:%2 · 用户 %3").arg(host).arg(port).arg(user));

    const std::string h = host.toStdString();
    const std::string u = user.toStdString();
    const std::string p = password.toStdString();
    const auto tcp_port = static_cast<uint16_t>(port);

    if (qEnvironmentVariableIsSet("NEVO_DEBUG")) {
        boost::asio::post(io_, [this] {
            if (!core_) return;
            for (const auto& d : core_->enumerateInputDevices()) {
                qInfo("audio: in  %s%s", d.name.c_str(), d.is_default ? "  [default]" : "");
            }
            for (const auto& d : core_->enumerateOutputDevices()) {
                qInfo("audio: out %s%s", d.name.c_str(), d.is_default ? "  [default]" : "");
            }
        });
    }

    boost::asio::post(io_, [this, h, u, p, tcp_port] {
        boost::asio::co_spawn(
            io_,
            [this, h, u, p, tcp_port]() -> boost::asio::awaitable<void> {
                auto result = co_await core_->connect(h, tcp_port, u, p);
                if (!result.ok()) {
                    const QString msg = qs(result.error().message());
                    QMetaObject::invokeMethod(
                        this,
                        [this, msg] {
                            setError(msg.isEmpty() ? QStringLiteral("连接失败") : msg);
                            setState(QStringLiteral("disconnected"));
                        },
                        Qt::QueuedConnection);
                }
            },
            boost::asio::detached);
    });

    startLevelTimer();

    // 服务端 10s 内没回 LoginResponse 时 ClientCore 自己会失败，这里再兜一层 UI 状态
    QTimer::singleShot(13000, this, [this] {
        if (state_ == QLatin1String("connecting")) {
            setError(QStringLiteral("连接超时：服务器没有响应登录请求"));
            setState(QStringLiteral("disconnected"));
        }
    });
}

void NetSession::disconnectFromServer() {
    if (core_ && !ioThreads_.empty()) {
        boost::asio::post(io_, [this] {
            if (core_) core_->disconnect();
        });
    }
    activeChannelId_ = 0;
    activeChannelName_.clear();
    directory_.clear();
    chats_.clear();
    unreadTotal_ = 0;
    latency_ = -1;
    muted_ = false;
    deafened_ = false;
    stopLevelTimer();
    if (inputLevel_ != 0.0f || selfSpeaking_) {
        inputLevel_ = 0.0f;
        selfSpeaking_ = false;
        emit inputLevelChanged();
    }

    publishChannels();
    publishMembers();
    publishMessages();
    emit activeChannelChanged();
    emit latencyChanged();
    emit audioChanged();
    setState(QStringLiteral("disconnected"));
}

void NetSession::openChannel(qint64 channelId) {
    if (qEnvironmentVariableIsSet("NEVO_DEBUG")) {
        qInfo("openChannel id=%llu", static_cast<unsigned long long>(channelId));
    }
    if (!connected() || channelId <= 0) return;

    const auto id = static_cast<quint64>(channelId);
    activeChannelId_ = id;

    // 先清空：否则切到目录里没有的 id 时会残留上一个频道的名字
    activeChannelName_.clear();
    for (const auto& entry : directory_) {
        if (entry.channel_id == id) {
            activeChannelName_ = qs(entry.name);
            break;
        }
    }
    if (activeChannelName_.isEmpty()) activeChannelName_ = QStringLiteral("频道 %1").arg(id);

    for (auto& unread : unreadByChannel_) {
        if (unread.channelId == id) unread.count = 0;
    }

    publishChannels();
    publishMembers();
    publishMessages();
    emit activeChannelChanged();

    boost::asio::post(io_, [this, id] {
        boost::asio::co_spawn(
            io_,
            [this, id]() -> boost::asio::awaitable<void> {
                auto result = co_await core_->joinChannel(nevo::ChannelId(id));
                if (!result.ok()) {
                    const QString msg = qs(result.error().message());
                    QMetaObject::invokeMethod(
                        this,
                        [this, msg] { setError(QStringLiteral("进入频道失败：%1").arg(msg)); },
                        Qt::QueuedConnection);
                }
            },
            boost::asio::detached);
    });
}

void NetSession::leaveChannelNow() {
    reportedInChannel_ = false;
    if (!core_)
        return;
    if (qEnvironmentVariableIsSet("NEVO_DEBUG"))
        qInfo("leaveChannelNow");
    boost::asio::post(io_, [this] {
        if (closed_.load() || !core_)
            return;
        boost::asio::co_spawn(io_, [this]() -> boost::asio::awaitable<void> {
            co_await core_->leaveChannel();
            co_return;
        }, boost::asio::detached);
    });
}

void NetSession::sendMessage(const QString& text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) return;

    if (!connected()) {
        appendSystemLine(QStringLiteral("未连接到服务器，消息没有发送"));
        return;
    }

    const std::string body = trimmed.toStdString();
    const auto channel = activeChannelId_;
    boost::asio::post(io_, [this, body, channel] {
        core_->sendChatMessage(body, channel);
    });
}

void NetSession::setMuted(bool muted) {
    muted_ = muted;
    publishMembers();
    emit audioChanged();
    if (core_ && !ioThreads_.empty()) {
        boost::asio::post(io_, [this, muted] {
            if (core_) core_->setMuted(muted);
        });
    }
}

void NetSession::setDeafened(bool deafened) {
    deafened_ = deafened;
    // 与 ClientCore 行为一致：闭麦（deafen）会连带静音（mute）
    if (deafened) muted_ = true;
    publishMembers();
    emit audioChanged();
    if (core_ && !ioThreads_.empty()) {
        boost::asio::post(io_, [this, deafened] {
            if (core_) core_->setDeafened(deafened);
        });
    }
}

void NetSession::clearError() {
    if (errorText_.isEmpty()) return;
    errorText_.clear();
    emit errorTextChanged();
}

// ---------------------------------------------------------------- core 回调

void NetSession::onStateFromCore(int newState) {
    const auto st = static_cast<nevo::ClientState>(newState);
    setState(stateKey(st));
    if (st != nevo::ClientState::InChannel)
        reportedInChannel_ = false;

    if (st == nevo::ClientState::Connected || st == nevo::ClientState::InChannel) {
        // 连接后按命令行指定的名称切音频设备（默认设备常是未插入的耳麦，采到全是静音）
        if (!inputName_.isEmpty() || !outputName_.isEmpty()) {
            const std::string in = inputName_.toStdString();
            const std::string out = outputName_.toStdString();
            inputName_.clear();
            outputName_.clear();
            boost::asio::post(io_, [this, in, out] {
                if (closed_.load() || !core_) return;
                if (!in.empty()) {
                    auto r = core_->selectInputDeviceByName(in);
                    qInfo("audio: select input '%s' -> %s", in.c_str(),
                          r.ok() ? "ok" : r.error().message().c_str());
                }
                if (!out.empty()) {
                    auto r = core_->selectOutputDeviceByName(out);
                    qInfo("audio: select output '%s' -> %s", out.c_str(),
                          r.ok() ? "ok" : r.error().message().c_str());
                }
            });
        }

        // 登录成功后服务端会立刻推 ChannelListUpdate；目录到了再决定自动进频道
        if (autoJoin_ && activeChannelId_ == 0 && !directory_.empty()) {
            quint64 target = 0;
            if (autoJoinChannel_ != 0) {
                for (const auto& entry : directory_) {
                    if (entry.channel_id == autoJoinChannel_) {
                        target = entry.channel_id;
                        break;
                    }
                }
            }
            if (target == 0) {
                for (const auto& entry : directory_) {
                    if (entry.channel_id == 2) {  // 大厅：默认入口
                        target = entry.channel_id;
                        break;
                    }
                }
            }
            if (target == 0) {
                for (const auto& entry : directory_) {
                    if (entry.parent_id != 0) {
                        target = entry.channel_id;
                        break;
                    }
                }
            }
            if (target == 0 && !directory_.empty()) target = directory_.front().channel_id;
            if (target != 0) openChannel(static_cast<qint64>(target));
        }
    }

    if (st == nevo::ClientState::Connected) appendLog(QStringLiteral("已连接 %1").arg(serverName_));
    if (st == nevo::ClientState::InChannel)
        appendLog(QStringLiteral("已加入频道 %1").arg(activeChannelName_.isEmpty() ? QStringLiteral("—") : activeChannelName_));

    if (st == nevo::ClientState::Disconnected) {
        latency_ = -1;
        emit latencyChanged();
        appendLog(QStringLiteral("已断开连接"));
        allMemberRows_.clear();
        publishMembers();
    }
}

void NetSession::onDirectoryFromCore(std::vector<nevo::ChannelDirectoryEntry> dir) {
    directory_ = std::move(dir);

    // 清理已不存在的频道 unread 记录
    for (auto it = unreadByChannel_.begin(); it != unreadByChannel_.end();) {
        bool found = false;
        for (const auto& entry : directory_) {
            if (entry.channel_id == it->channelId) {
                found = true;
                break;
            }
        }
        it = found ? it + 1 : unreadByChannel_.erase(it);
    }

    if (activeChannelName_.isEmpty() || activeChannelId_ == 0) {
        for (const auto& entry : directory_) {
            if (entry.channel_id == activeChannelId_) activeChannelName_ = qs(entry.name);
        }
    }

    publishChannels();
    publishMembers();
    emit activeChannelChanged();

    if (autoJoin_ && activeChannelId_ == 0 && (state_ == QLatin1String("connected"))) {
        quint64 target = 0;
        for (const auto& entry : directory_) {
            if (entry.channel_id == 2) {  // 大厅优先
                target = entry.channel_id;
                break;
            }
        }
        if (target == 0) {
            for (const auto& entry : directory_) {
                if (entry.parent_id != 0) {
                    target = entry.channel_id;
                    break;
                }
            }
        }
        if (target != 0) openChannel(static_cast<qint64>(target));
    }
}

void NetSession::onChatFromCore(quint64 senderId, QString senderName, quint64 channelId, QString text,
                                quint64 timestamp) {
    ChatLine line;
    line.channelId = channelId;
    line.senderId = senderId;
    line.author = senderName.isEmpty() ? QStringLiteral("用户 %1").arg(senderId) : senderName;
    line.body = text;
    line.timestamp = timestamp;
    line.time = timestamp > 0 ? formatTime(timestamp) : QDateTime::currentDateTime().toString("HH:mm");
    line.mine = senderName == displayName_;

    chats_.push_back(line);

    if (channelId != activeChannelId_) {
        bool bumped = false;
        for (auto& unread : unreadByChannel_) {
            if (unread.channelId == channelId) {
                ++unread.count;
                bumped = true;
                break;
            }
        }
        if (!bumped) unreadByChannel_.push_back({channelId, 1});
    }

    publishChannels();
    publishMessages();
}

void NetSession::onLatencyFromCore(int ms) {
    if (latency_ == ms) return;
    latency_ = ms;
    emit latencyChanged();
}

void NetSession::onErrorFromCore(int /*code*/, QString message) {
    setError(message.isEmpty() ? QStringLiteral("发生未知错误") : message);
}

void NetSession::selectInput(const QString& name) {
    inputName_ = name;
    if (state_ != QLatin1String("connected") && state_ != QLatin1String("inChannel")) return;
    const std::string n = name.toStdString();
    boost::asio::post(io_, [this, n] {
        if (!closed_.load() && core_ && !n.empty()) core_->selectInputDeviceByName(n);
    });
}

void NetSession::selectOutput(const QString& name) {
    outputName_ = name;
    if (state_ != QLatin1String("connected") && state_ != QLatin1String("inChannel")) return;
    const std::string n = name.toStdString();
    boost::asio::post(io_, [this, n] {
        if (!closed_.load() && core_ && !n.empty()) core_->selectOutputDeviceByName(n);
    });
}

// ---------------------------------------------------------------- 音频电平

void NetSession::startLevelTimer() {
    if (!levelTimer_) {
        levelTimer_ = new QTimer(this);
        levelTimer_->setInterval(60);
        levelTimer_->setTimerType(Qt::CoarseTimer);
        connect(levelTimer_, &QTimer::timeout, this, &NetSession::pollAudio);
    }
    if (!levelTimer_->isActive()) levelTimer_->start();
}

void NetSession::stopLevelTimer() {
    if (levelTimer_) levelTimer_->stop();
}

void NetSession::setSimulatedLevel(float level) {
    simLevel_ = level;
}

void NetSession::setSimulatedSpeaking(int speaking) {
    simSpeaking_ = speaking;
}

void NetSession::pollAudio() {
    if (!core_) return;

    // 1) 峰值电平：AudioEngine 内部是 atomic<float>，可直接跨线程读
    //    （simLevel_ >= 0 时为自动化回归的注入值）
    const float level = simLevel_ >= 0.0f ? simLevel_ : core_->getCurrentInputLevel();
    if (std::fabs(level - inputLevel_) > 0.01f) {
        inputLevel_ = level;
        emit inputLevelChanged();
    }

    // 2) VAD 说话状态：翻转时才上报，避免刷协议
    bool speaking = core_->audioEngine().isSpeaking();
    if (simSpeaking_ == 1) {
        speaking = true;
    } else if (simSpeaking_ == 0) {
        speaking = false;
    } else if (simSpeaking_ == 2) {
        // 回归用：每 2 秒翻转一次，便于观察远端高亮与协议往返
        speaking = (QDateTime::currentMSecsSinceEpoch() / 2000) % 2 == 0;
    }
    if (qEnvironmentVariableIsSet("NEVO_DEBUG")) {
        static int tick = 0;
        if (++tick % 8 == 0) {
            qInfo("audio: level=%.3f speaking=%d", static_cast<double>(level),
                  speaking ? 1 : 0);
        }
    }
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (speaking != selfSpeaking_) {
        selfSpeaking_ = speaking;
        qInfo("audio: speaking -> %s", speaking ? "on" : "off");
        emit inputLevelChanged();
        // 只在频道内上报：入频道前发 UserSpeaking，服务端没有同频道成员可转发
        if (inChannel()) {
            lastSpeakReportMs_ = nowMs;
            boost::asio::post(io_, [this, speaking] {
                if (!closed_.load() && core_) core_->setSpeakingState(speaking);
            });
        }
    }

    // 刚进频道时补报一次当前状态
    if (inChannel() && !reportedInChannel_) {
        reportedInChannel_ = true;
        lastSpeakReportMs_ = nowMs;
        const bool current = selfSpeaking_;
        boost::asio::post(io_, [this, current] {
            if (!closed_.load() && core_) core_->setSpeakingState(current);
        });
    } else if (inChannel() && selfSpeaking_ && nowMs - lastSpeakReportMs_ > 2000) {
        // 说话中每 2 秒重报一次：后进频道的人只能靠广播知道谁在说话，
        // 服务端不会补发历史状态，所以这里做一次轻量保活（每个说话人 0.5 msg/s）。
        lastSpeakReportMs_ = nowMs;
        boost::asio::post(io_, [this] {
            if (!closed_.load() && core_) core_->setSpeakingState(true);
        });
    }
}

void NetSession::onSpeakingFromCore(quint64 userId, bool speaking) {
    bool matched = false;
    for (auto& entry : directory_) {
        for (auto& member : entry.members) {
            if (member.id == userId) {
                member.speaking = speaking;
                matched = true;
            }
        }
    }
    if (qEnvironmentVariableIsSet("NEVO_DEBUG")) {
        qInfo("speaking: id=%llu on=%d matched=%d active=%llu",
              static_cast<unsigned long long>(userId), speaking ? 1 : 0, matched ? 1 : 0,
              static_cast<unsigned long long>(activeChannelId_));
    }
    publishMembers();
}

// ---------------------------------------------------------------- 模型发布

void NetSession::publishChannels() {
    QVariantList out;

    // 协议没有「文字/语音」字段：先看父分类名字（语音频道 / voice），再看是否有成员在频道里
    auto categoryIsVoice = [](const std::string& name) {
        return name.find("语音") != std::string::npos
            || name.find("voice") != std::string::npos
            || name.find("Voice") != std::string::npos;
    };

    auto pushRow = [&](const nevo::ChannelDirectoryEntry& e, bool voiceByCategory) {
        QVariantMap row;
        // 分类名优先；没有分类（顶层叶子）时才用“有人在里面”兜底
        const bool voice = voiceByCategory || (e.parent_id == 0 && !e.members.empty());
        row["kind"] = voice ? QStringLiteral("voice") : QStringLiteral("text");
        row["name"] = qs(e.name);

        QVariantList voiceNames;
        for (const auto& m : e.members) {
            if (voiceNames.size() >= 3) break;
            voiceNames.append(QString::fromStdString(m.name));
        }
        row["voiceNames"] = voiceNames;
        row["id"] = QVariant::fromValue<qulonglong>(e.channel_id);
        row["voiceUsers"] = static_cast<int>(e.members.size());
        row["locked"] = false;
        row["sampleRate"] = static_cast<int>(e.sample_rate);

        int unread = 0;
        for (const auto& u : unreadByChannel_) {
            if (u.channelId == e.channel_id) unread = u.count;
        }
        row["unread"] = unread;
        out.append(row);
    };

    // 服务端下发的频道顺序与 id 相反，这里按 id 升序重建，保证 UI 稳定可预期
    std::vector<nevo::ChannelDirectoryEntry> ordered = directory_;
    std::sort(ordered.begin(), ordered.end(),
              [](const nevo::ChannelDirectoryEntry& a, const nevo::ChannelDirectoryEntry& b) {
                  return a.channel_id < b.channel_id;
              });

    for (const auto& entry : ordered) {
        if (entry.parent_id != 0) continue;

        bool hasChild = false;
        for (const auto& child : ordered) {
            if (child.parent_id == entry.channel_id) {
                hasChild = true;
                break;
            }
        }

        if (!hasChild) {
            pushRow(entry, categoryIsVoice(entry.name));
            continue;
        }

        QVariantMap category;
        category["kind"] = QStringLiteral("category");
        category["name"] = qs(entry.name);
        category["id"] = QVariant::fromValue<qulonglong>(entry.channel_id);
        out.append(category);

        const bool voiceCategory = categoryIsVoice(entry.name);
        for (const auto& child : ordered) {
            if (child.parent_id == entry.channel_id) pushRow(child, voiceCategory);
        }
    }

    int total = 0;
    for (const auto& u : unreadByChannel_) total += u.count;
    unreadTotal_ = total;

    channels_ = out;
    emit channelsChanged();
}

void NetSession::publishMembers() {
    QVariantList rows;

    auto appendHeader = [&](const QString& label) {
        QVariantMap header;
        header["type"] = QStringLiteral("header");
        header["label"] = label;
        rows.append(header);
    };

    auto appendMember = [&](const nevo::ChannelDirectoryEntry::Member& m) {
        QVariantMap row;
        row["type"] = QStringLiteral("row");
        row["name"] = m.name.empty() ? QStringLiteral("用户 %1").arg(m.id) : qs(m.name);
        row["subtitle"] = m.group_id <= 2 ? QStringLiteral("管理员") : QString();
        row["online"] = true;
        row["speaking"] = m.speaking;
        row["muted"] = m.muted;
        row["deafened"] = m.deafened;
        // 服务端只广播 muted（没有 deafen 的线上消息），自己的闭麦状态用本地值补齐
        const bool isSelf = !displayName_.isEmpty() && row["name"].toString() == displayName_;
        row["self"] = isSelf;
        if (isSelf) {
            row["muted"] = muted_;
            row["deafened"] = deafened_;
        }
        rows.append(row);
    };

    int inChannel = 0;
    for (const auto& entry : directory_) {
        if (entry.channel_id != activeChannelId_) continue;
        inChannel = static_cast<int>(entry.members.size());
        for (const auto& m : entry.members) appendMember(m);
    }

    if (inChannel == 0) {
        appendHeader(QStringLiteral("暂无成员"));
    }

    publishAllMembers();
    memberRows_ = rows;
    emit membersChanged();
}

static QString escapeHtml(const QString& in) {
    QString out;
    out.reserve(in.size() + 16);
    for (const QChar c : in) {
        switch (c.unicode()) {
        case u'&': out += QStringLiteral("&amp;"); break;
        case u'<': out += QStringLiteral("&lt;"); break;
        case u'>': out += QStringLiteral("&gt;"); break;
        case u'"': out += QStringLiteral("&quot;"); break;
        default: out += c; break;
        }
    }
    return out;
}

// 把正文里的 @我 包成强调色，其余部分做 HTML 转义（防止消息里的尖括号被当成富文本解析）
static QString mentionRich(const QString& text, const QString& me) {
    QString html = escapeHtml(text);
    if (me.isEmpty())
        return html;
    const QString needle = QStringLiteral("@") + escapeHtml(me);
    const QString span = QStringLiteral("<font color=\"#0a84ff\">") + needle + QStringLiteral("</font>");
    html.replace(needle, span);
    return html;
}

void NetSession::publishMessages() {
    QVariantList out;
    const ChatLine* prev = nullptr;
    QString myName = displayName_;

    for (const auto& line : chats_) {
        if (line.channelId != activeChannelId_) continue;

        // 上传文件时输入框会拼一行 "[文件] 名字 · 大小"：拆成独立字段，聊天里渲染成文件气泡
        QString body = line.body;
        QString fileName;
        QString fileSize;
        const QString marker = QStringLiteral("[文件] ");
        const int at = body.indexOf(marker);
        if (at >= 0) {
            int eol = body.indexOf(QChar('\n'), at);
            const int stop = (eol < 0) ? body.size() : eol;
            const QString payload = body.mid(at + marker.size(), stop - at - marker.size()).trimmed();
            const int sep = payload.lastIndexOf(QStringLiteral(" · "));
            if (sep > 0) {
                fileName = payload.left(sep).trimmed();
                fileSize = payload.mid(sep + 3).trimmed();
            } else {
                fileName = payload;
            }
            body.remove(at, (eol < 0 ? body.size() : eol + 1) - at);
            body = body.trimmed();
        }

        QVariantMap row;
        row["author"] = line.author;
        row["avatarName"] = line.author;
        row["time"] = line.time;
        row["body"] = body;
        row["bodyHtml"] = mentionRich(body, myName);
        row["fileName"] = fileName;
        row["fileSize"] = fileSize;
        row["fileLabel"] = fileName.isEmpty() ? QString() : (fileSize.isEmpty() ? fileName : fileName + QStringLiteral(" · ") + fileSize);
        row["mine"] = line.mine;

        bool sameAuthor = prev && prev->author == line.author;
        bool closeInTime = prev && line.timestamp > prev->timestamp && (line.timestamp - prev->timestamp) < 300000;
        row["showHeader"] = !(sameAuthor && closeInTime);
        row["mentionsMe"] = !myName.isEmpty() && line.body.contains(QStringLiteral("@") + myName);
        out.append(row);

        prev = &line;
    }

    messages_ = out;
    emit messagesChanged();
}

void NetSession::appendSystemLine(const QString& text) {
    ChatLine line;
    line.channelId = activeChannelId_;
    line.author = QStringLiteral("系统");
    line.body = text;
    line.timestamp = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    line.time = formatTime(line.timestamp);
    chats_.push_back(line);
    publishMessages();
}

void NetSession::setState(const QString& state) {
    if (state_ == state) return;
    state_ = state;
    emit stateChanged();
    if (state_ == QLatin1String("connected") || state_ == QLatin1String("inChannel")) {
        errorText_.clear();
        emit errorTextChanged();
    }
}

void NetSession::setError(const QString& text) {
    if (errorText_ == text) return;
    errorText_ = text;
    emit errorTextChanged();
}

QString NetSession::stateText() const {
    if (state_ == QLatin1String("connecting")) return QStringLiteral("正在连接…");
    if (state_ == QLatin1String("connected")) return QStringLiteral("已连接");
    if (state_ == QLatin1String("inChannel")) {
        return activeChannelName_.isEmpty() ? QStringLiteral("频道中") : activeChannelName_;
    }
    return QStringLiteral("未连接");
}

QString NetSession::formatTime(quint64 epochMs) const {
    return QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(epochMs)).toString("HH:mm");
}

// ---------------------------------------------------------------
// 音频设备枚举：io 线程向 ClientCore 取列表，再回主线程更新属性
// ---------------------------------------------------------------
void NetSession::refreshDevices() {
    ensureCore();
    if (!core_) return;
    if (ioThreads_.empty()) startIo();

    boost::asio::post(io_, [this] {
        if (!core_) return;
        QStringList ins;
        QStringList outs;
        try {
            for (const auto& d : core_->enumerateInputDevices())
                ins << QString::fromStdString(d.name);
            for (const auto& d : core_->enumerateOutputDevices())
                outs << QString::fromStdString(d.name);
        } catch (const std::exception& e) {
            qWarning() << "refreshDevices failed:" << e.what();
            return;
        }
        const QString curIn = QString::fromStdString(core_->currentInputDeviceName());
        const QString curOut = QString::fromStdString(core_->currentOutputDeviceName());

        QMetaObject::invokeMethod(
            this,
            [this, ins, outs, curIn, curOut] {
                inputDevices_ = ins;
                outputDevices_ = outs;
                currentInput_ = inputName_.isEmpty() ? curIn : inputName_;
                currentOutput_ = outputName_.isEmpty() ? curOut : outputName_;
                qInfo("devices: %d in, %d out (current: %s / %s)", int(inputDevices_.size()),
                      int(outputDevices_.size()), qUtf8Printable(currentInput_),
                      qUtf8Printable(currentOutput_));
                emit devicesChanged();
            },
            Qt::QueuedConnection);
    });
}



// ---------------------------------------------------------------- 管理页数据

void NetSession::publishAllMembers() {
    QVariantList rows;
    QSet<quint64> seen;
    for (const auto& entry : directory_) {
        const QString channelName = entry.name.empty() ? QStringLiteral("—") : qs(entry.name);
        for (const auto& m : entry.members) {
            if (seen.contains(m.id)) continue;
            seen.insert(m.id);
            QVariantMap row;
            row["id"] = static_cast<qulonglong>(m.id);
            row["name"] = m.name.empty() ? QStringLiteral("用户 %1").arg(m.id) : qs(m.name);
            row["channel"] = channelName;
            row["channelId"] = static_cast<qulonglong>(entry.channel_id);
            row["admin"] = m.group_id <= 2;
            row["muted"] = m.muted;
            row["deafened"] = m.deafened;
            row["self"] = !displayName_.isEmpty() && row["name"].toString() == displayName_;
            rows.append(row);
        }
    }
    allMemberRows_ = rows;
}

void NetSession::appendLog(const QString& text) {
    const QString line = QStringLiteral("%1  %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), text);
    logs_.append(line);
    while (logs_.size() > 400) logs_.removeFirst();
    emit logsChanged();
}

void NetSession::clearLogs() {
    logs_.clear();
    emit logsChanged();
}

QString NetSession::serverNickname() const { return serverNickname_; }

void NetSession::setServerNickname(const QString& value) {
    if (serverNickname_ == value) return;
    serverNickname_ = value;
    QSettings settings(QStringLiteral("NEVO"), QStringLiteral("client-qt"));
    settings.setValue(QStringLiteral("servers/%1/nickname").arg(host_.isEmpty() ? QStringLiteral("default") : host_), value);
    emit profileChanged();
}

QString NetSession::serverIntro() const { return serverIntro_; }

void NetSession::setServerIntro(const QString& value) {
    if (serverIntro_ == value) return;
    serverIntro_ = value;
    QSettings settings(QStringLiteral("NEVO"), QStringLiteral("client-qt"));
    settings.setValue(QStringLiteral("servers/%1/intro").arg(host_.isEmpty() ? QStringLiteral("default") : host_), value);
    emit profileChanged();
}

QString NetSession::serverTitle() const {
    return serverTitle_.isEmpty() ? serverName_ : serverTitle_;
}

void NetSession::setServerTitle(const QString& value) {
    const QString trimmed = value.trimmed();
    if (serverTitle_ == trimmed) return;
    serverTitle_ = trimmed;
    QSettings settings(QStringLiteral("NEVO"), QStringLiteral("client-qt"));
    settings.setValue(QStringLiteral("servers/%1/name").arg(host_.isEmpty() ? QStringLiteral("default") : host_), trimmed);
    appendLog(trimmed.isEmpty() ? QStringLiteral("服务器名称恢复为服务端名称")
                                : QStringLiteral("服务器名称改为「%1」（仅本机）").arg(trimmed));
    emit infoChanged();
    emit profileChanged();
}

namespace {
QString nameOf(const QVariantList& rows, qint64 id) {
    for (const QVariant& v : rows) {
        const QVariantMap m = v.toMap();
        if (m.value("id").toLongLong() == id) return m.value("name").toString();
    }
    return QStringLiteral("#%1").arg(id);
}
}

void NetSession::kickUser(qint64 userId, const QString& reason) {
    if (userId <= 0) return;
    ensureCore();
    if (ioThreads_.empty()) startIo();
    const auto uid = static_cast<uint64_t>(userId);
    const std::string why = reason.toStdString();
    const QString who = nameOf(allMemberRows_, userId);
    appendLog(QStringLiteral("踢出 %1%2").arg(who, reason.isEmpty() ? QString() : QStringLiteral(" · %1").arg(reason)));
    nevo::ClientCore* c = core_.get();
    boost::asio::post(io_, [c, uid, why] {
        if (c) c->sendKickUserRequest(uid, why);
    });
}

void NetSession::banUser(qint64 userId, const QString& reason) {
    if (userId <= 0) return;
    ensureCore();
    if (ioThreads_.empty()) startIo();
    const auto uid = static_cast<uint64_t>(userId);
    const std::string why = reason.toStdString();
    const QString who = nameOf(allMemberRows_, userId);
    QVariantMap ban;
    ban["id"] = userId;
    ban["name"] = who;
    ban["reason"] = reason;
    ban["time"] = QDateTime::currentDateTime().toString(QStringLiteral("MM-dd HH:mm"));
    banRows_.prepend(ban);
    emit bansChanged();
    appendLog(QStringLiteral("封禁 %1%2").arg(who, reason.isEmpty() ? QString() : QStringLiteral(" · %1").arg(reason)));
    nevo::ClientCore* c = core_.get();
    boost::asio::post(io_, [c, uid, why] {
        if (c) c->sendBanUserRequest(uid, why);
    });
}

void NetSession::setAdminFlag(qint64 userId, bool on) {
    if (userId <= 0) return;
    ensureCore();
    if (ioThreads_.empty()) startIo();
    const auto uid = static_cast<uint64_t>(userId);
    const QString who = nameOf(allMemberRows_, userId);
    appendLog(QStringLiteral("%1 %2 为管理员").arg(on ? QStringLiteral("设置") : QStringLiteral("取消"), who));
    nevo::ClientCore* c = core_.get();
    boost::asio::post(io_, [c, uid, on] {
        if (c) c->sendSetAdminRequest(uid, on);
    });
}

void NetSession::unban(qint64 userId) {
    for (int i = 0; i < banRows_.size(); ++i) {
        if (banRows_.at(i).toMap().value("id").toLongLong() == userId) {
            const QString who = banRows_.at(i).toMap().value("name").toString();
            banRows_.removeAt(i);
            emit bansChanged();
            appendLog(QStringLiteral("解除封禁 %1").arg(who));
            return;
        }
    }
}

void NetSession::forgetServer() {
    disconnectFromServer();
    QSettings settings(QStringLiteral("NEVO"), QStringLiteral("client-qt"));
    settings.remove(QStringLiteral("servers/%1").arg(host_.isEmpty() ? QStringLiteral("default") : host_));
    serverNickname_.clear();
    serverIntro_.clear();
    banRows_.clear();
    logs_.clear();
    allMemberRows_.clear();
    emit bansChanged();
    emit logsChanged();
    emit profileChanged();
    appendLog(QStringLiteral("已删除域（%1）").arg(host_));
}

// ---------------------------------------------------------------- 本机服务器列表
// 只存主机/端口/用户名/显示名/最后连接时间，不存密码。
void NetSession::reloadKnownServers() {
    struct Entry {
        QString host;
        int port = 24430;
        QString user;
        QString name;
        QString seen;
    };
    std::vector<Entry> entries;

    QSettings settings(QStringLiteral("NEVO"), QStringLiteral("client-qt"));
    settings.beginGroup(QStringLiteral("servers"));
    const QStringList hosts = settings.childGroups();
    for (const QString& host : hosts) {
        if (host == QLatin1String("default"))
            continue;  // host 为空时的兜底分组，不属于任何真实服务器
        settings.beginGroup(host);
        Entry e;
        e.host = host;
        e.port = settings.value(QStringLiteral("port"), 24430).toInt();
        e.user = settings.value(QStringLiteral("user")).toString();
        e.name = settings.value(QStringLiteral("name")).toString();
        e.seen = settings.value(QStringLiteral("seen")).toString();
        settings.endGroup();
        entries.push_back(e);
    }
    settings.endGroup();

    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        if (a.seen != b.seen)
            return a.seen > b.seen;  // 最近连过的排前面
        return a.host < b.host;
    });

    QVariantList rows;
    for (const Entry& e : entries) {
        const QString title = e.name.isEmpty() ? e.host : e.name;
        QVariantMap row;
        row[QStringLiteral("host")] = e.host;
        row[QStringLiteral("port")] = e.port;
        row[QStringLiteral("user")] = e.user;
        row[QStringLiteral("name")] = title;
        row[QStringLiteral("label")] = title.left(1).toUpper();
        row[QStringLiteral("detail")] = QStringLiteral("%1:%2").arg(e.host).arg(e.port);
        rows.append(row);
    }
    knownServers_ = rows;
    emit knownServersChanged();
}

void NetSession::connectSaved(const QString& host, int port, const QString& user) {
    appendLog(QStringLiteral("从服务器栏选择 %1:%2").arg(host).arg(port));
    connectTo(host, port, user, QString());
}

void NetSession::renameChannel(qint64 id, const QString& name) {
    ensureCore();
    if (ioThreads_.empty())
        startIo();
    nevo::ClientCore* c = core_.get();
    const std::string n = name.toStdString();
    const auto cid = static_cast<uint64_t>(id);
    appendLog(QStringLiteral("请求把频道 #%1 改名为「%2」").arg(id).arg(name));
    boost::asio::post(io_, [c, cid, n] { c->sendRenameChannelRequest(cid, n); });
}

void NetSession::createChannel(const QString& name, qint64 parentId) {
    ensureCore();
    if (ioThreads_.empty())
        startIo();
    nevo::ClientCore* c = core_.get();
    const std::string n = name.toStdString();
    const auto parent = static_cast<uint64_t>(parentId < 0 ? 0 : parentId);
    appendLog(parent > 0
              ? QStringLiteral("请求在频道 #%1 下新建子频道「%2」").arg(parentId).arg(name)
              : QStringLiteral("请求新建频道「%1」").arg(name));
    boost::asio::post(io_, [c, n, parent] { c->sendCreateChannelRequest(n, parent); });
}

void NetSession::authenticateAdmin(const QString& password) {
    ensureCore();
    if (ioThreads_.empty())
        startIo();
    nevo::ClientCore* c = core_.get();
    const std::string p = password.toStdString();
    adminState_ = QStringLiteral("正在验证…");
    emit adminChanged();
    appendLog(QStringLiteral("请求激活管理员权限"));
    boost::asio::post(io_, [c, p] { c->sendAdminAuthRequest(p); });
}

void NetSession::clearAdmin() {
    isAdmin_ = false;
    adminState_ = QStringLiteral("未验证");
    appendLog(QStringLiteral("已退出管理员模式（仅本机状态，服务端仍保留权限）"));
    emit adminChanged();
}

void NetSession::setChannelQuality(qint64 id, int sampleRate) {
    ensureCore();
    if (ioThreads_.empty())
        startIo();
    nevo::ClientCore* c = core_.get();
    const auto cid = static_cast<uint64_t>(id < 0 ? 0 : id);
    const auto rate = static_cast<uint32_t>(sampleRate < 8000 ? 48000 : sampleRate);
    appendLog(QStringLiteral("请求把频道 #%1 采样率设为 %2 Hz").arg(cid).arg(rate));
    boost::asio::post(io_, [c, cid, rate]() { c->sendSetChannelQualityRequest(cid, rate); });
}

void NetSession::deleteChannel(qint64 id) {
    ensureCore();
    if (ioThreads_.empty())
        startIo();
    nevo::ClientCore* c = core_.get();
    const auto cid = static_cast<uint64_t>(id);
    appendLog(QStringLiteral("请求删除频道 #%1").arg(id));
    boost::asio::post(io_, [c, cid] { c->sendDeleteChannelRequest(cid); });
}

void NetSession::forgetSaved(const QString& host) {
    if (host.isEmpty())
        return;
    QSettings settings(QStringLiteral("NEVO"), QStringLiteral("client-qt"));
    settings.remove(QStringLiteral("servers/%1").arg(host));
    settings.sync();
    reloadKnownServers();
    appendLog(QStringLiteral("已从本机移除服务器 %1").arg(host));
}
