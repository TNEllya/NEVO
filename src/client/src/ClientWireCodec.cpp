#include "ClientWireCodec.h"

#include <cstring>
#include <string>

namespace nevo {
namespace {

class Writer {
public:
    void u16(uint16_t v) {
        buf_.push_back(static_cast<uint8_t>(v & 0xFF));
        buf_.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            buf_.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
        }
    }
    void u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            buf_.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
        }
    }
    void boolean(bool v) { buf_.push_back(v ? 1 : 0); }
    void bytes(const std::string& s) {
        u32(static_cast<uint32_t>(s.size()));
        buf_.insert(buf_.end(), s.begin(), s.end());
    }
    void str(const std::string& s) { bytes(s); }
    std::vector<uint8_t> take() { return std::move(buf_); }

private:
    std::vector<uint8_t> buf_;
};

/// 按服务端 decodeXxx() 的读取顺序写 inner TLV；不支持返回 false。
bool encodeInner(const control::ControlMessage& msg, std::vector<uint8_t>& out) {
    using CM = control::ControlMessage;
    Writer w;

    switch (msg.payload_case()) {
    case CM::kLoginRequest: {
        const auto& req = msg.login_request();
        w.str(req.username());
        w.bytes(req.auth_credential());
        w.u32(static_cast<uint32_t>(req.key_exchange_methods_size()));
        for (const auto& method : req.key_exchange_methods()) {
            w.str(method);
        }
        w.bytes(req.client_public_key());
        w.u16(static_cast<uint16_t>(req.client_udp_port()));
        if (req.client_video_udp_port() != 0) {
            w.u16(static_cast<uint16_t>(req.client_video_udp_port()));
        }
        break;
    }
    case CM::kJoinChannel:
        w.u64(msg.join_channel().channel_id());
        break;
    case CM::kLeaveChannel:
        // 无字段
        break;
    case CM::kPttToggle:
        w.boolean(msg.ptt_toggle().active());
        break;
    case CM::kMuteToggle:
        w.boolean(msg.mute_toggle().muted());
        break;
    case CM::kUserSpeaking:
        w.boolean(msg.user_speaking().speaking());
        break;
    case CM::kUdpPingRequest:
        w.u32(msg.udp_ping_request().sequence());
        w.bytes(msg.udp_ping_request().client_udp_key());
        break;
    case CM::kChatSend:
        w.u64(msg.chat_send().channel_id());
        w.str(msg.chat_send().text());
        break;
    case CM::kKickUserRequest:
        w.u64(msg.kick_user_request().user_id());
        w.str(msg.kick_user_request().reason());
        break;
    case CM::kBanUserRequest:
        w.u64(msg.ban_user_request().user_id());
        w.str(msg.ban_user_request().reason());
        w.u64(msg.ban_user_request().expires_at());
        break;
    case CM::kAdminAuthRequest:
        w.str(msg.admin_auth_request().password());
        break;
    case CM::kSetChannelQualityRequest:
        w.u64(msg.set_channel_quality_request().channel_id());
        w.u32(msg.set_channel_quality_request().sample_rate());
        break;
    case CM::kMoveUserRequest:
        w.u64(msg.move_user_request().user_id());
        w.u64(msg.move_user_request().channel_id());
        break;
    default:
        return false;
    }

    out = w.take();
    return true;
}

} // namespace

std::vector<uint8_t> encodeClientControlPayload(const control::ControlMessage& msg,
                                                uint32_t case_override) {
    if (msg.payload_case() == control::ControlMessage::PAYLOAD_NOT_SET) {
        return {};
    }

    std::vector<uint8_t> inner;
    if (!encodeInner(msg, inner)) {
        return {};
    }

    Writer header;
    header.u32(case_override != 0 ? case_override
                                  : static_cast<uint32_t>(msg.payload_case()));
    header.u32(static_cast<uint32_t>(inner.size()));

    auto out = header.take();
    out.insert(out.end(), inner.begin(), inner.end());
    return out;
}

// ============================================================
// 服务端 → 客户端方向的解码
// ============================================================

namespace {

class Reader {
public:
    Reader(const uint8_t* data, uint32_t size) : data_(data), size_(size) {}

