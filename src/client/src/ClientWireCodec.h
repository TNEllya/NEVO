#pragma once

// 客户端→服务端的自定义线格式编码。
//
// 服务端（以及 Python 客户端）使用与 Protobuf 不同的紧凑线格式：
//   载荷 = [4B LE case_value][4B LE inner_len][inner TLV]
// 其中 inner TLV 按字段顺序逐个写出：
//   string -> [4B LE len][UTF-8]
//   bytes  -> [4B LE len][raw]
//   u16    -> [2B LE]
//   u32    -> [4B LE]
//   u64    -> [8B LE]
//   bool   -> [1B]
//
// core 的 PacketCodec 只实现了「服务端→客户端」方向的编码器，
// 客户端请求方向需要在这里补齐，字段顺序必须与
// PacketCodec.cpp 中对应的 decodeXxx() 完全一致。

#include <cstdint>
#include <optional>
#include <vector>

#include "control.pb.h"

namespace nevo {

/// 把客户端发起的 ControlMessage 编码为服务端可解析的载荷。
/// 不支持的消息类型返回空 vector（调用方应回退到 core 的编码器或报错）。
/// case_override 非 0 时用它作为线上 case_value（用于 MSG_SPEAKING_STATE=36 这类
/// 「线上类型号与 oneof 字段号不一致」的消息），否则用 msg.payload_case()。
std::vector<uint8_t> encodeClientControlPayload(const control::ControlMessage& msg,
                                                uint32_t case_override = 0);

/// 解析服务端下发的自定义线格式载荷（core 只实现了编码方向，
/// 解码方向在这里补齐）。不支持的类型返回 std::nullopt。
std::optional<control::ControlMessage> decodeServerControlPayload(
    const uint8_t* data, uint32_t size);

} // namespace nevo
