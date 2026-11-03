#pragma once
/**
 * @file IVideoSource.h
 * @brief 视频源抽象接口
 *
 * 抽象摄像头采集与编码器，使不同平台（Qt、Python、Web、测试桩）可各自实现。
 * VideoCallManager 通过此接口控制本地视频采集，并通过 onEncodedFrame 回调
 * 获取编码后的视频帧。
 */

#include "nevo/core/common/Result.h"
#include "nevo/core/video/VideoTypes.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nevo::video {

// ============================================================
// IVideoSource 抽象接口
// ============================================================

/**
 * @class IVideoSource
 * @brief 本地视频源接口
 *
 * 负责摄像头枚举、选择、采集与编码。实现类应保证 startCapture/stopCapture
 * 可在 VideoCallManager 所在线程安全调用；编码回调可在内部工作线程触发。
 */
class IVideoSource {
public:
    virtual ~IVideoSource() = default;

    /**
     * @brief 按协商配置启动采集与编码
     *
     * 实现类应据此配置设置分辨率、帧率和目标码率。
     *
     * @param profile 协商后的视频配置
     * @return Result<void> 启动结果
     */
    virtual Result<void> startCapture(const VideoProfile& profile) = 0;

    /**
     * @brief 停止采集与编码，释放相关资源
     */
    virtual void stopCapture() = 0;

    /// 查询是否正在采集
    virtual bool isCapturing() const = 0;

    /**
     * @brief 枚举可用摄像头设备
     * @return 设备标识符列表（通常为人类可读名称或设备路径）
     */
    virtual std::vector<std::string> enumerateDevices() const = 0;

    /**
     * @brief 选择指定设备
     *
     * 可在采集前或采集过程中调用；运行时切换应尽可能平滑。
     *
     * @param device_id 设备标识符
     * @return Result<void> 切换结果
     */
    virtual Result<void> selectDevice(const std::string& device_id) = 0;

    /// 获取当前使用的设备标识符
    virtual std::string currentDevice() const = 0;

    /**
     * @brief 启用或暂停视频采集
     *
     * 与 stopCapture 不同，setEnabled(false) 通常保留设备上下文，只是停止输出帧，
     * 用于通话中临时关闭摄像头。
     *
     * @param enabled true 表示输出视频帧，false 表示暂停输出
     */
    virtual void setEnabled(bool enabled) = 0;

    /// 查询当前是否启用
    virtual bool isEnabled() const = 0;

    /**
     * @brief 请求立即编码并发送一个关键帧
     *
     * 收到对端 PLI/FIR 或发生分辨率/码率切换时调用。
     */
    virtual void requestKeyFrame() = 0;

    /// 编码帧输出回调
    /// 实现类在产生一帧编码数据时调用，VideoCallManager 负责打包发送。
    std::function<void(const VideoFrame& frame)> onEncodedFrame;
};

using IVideoSourcePtr = std::shared_ptr<IVideoSource>;

} // namespace nevo::video
