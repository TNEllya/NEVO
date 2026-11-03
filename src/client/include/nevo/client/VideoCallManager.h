#pragma once
/**
 * @file VideoCallManager.h
 * @brief 客户端一对一视频通话管理器
 *
 * VideoCallManager 负责维护客户端视频通话状态机、处理通话信令、协调本地视频源
 * 与远端渲染器，并向 UI 暴露回调。它依赖 NetworkManager 发送/接收控制消息，
 * 并通过 IVideoSource / IVideoSink 抽象与具体平台解耦。
 *
 * 状态机：
 *   Idle -> initiateCall() -> Calling ->(accept) -> Connecting ->(首帧) -> Connected
 *   Idle ->(收到 request) -> Ringing -> acceptCall() -> Connecting -> Connected
 *   任意状态 -> hangUp/reject/remote hangup/timeout -> Ended ->(短暂停留) -> Idle
 */

#include "nevo/core/common/Result.h"
#include "nevo/core/common/Types.h"
#include "nevo/core/video/IVideoSource.h"
#include "nevo/core/video/IVideoSink.h"
#include "nevo/core/video/VideoTypes.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <boost/asio.hpp>

// Protobuf 前向声明
namespace nevo::control { class ControlMessage; }
namespace nevo::video { class VideoPacketHeader; }

namespace nevo {

class NetworkManager;

// ============================================================
// 视频通话事件回调
// ============================================================

/// 通话状态变更回调
using VideoCallStateCallback = std::function<void(video::VideoCallState state)>;

/// 来电回调
using IncomingCallCallback = std::function<void(UserId peer_id)>;

/// 配置协商完成回调
using ProfileNegotiatedCallback = std::function<void(const video::VideoProfile& profile)>;

/// 通话结束回调
using CallEndedCallback = std::function<void(video::VideoCallEndReason reason,
                                              const std::string& message)>;

/// 网络自适应回调（目标码率、丢包率）
using NetworkAdaptationCallback = std::function<void(int bitrate_kbps, float packet_loss)>;

// ============================================================
// VideoCallManager 类
// ============================================================

/**
 * @class VideoCallManager
 * @brief 客户端视频通话核心管理器
 *
 * 线程安全说明：
 *   - 公共方法应在主线程/io_context 线程调用。
 *   - 内部状态受 mutex 保护；回调在 io_context 线程触发。
 */
class VideoCallManager : public std::enable_shared_from_this<VideoCallManager> {
public:
    /**
     * @brief 构造函数
     * @param io_ctx      Boost.Asio I/O 上下文引用
     * @param net_mgr     网络管理器引用（用于发送控制/媒体包）
     * @param local_user_id 本地用户 ID（登录成功后设置，也可后续 setLocalUserId）
     */
    VideoCallManager(boost::asio::io_context& io_ctx,
                     NetworkManager& net_mgr,
                     UserId local_user_id = INVALID_USER_ID);

    /// 析构函数：确保挂断并释放资源
    ~VideoCallManager();

    // 禁止拷贝和移动
    VideoCallManager(const VideoCallManager&) = delete;
    VideoCallManager& operator=(const VideoCallManager&) = delete;
    VideoCallManager(VideoCallManager&&) = delete;
    VideoCallManager& operator=(VideoCallManager&&) = delete;

    // ============================================================
    // 本地用户与媒体源/渲染器设置
    // ============================================================

    /// 设置本地用户 ID（登录成功后）
    void setLocalUserId(UserId user_id);

    /// 设置本地视频源（摄像头/编码器）
    void setLocalVideoSource(video::IVideoSourcePtr source);

    /// 设置远端视频渲染器
    void setRemoteVideoSink(video::IVideoSinkPtr sink);

    /// 设置本地预览渲染器
    void setLocalPreviewSink(video::IVideoSinkPtr preview_sink);

    // ============================================================
    // 能力与配置
    // ============================================================

    /// 获取本地支持的编解码器能力列表
    std::vector<video::CodecCapability> localCapabilities() const;

    /// 设置本地编解码器能力（供平台层注入）
    void setLocalCapabilities(std::vector<video::CodecCapability> capabilities);

    /// 设置首选视频配置（发起/接听时使用）
    void setPreferredProfile(const video::VideoProfile& profile);

    /// 获取当前协商后的视频配置
    video::VideoProfile negotiatedProfile() const;

    // ============================================================
    // 通话控制
    // ============================================================

    /**
     * @brief 向指定用户发起视频通话
     *
     * 状态转换：Idle -> Calling
     *
     * @param peer_id 目标用户 ID
     * @return awaitable<Result<void>> 发送请求结果（不代表对方已接听）
     */
    boost::asio::awaitable<Result<void>> initiateCall(UserId peer_id);

    /**
     * @brief 接听当前来电
     *
     * 状态转换：Ringing -> Connecting
     */
    void acceptCall();

    /**
     * @brief 拒绝当前来电
     *
     * 状态转换：Ringing -> Ended
     */
    void rejectCall();

    /**
     * @brief 挂断当前通话
     *
     * 状态转换：任意 -> Ended
     */
    void hangUp();

    // ============================================================
    // 通话中媒体控制
    // ============================================================

    /// 设置本地音频静音状态（转发到 AudioEngine，由 ClientCore 调用）
    void setLocalAudioMuted(bool muted);

    /// 设置本地视频启用/禁用
    void setLocalVideoEnabled(bool enabled);

    /// 查询本地音频是否静音
    bool isLocalAudioMuted() const;

    /// 查询本地视频是否启用
    bool isLocalVideoEnabled() const;

    // ============================================================
    // 状态查询
    // ============================================================

    /// 获取当前通话状态
    video::VideoCallState state() const;

