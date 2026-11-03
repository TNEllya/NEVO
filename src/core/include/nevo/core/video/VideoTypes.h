#pragma once
/**
 * @file VideoTypes.h
 * @brief 视频通话共享类型定义
 */

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "nevo/core/common/Types.h"

// 前向声明 Protobuf 类型
namespace nevo::control {
class VideoCodecCapability;
class VideoProfile;
class VideoCallHangup;
} // namespace nevo::control

namespace nevo::video {

// ============================================================
// 基础类型
// ============================================================

/// 通话唯一标识
using VideoCallId = uint64_t;

inline constexpr VideoCallId INVALID_CALL_ID = 0;

// ============================================================
// 编解码器
// ============================================================

/// 视频编解码器类型（与 proto 中 uint32 对应）
enum class VideoCodec : uint32_t {
    Unknown = 0,
    H264    = 1,
    H265    = 2,
    VP8     = 3,
    VP9     = 4,
    AV1     = 5,
};

/// 默认首选编解码器
inline constexpr VideoCodec kDefaultVideoCodec = VideoCodec::H264;

/// 编解码器转字符串
inline const char* videoCodecToString(VideoCodec codec) {
    switch (codec) {
        case VideoCodec::H264: return "H264";
        case VideoCodec::H265: return "H265";
        case VideoCodec::VP8:  return "VP8";
        case VideoCodec::VP9:  return "VP9";
        case VideoCodec::AV1:  return "AV1";
        default:               return "Unknown";
    }
}

// ============================================================
// 能力 / 配置
// ============================================================

/// 本地支持的编解码器能力
struct CodecCapability {
    VideoCodec codec = VideoCodec::Unknown;
    uint32_t max_width = 1920;
    uint32_t max_height = 1080;
    uint32_t max_fps = 30;
    bool hardware_accelerated = false;
};

/// 协商后的视频配置
struct VideoProfile {
    VideoCodec codec = kDefaultVideoCodec;
    uint32_t width = 640;
    uint32_t height = 480;
    uint32_t fps = 30;
    uint32_t target_bitrate_kbps = 1000;

    bool operator==(const VideoProfile& other) const = default;
};

/// 默认 360p@24fps 配置（网络不佳时降级目标）
inline constexpr VideoProfile kDefaultVideoProfile() {
    return VideoProfile{
        .codec = kDefaultVideoCodec,
        .width = 640,
        .height = 480,
        .fps = 24,
        .target_bitrate_kbps = 800,
    };
}

// ============================================================
// 帧
// ============================================================

/// 帧类型
enum class VideoFrameType : uint32_t {
    KeyFrame = 0,
    DeltaFrame = 1,
};

/// 一帧编码后的视频数据
struct VideoFrame {
    VideoFrameType type = VideoFrameType::DeltaFrame;
    uint32_t sequence_number = 0;
    uint64_t timestamp_us = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> payload;
};

// ============================================================
// 通话状态
// ============================================================

/// 视频通话状态机
enum class VideoCallState {
    Idle,
    Calling,       // 已发起呼叫，等待对方响应
    Ringing,       // 收到来电，等待用户接听/拒绝
    Connecting,    // 对方已接受，正在建立媒体通道
    Connected,     // 媒体已通
    Reconnecting,  // 网络抖动，尝试恢复
    Ended,         // 通话结束（结束后会自动回到 Idle）
};

inline const char* videoCallStateToString(VideoCallState state) {
    switch (state) {
        case VideoCallState::Idle:         return "Idle";
        case VideoCallState::Calling:      return "Calling";
        case VideoCallState::Ringing:      return "Ringing";
        case VideoCallState::Connecting:   return "Connecting";
        case VideoCallState::Connected:    return "Connected";
        case VideoCallState::Reconnecting: return "Reconnecting";
        case VideoCallState::Ended:        return "Ended";
        default:                           return "Unknown";
    }
}

// ============================================================
// 结束原因
// ============================================================

/// 通话结束原因
enum class VideoCallEndReason : uint32_t {
    Unknown = 0,
    LocalHangup = 1,
    RemoteHangup = 2,
    RemoteRejected = 3,
    RemoteBusy = 4,
    Timeout = 5,
    NetworkError = 6,
    PeerDisconnected = 7,
};

inline const char* videoCallEndReasonToString(VideoCallEndReason reason) {
    switch (reason) {
        case VideoCallEndReason::LocalHangup:      return "LocalHangup";
        case VideoCallEndReason::RemoteHangup:     return "RemoteHangup";
        case VideoCallEndReason::RemoteRejected:   return "RemoteRejected";
        case VideoCallEndReason::RemoteBusy:       return "RemoteBusy";
        case VideoCallEndReason::Timeout:          return "Timeout";
        case VideoCallEndReason::NetworkError:     return "NetworkError";
        case VideoCallEndReason::PeerDisconnected: return "PeerDisconnected";
        default:                                   return "Unknown";
    }
}

// ============================================================
// Protobuf 转换辅助函数
// ============================================================

/// 从 Protobuf 解析编解码器能力
CodecCapability codecCapabilityFromProto(const control::VideoCodecCapability& proto);

/// 将编解码器能力写入 Protobuf
void codecCapabilityToProto(const CodecCapability& cap, control::VideoCodecCapability* proto);

/// 从 Protobuf 解析视频配置
VideoProfile videoProfileFromProto(const control::VideoProfile& proto);

/// 将视频配置写入 Protobuf
void videoProfileToProto(const VideoProfile& profile, control::VideoProfile* proto);

/// 从 Protobuf 的 Hangup reason 字段解析结束原因
VideoCallEndReason videoCallEndReasonFromProto(uint32_t reason);

} // namespace nevo::video