    bool u16(uint16_t& v) {
        if (remaining() < 2) return false;
        std::memcpy(&v, data_ + offset_, 2);
        offset_ += 2;
        return true;
    }
    bool u32(uint32_t& v) {
        if (remaining() < 4) return false;
        std::memcpy(&v, data_ + offset_, 4);
        offset_ += 4;
        return true;
    }
    bool u64(uint64_t& v) {
        if (remaining() < 8) return false;
        std::memcpy(&v, data_ + offset_, 8);
        offset_ += 8;
        return true;
    }
    bool boolean(bool& v) {
        if (remaining() < 1) return false;
        v = data_[offset_] != 0;
        ++offset_;
        return true;
    }
    bool str(std::string& s) {
        uint32_t n = 0;
        if (!u32(n)) return false;
        if (remaining() < n) return false;
        s.assign(reinterpret_cast<const char*>(data_ + offset_), n);
        offset_ += n;
        return true;
    }
    /// 取出接下来的 len 字节作为子读取器
    bool slice(uint32_t len, Reader& out) {
        if (remaining() < len) return false;
        out = Reader(data_ + offset_, len);
        offset_ += len;
        return true;
    }

    uint32_t remaining() const { return size_ - offset_; }
    uint32_t offset() const { return offset_; }

private:
    const uint8_t* data_;
    uint32_t size_;
    uint32_t offset_ = 0;
};

bool readUserInfo(Reader& r, common::UserInfo* out) {
    uint64_t id = 0;
    std::string name;
    uint32_t status = 0;
    uint32_t group = 0;
    bool muted = false;
    bool deafened = false;
    if (!r.u64(id) || !r.str(name) || !r.u32(status) || !r.boolean(muted) ||
        !r.boolean(deafened) || !r.u32(group)) {
        return false;
    }
    out->set_id(id);
    out->set_username(name);
    out->set_status(static_cast<common::UserStatus>(status));
    out->set_muted(muted);
    out->set_deafened(deafened);
    out->set_group_id(group);
    return true;
}

bool readChannelInfo(Reader& r, common::ChannelInfo* out, int depth) {
    if (depth > 8) return false;

    uint64_t id = 0;
    std::string name;
    uint64_t parent_id = 0;
    if (!r.u64(id) || !r.str(name) || !r.u64(parent_id)) return false;
    out->set_id(id);
    out->set_name(name);
    out->set_parent_id(parent_id);

    uint32_t child_count = 0;
    if (!r.u32(child_count)) return false;
    for (uint32_t i = 0; i < child_count; ++i) {
        uint32_t len = 0;
        Reader sub(r);
        if (!r.u32(len) || !r.slice(len, sub)) return false;
        if (!readChannelInfo(sub, out->add_children(), depth + 1)) return false;
    }

    uint32_t user_count = 0;
    if (!r.u32(user_count)) return false;
    for (uint32_t i = 0; i < user_count; ++i) {
        uint32_t len = 0;
        Reader sub(r);
        if (!r.u32(len) || !r.slice(len, sub)) return false;
        if (!readUserInfo(sub, out->add_users())) return false;
    }

    // 可选尾巴字段：旧服务端不发送时保持 0
    uint32_t sample_rate = 0;
    if (r.u32(sample_rate)) {
        out->set_sample_rate(sample_rate);
    }
    return true;
}

} // namespace