    /// 获取对端用户 ID
    std::optional<UserId> peerId() const;

    /// 获取当前通话 ID
    video::VideoCallId currentCallId() const;

    /// 是否处于活跃通话中（Calling/Ringing/Connecting/Connected/Reconnecting）
    bool isInCall() const;

    // ============================================================
    // 事件回调
    // ============================================================

    /// 状态变更回调
    VideoCallStateCallback onStateChanged;

    /// 来电回调
    IncomingCallCallback onIncomingCall;

    /// 配置协商完成回调
    ProfileNegotiatedCallback onProfileNegotiated;

    /// 网络自适应回调
    NetworkAdaptationCallback onNetworkAdaptation;

    /// 通话结束回调
    CallEndedCallback onCallEnded;

    // ============================================================
    // 内部接口（由 ClientCore / NetworkManager 调用）
    // ============================================================

    /// 处理控制面视频通话请求
    void handleVideoCallRequest(const control::ControlMessage& message);

    /// 处理控制面视频通话响应
    void handleVideoCallResponse(const control::ControlMessage& message);

    /// 处理控制面挂断通知
    void handleVideoCallHangup(const control::ControlMessage& message);

    /// 处理控制面配置更新
    void handleVideoProfileUpdate(const control::ControlMessage& message);

    /// 处理收到的视频媒体包（来自 NetworkManager）
    void onVideoPacketReceived(const uint8_t* data, uint32_t size,
                               const boost::asio::ip::udp::endpoint& sender);

    /// 客户端断开连接时清理状态
    void onDisconnected();

private:
    // ============================================================
    // 内部方法
    // ============================================================

    /// 生成新的通话 ID（简单递增，必要时可改用 UUID/时间戳）
    video::VideoCallId generateCallId();

    /// 切换状态并触发回调
    void setState(video::VideoCallState new_state);

    /// 结束通话并清理资源
    void endCall(video::VideoCallEndReason reason, const std::string& message);

    /// 重置状态回到 Idle（用于 Ended 后）
    void resetToIdle();

    /// 协商并选择共同支持的配置
    video::VideoProfile negotiateProfile(
        const std::vector<video::CodecCapability>& remote_caps) const;

    /// 发送 VideoCallRequest
    boost::asio::awaitable<Result<void>> sendVideoCallRequest(UserId peer_id);

    /// 发送 VideoCallResponse
    boost::asio::awaitable<Result<void>> sendVideoCallResponse(
        video::VideoCallId call_id, bool accepted,
        const std::string& reason,
        const video::VideoProfile& profile = video::VideoProfile{});

    /// 发送 VideoCallHangup
    boost::asio::awaitable<Result<void>> sendVideoCallHangup(
        video::VideoCallId call_id, video::VideoCallEndReason reason);

    /// 启动媒体采集与渲染
    void startMedia();

    /// 停止媒体采集与渲染
    void stopMedia();

    /// 启动 Calling 超时定时器（30 秒）
    void startCallingTimer();

    /// 启动 Connecting 超时定时器（5 秒）
    void startConnectingTimer();

    /// 停止所有超时定时器
    void stopTimers();

    /// Calling 超时处理
    void onCallingTimeout(const boost::system::error_code& ec);

    /// Connecting 超时处理
    void onConnectingTimeout(const boost::system::error_code& ec);

    /// 编码帧回调（由 IVideoSource 触发）
    void onLocalEncodedFrame(const video::VideoFrame& frame);

    /// 单个视频帧的分片重组缓冲区
    struct FragmentBuffer {
        uint32_t fragment_total = 0;
        std::vector<std::optional<std::vector<uint8_t>>> fragments;
        std::chrono::steady_clock::time_point last_update;
    };

    /// 尝试重组并渲染分片帧
    void tryAssembleAndRenderFrame(uint64_t frame_key,
                                   const video::VideoPacketHeader& header,
                                   std::vector<uint8_t> payload);

    /// 清理过期分片缓冲区
    void pruneFragmentBuffers();

    // ============================================================
    // 数据成员
    // ============================================================

    boost::asio::io_context& io_ctx_;
    NetworkManager& net_mgr_;

    mutable std::mutex state_mutex_;
    std::atomic<video::VideoCallState> state_{video::VideoCallState::Idle};

    UserId local_user_id_{INVALID_USER_ID};
    std::optional<UserId> peer_id_;
    video::VideoCallId current_call_id_{video::INVALID_CALL_ID};

    std::vector<video::CodecCapability> local_capabilities_;
    video::VideoProfile preferred_profile_;
    video::VideoProfile negotiated_profile_;

    std::atomic<bool> local_audio_muted_{false};
    std::atomic<bool> local_video_enabled_{true};

    video::IVideoSourcePtr video_source_;
    video::IVideoSinkPtr remote_sink_;
    video::IVideoSinkPtr local_preview_sink_;

    boost::asio::steady_timer calling_timer_;
    boost::asio::steady_timer connecting_timer_;
    boost::asio::steady_timer reset_timer_;  ///< Ended -> Idle 延迟定时器

    std::atomic<uint32_t> video_sequence_{0};
    std::atomic<bool> has_received_frame_{false};
    std::atomic<bool> has_sent_frame_{false};

    // 分片重组缓冲区
    std::unordered_map<uint64_t, FragmentBuffer> fragment_buffers_;
    std::mutex fragment_mutex_;
    static constexpr std::chrono::seconds kFragmentBufferTimeout{5};

    static constexpr std::chrono::seconds kCallingTimeout{30};
    static constexpr std::chrono::seconds kConnectingTimeout{5};
    static constexpr std::chrono::seconds kResetDelay{2};
};

} // namespace nevo
