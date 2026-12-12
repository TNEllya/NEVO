#pragma once

#include "nevo/core/common/Types.h"
#include "nevo/network/UdpSocket.h"
#include "nevo/network/VoiceCrypto.h"

#include <boost/asio.hpp>

#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <atomic>
#include <functional>
#include <optional>

namespace nevo {

class ChannelManager;
class VoiceCrypto;

struct VideoClientMapping {
    UserId user_id;
    ChannelId channel_id;
    boost::asio::ip::udp::endpoint endpoint;
};

using VideoSessionKeyQuery = std::function<const uint8_t*(UserId)>;

/// TCP 视频下发回调：接收者有活跃 TCP 会话时，中继优先走 TCP 控制连接
/// （外网/NAT/frp 场景 UDP 回程不可靠，TCP 回程与登录同链路可靠）。
/// 返回 true 表示已通过 TCP 下发；false 表示回退 UDP。
using VideoTcpSenderCallback = std::function<bool(UserId, const std::vector<uint8_t>&)>;

class VideoRelay {
public:
    VideoRelay();
    ~VideoRelay();

    void setChannelManager(std::shared_ptr<ChannelManager> mgr);
    void setUdpSocket(std::shared_ptr<UdpSocket> socket);
    void setIoContext(boost::asio::io_context& io_ctx);
    void setSessionKeyQuery(VideoSessionKeyQuery query);
    void setTcpSenderCallback(VideoTcpSenderCallback cb);

    /// UDP 路径：发送者身份从端点映射表解析（不信任包头）
    void handleVideoPacket(const uint8_t* data, uint32_t size,
                           const boost::asio::ip::udp::endpoint& sender);

    /// TCP 隧道路径：身份来自已认证的 TCP 会话（known_sender_id）
    void handleVideoPacket(const uint8_t* data, uint32_t size,
                           const boost::asio::ip::udp::endpoint& sender,
                           UserId known_sender_id);

    void addClientMapping(UserId user_id,
                          const boost::asio::ip::udp::endpoint& ep,
                          ChannelId channel_id);
    void removeClientMapping(UserId user_id);
    void removeClientMapping(UserId user_id,
                             const boost::asio::ip::udp::endpoint& ep);
    void updateClientChannel(UserId user_id, ChannelId channel_id);

    /// 1v1 视频通话：登记/注销 call_id 参与者。只有被服务端接受的通话
    /// 才登记；call_id != 0 的媒体帧只会在这些参与者之间转发。
    void registerCallParticipant(uint64_t call_id, UserId user_id);
    void unregisterCallParticipant(uint64_t call_id, UserId user_id);
    void unregisterCall(uint64_t call_id);

    uint64_t packetsRelayed() const { return packets_relayed_.load(); }
    uint64_t packetsDropped() const { return packets_dropped_.load(); }
    uint64_t packetsReceived() const { return packets_received_.load(); }

private:
    /// 统一中继入口：known_sender_id 非空表示 TCP 隧道（身份可信），
    /// 否则为 UDP 路径（端点映射表解析身份）
    void relayVideoPacket(const uint8_t* data, uint32_t size,
                          const boost::asio::ip::udp::endpoint& sender,
                          UserId known_sender_id);
    std::optional<UserId> findUserByEndpoint(
        const boost::asio::ip::udp::endpoint& ep) const;
    std::optional<UserId> findUserByEndpointLocked(
        const boost::asio::ip::udp::endpoint& ep) const;
    /// 中继目标：按用户聚合，避免同一用户多设备/多路径在转发循环中重复出现。
    /// udp_endpoints 可能为空（纯 TCP 隧道接收者），此时只能经 TCP 会话下发。
    struct VideoPeerTarget {
        UserId user_id;
        std::vector<boost::asio::ip::udp::endpoint> udp_endpoints;
    };

    std::vector<VideoPeerTarget> getChannelPeersLocked(
        UserId sender_id, ChannelId channel_id) const;
    std::vector<VideoPeerTarget> getCallPeersLocked(
        UserId sender_id, uint64_t call_id) const;
    bool isCallParticipantLocked(uint64_t call_id, UserId user_id) const;
    std::shared_ptr<VoiceCrypto> getOrCreateCryptoForUserLocked(UserId user_id);
    void _dumpClientMap();

    mutable std::mutex mutex_;
    std::shared_ptr<ChannelManager> channel_mgr_;
    std::shared_ptr<UdpSocket> udp_socket_;
    boost::asio::io_context* io_ctx_ = nullptr;
    VideoSessionKeyQuery session_key_query_;
    VideoTcpSenderCallback tcp_sender_callback_;

    // 用户 ID -> (端点键 -> 视频映射)（支持同一账号多设备并存）
    std::unordered_map<UserId,
        std::unordered_map<std::string, VideoClientMapping>> client_map_;
    // call_id -> 参与者集合（1v1 通话媒体隔离）
    std::unordered_map<uint64_t, std::unordered_set<UserId>> call_participants_;
    std::unordered_map<std::string, UserId> endpoint_to_user_;
    // 使用 shared_ptr：转发路径在锁外持有引用，防止用户断线时对象被并发销毁
    std::unordered_map<UserId, std::shared_ptr<VoiceCrypto>> client_cryptos_;

    std::atomic<uint64_t> packets_received_{0};
    std::atomic<uint64_t> packets_relayed_{0};
    std::atomic<uint64_t> packets_dropped_{0};
};

} // namespace nevo