std::optional<control::ControlMessage> decodeServerControlPayload(
    const uint8_t* data, uint32_t size) {
    if (data == nullptr || size < 8) {
        return std::nullopt;
    }

    Reader r(data, size);
    uint32_t case_value = 0;
    uint32_t inner_len = 0;
    if (!r.u32(case_value) || !r.u32(inner_len)) {
        return std::nullopt;
    }

    control::ControlMessage msg;
    bool ok = false;

    switch (case_value) {
    // ---- 登录响应 ----
    case 2: {
        auto* resp = msg.mutable_login_response();
        uint32_t result = 0;
        uint32_t user_len = 0;
        if (!r.u32(result) || !r.u32(user_len)) return std::nullopt;
        if (result <= 20) {
            resp->set_result(static_cast<common::ResultCode>(result));
        } else {
            resp->set_result(common::ERROR_UNKNOWN);
        }
        if (user_len > 0) {
            Reader sub(r);
            if (!r.slice(user_len, sub)) return std::nullopt;
            if (!readUserInfo(sub, resp->mutable_user_info())) return std::nullopt;
        }
        std::string text;
        uint32_t owner_exists = 0;
        uint16_t udp_port = 0;
        uint16_t video_port = 0;
        if (!r.str(text)) return std::nullopt;         // session_token
        resp->set_session_token(text);
        if (!r.str(text)) return std::nullopt;         // server_public_key
        resp->set_server_public_key(text);
        if (!r.str(text)) return std::nullopt;         // key_exchange_method
        resp->set_key_exchange_method(text);
        if (!r.str(text)) return std::nullopt;         // encrypted_session_key
        resp->set_encrypted_session_key(text);
        if (!r.u32(owner_exists)) return std::nullopt;
        resp->set_owner_exists(owner_exists != 0);
        if (r.u16(udp_port)) resp->set_server_udp_port(udp_port);
        if (r.u16(video_port)) resp->set_server_video_udp_port(video_port);
        ok = true;
        break;
    }
    // ---- 频道列表 ----
    case 7: {
        uint32_t count = 0;
        if (!r.u32(count)) return std::nullopt;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t len = 0;
            Reader sub(r);
            if (!r.u32(len) || !r.slice(len, sub)) return std::nullopt;
            if (!readChannelInfo(sub, msg.mutable_channel_list()->add_channels(), 0)) {
                return std::nullopt;
            }
        }
        ok = true;
        break;
    }
    // ---- 用户进入/离开/说话 ----
    case 8: {
        auto* joined = msg.mutable_user_joined();
        uint32_t user_len = 0;
        if (!r.u32(user_len)) return std::nullopt;
        if (user_len > 0) {
            Reader sub(r);
            if (!r.slice(user_len, sub)) return std::nullopt;
            if (!readUserInfo(sub, joined->mutable_user())) return std::nullopt;
        }
        uint64_t channel_id = 0;
        if (!r.u64(channel_id)) return std::nullopt;
        joined->set_channel_id(channel_id);
        ok = true;
        break;
    }
    case 9: {
        auto* left = msg.mutable_user_left();
        uint64_t user_id = 0;
        uint64_t channel_id = 0;
        if (!r.u64(user_id) || !r.u64(channel_id)) return std::nullopt;
        left->set_user_id(user_id);
        left->set_channel_id(channel_id);
        ok = true;
        break;
    }
    case 10: {
        auto* speaking = msg.mutable_user_speaking();
        uint64_t user_id = 0;
        bool active = false;
        if (!r.u64(user_id) || !r.boolean(active)) return std::nullopt;
        speaking->set_user_id(user_id);
        speaking->set_speaking(active);
        ok = true;
        break;
    }
    case 11: {
        bool active = false;
        if (!r.boolean(active)) return std::nullopt;
        msg.mutable_ptt_toggle()->set_active(active);
        ok = true;
        break;
    }
    case 12: {
        bool muted = false;
        if (!r.boolean(muted)) return std::nullopt;
        msg.mutable_mute_toggle()->set_muted(muted);
        ok = true;
        break;
    }
    // ---- 服务器消息 ----
    case 13: {
        std::string text;
        if (!r.str(text)) return std::nullopt;
        msg.mutable_server_message()->set_text(text);
        ok = true;
        break;
    }
    // ---- UDP ping 响应 ----
    case 17: {
        auto* pong = msg.mutable_udp_ping_response();
        uint32_t sequence = 0;
        bool reachable = false;
        if (!r.u32(sequence) || !r.boolean(reachable)) return std::nullopt;
        pong->set_sequence(sequence);
        pong->set_udp_reachable(reachable);
        ok = true;
        break;
    }
    // ---- 聊天广播 ----
    case 31: {
        auto* chat = msg.mutable_chat_broadcast();
        uint64_t sender_id = 0;
        uint64_t channel_id = 0;
        uint64_t timestamp = 0;
        std::string sender_name;
        std::string text;
        if (!r.u64(sender_id) || !r.str(sender_name) || !r.u64(channel_id) ||
            !r.str(text) || !r.u64(timestamp)) {
            return std::nullopt;
        }
        chat->set_sender_id(sender_id);
        chat->set_sender_name(sender_name);
        chat->set_channel_id(channel_id);
        chat->set_text(text);
        chat->set_timestamp(timestamp);
        ok = true;
        break;
    }
    default:
        return std::nullopt;
    }

    if (!ok) return std::nullopt;
    return msg;
}

} // namespace nevo