#pragma once
/**
 * @file IVideoSink.h
 * @brief 视频渲染器抽象接口
 *
 * 抽象远端视频渲染与本地预览渲染，使不同平台（Qt、Python、Web、测试桩）可各自实现。
 * VideoCallManager 将收到的解码前或解码后视频帧交给 IVideoSink 显示。
 */

#include "nevo/core/video/VideoTypes.h"

#include <cstdint>
#include <memory>

namespace nevo::video {

// ============================================================
// IVideoSink 抽象接口
// ============================================================

/**
 * @class IVideoSink
 * @brief 视频渲染器接口
 *
 * 负责将 VideoFrame 显示到 UI 上。实现类可以只接收原始编码数据并自行解码，
 * 也可以接收已由 VideoCallManager 解码后的裸帧。VideoCallManager 通过
 * setRenderSize 提示目标渲染区域大小。
 */
class IVideoSink {
public:
    virtual ~IVideoSink() = default;

    /**
     * @brief 渲染一帧视频
     *
     * VideoFrame::payload 可以是编码后的 H.264/H.265/VP8/VP9/AV1 数据，
     * 也可以是解码后的原始图像数据，具体由实现类与 VideoCallManager 约定。
     * 默认约定：IVideoSink 接收编码帧，实现类自行解码渲染。
     *
     * @param frame 待渲染的视频帧
     */
    virtual void renderFrame(const VideoFrame& frame) = 0;

    /**
     * @brief 清空当前画面
     *
     * 通话结束或远端视频暂停时调用，避免画面残留。
     */
    virtual void clear() = 0;

    /**
     * @brief 设置渲染区域大小
     *
     * 用于提示渲染器目标分辨率，渲染器可据此缩放或裁剪画面。
     *
     * @param width  目标宽度（像素）
     * @param height 目标高度（像素）
     */
    virtual void setRenderSize(uint32_t width, uint32_t height) = 0;

    /// 查询当前渲染区域大小
    virtual std::pair<uint32_t, uint32_t> renderSize() const = 0;
};

using IVideoSinkPtr = std::shared_ptr<IVideoSink>;

} // namespace nevo::video
