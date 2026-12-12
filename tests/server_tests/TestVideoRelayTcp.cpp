/**
 * @file TestVideoRelayTcp.cpp
 * @brief VideoRelay TCP tunnel relay regression tests.
 *
 * Covers the TCP tunnel path that was previously untested:
 *   1. A TCP sender must not pollute client_map_/endpoint_to_user_ with its
 *      placeholder endpoint (0.0.0.0:0), which used to cause duplicate
 *      delivery when another member sent a UDP packet afterwards.
 *   2. A TCP-only receiver (no UDP endpoint mapping) must still receive
 *      relayed video through the TCP sender callback.
 *   3. Channel isolation: members of other channels never receive the frame.
 *   4. Header sender_id spoofing on the TCP path is dropped (fail-closed).
 *   5. Missing header sender_id is backfilled from the authenticated session
 *      and the re-encryption AAD is rebuilt accordingly.
 *   6. UDP fallback still works when the receiver has no TCP session.
 */

#include <gtest/gtest.h>

#include <boost/asio.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "nevo/server/VideoRelay.h"
#include "nevo/server/ChannelManager.h"
#include "nevo/server/Database.h"
#include "nevo/network/UdpSocket.h"
#include "nevo/network/VoiceCrypto.h"
#include "nevo/core/common/Types.h"

#include "video.pb.h"

namespace nevo {
namespace {

std::string makeTempDbPath() {
    static int counter = 0;
    auto path = std::filesystem::temp_directory_path() /
                ("nevo_video_relay_test_" + std::to_string(++counter) + ".db");
    return path.string();
}

void fillKey(std::array<uint8_t, CRYPTO_KEY_SIZE>& key, int seed) {
    for (size_t i = 0; i < CRYPTO_KEY_SIZE; ++i) {
        key[i] = static_cast<uint8_t>((seed * 11 + static_cast<int>(i) * 17 + 23) & 0xFF);
    }
}

// Builds [2B header length][protobuf VideoPacketHeader][nonce|ciphertext|tag].
// AAD is the serialized protobuf header (same contract as VideoRelay).
std::vector<uint8_t> buildVideoPacket(VoiceCrypto& crypto,
                                      UserId sender_id,
                                      ChannelId channel_id,
                                      uint32_t sequence,
                                      const std::vector<uint8_t>& payload,
                                      bool tcp_tunnel,
                                      bool omit_sender_id = false,
                                      uint64_t call_id = 0) {
    video::VideoPacketHeader header;
    header.set_sequence_number(sequence);
    header.set_sender_id(omit_sender_id ? 0 : sender_id.value);
    header.set_channel_id(channel_id.value);
    header.set_call_id(call_id);
    header.set_timestamp(123456);
    header.set_frame_type(0);          // key frame
    header.set_fragment_index(0);
    header.set_fragment_total(1);
    header.set_width(1280);
    header.set_height(720);
    header.set_fps(30);
    header.set_tcp_tunnel(tcp_tunnel);

    const size_t header_size = header.ByteSizeLong();
    std::vector<uint8_t> header_buf(header_size);
    header.SerializeToArray(header_buf.data(), static_cast<int>(header_size));

    std::vector<uint8_t> encrypted = crypto.encrypt(
        payload.data(), static_cast<uint32_t>(payload.size()),
        header_buf.data(), header_buf.size());

    uint16_t len = static_cast<uint16_t>(header_size);
    std::vector<uint8_t> packet;
    packet.reserve(2 + header_buf.size() + encrypted.size());
    packet.push_back(static_cast<uint8_t>(len & 0xFF));
    packet.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
    packet.insert(packet.end(), header_buf.begin(), header_buf.end());
    packet.insert(packet.end(), encrypted.begin(), encrypted.end());
    return packet;
}

// Parses a relayed packet and decrypts it with the receiver's key.
bool parseAndDecrypt(VoiceCrypto& crypto,
                     const std::vector<uint8_t>& packet,
                     std::vector<uint8_t>& out_plaintext,
                     uint64_t* out_sender_id = nullptr,
                     uint64_t* out_channel_id = nullptr,
                     uint64_t* out_call_id = nullptr) {
    if (packet.size() < 2) return false;
    uint16_t header_size = static_cast<uint16_t>(packet[0] |
                                                 (packet[1] << 8));
    if (header_size == 0 || 2 + header_size > packet.size()) return false;

    video::VideoPacketHeader header;
    if (!header.ParseFromArray(packet.data() + 2, static_cast<int>(header_size))) {
        return false;
    }

    const size_t enc_off = 2 + header_size;
    if (packet.size() - enc_off < XCHACHA_NONCE_SIZE + POLY1305_TAG_SIZE) {
        return false;
    }
    const uint8_t* nonce = packet.data() + enc_off;
    const uint8_t* ciphertext = nonce + XCHACHA_NONCE_SIZE;
    const size_t ct_len = packet.size() - enc_off - XCHACHA_NONCE_SIZE;

    auto decrypted = crypto.decrypt(
        ciphertext, ct_len, nonce, XCHACHA_NONCE_SIZE,
        packet.data() + 2, header_size);
    if (!decrypted) return false;

    out_plaintext = std::move(*decrypted);
    if (out_sender_id) *out_sender_id = header.sender_id();
    if (out_channel_id) *out_channel_id = header.channel_id();
    if (out_call_id) *out_call_id = header.call_id();
    return true;
}

// ---- Fixture ----

class VideoRelayTcpTest : public ::testing::Test {
protected:
    void SetUp() override {
        user_a_ = UserId(2001);
        user_b_ = UserId(2002);
        user_c_ = UserId(2003);

        db_path_ = makeTempDbPath();
        db_ = std::make_shared<Database>();
        auto db_result = db_->initialize(db_path_);
        ASSERT_TRUE(db_result.ok()) << db_result.error().message();

        channel_mgr_ = std::make_shared<ChannelManager>(db_);
        auto ch_result = channel_mgr_->initialize();
        ASSERT_TRUE(ch_result.ok()) << ch_result.error().message();

        lobby_id_ = channel_mgr_->getDefaultChannel()->id();
        ASSERT_TRUE(lobby_id_);

        auto room_result = channel_mgr_->createChannel(ChannelId(0), "RoomB", UserId(1));
        ASSERT_TRUE(room_result.ok());
        room_id_ = room_result.value();

        // user_a / user_b in Lobby, user_c in RoomB
        ASSERT_TRUE(channel_mgr_->moveUserToChannel(user_a_, lobby_id_).ok());
        ASSERT_TRUE(channel_mgr_->moveUserToChannel(user_b_, lobby_id_).ok());
        ASSERT_TRUE(channel_mgr_->moveUserToChannel(user_c_, room_id_).ok());

        fillKey(key_a_, 1);
        fillKey(key_b_, 2);
        fillKey(key_c_, 3);
        keys_[user_a_] = key_a_;
        keys_[user_b_] = key_b_;
        keys_[user_c_] = key_c_;

        relay_ = std::make_shared<VideoRelay>();
        relay_->setChannelManager(channel_mgr_);
        relay_->setSessionKeyQuery([this](UserId uid) -> const uint8_t* {
            auto it = keys_.find(uid);
            return it != keys_.end() ? it->second.data() : nullptr;
        });

        io_ctx_ = std::make_shared<boost::asio::io_context>();
        relay_udp_ = std::make_shared<UdpSocket>(*io_ctx_);
        auto bind_result = relay_udp_->bind(0);
        ASSERT_FALSE(bind_result) << bind_result.message();
        relay_->setUdpSocket(relay_udp_);
        relay_->setIoContext(*io_ctx_);

        relay_->setTcpSenderCallback(
            [this](UserId uid, const std::vector<uint8_t>& payload) -> bool {
                std::lock_guard<std::mutex> lock(tcp_mutex_);
                tcp_delivered_[uid].push_back(payload);
                return tcp_enabled_.count(uid) > 0;
            });
    }

    void TearDown() override {
        relay_.reset();
        relay_udp_.reset();
        io_ctx_.reset();
        channel_mgr_.reset();
        db_.reset();
        std::error_code ec;
        std::filesystem::remove(db_path_, ec);
    }

    static boost::asio::ip::udp::endpoint makeEndpoint(uint16_t port) {
        return {boost::asio::ip::make_address("127.0.0.1"), port};
    }

    size_t tcpDeliveryCount(UserId uid) {
        std::lock_guard<std::mutex> lock(tcp_mutex_);
        auto it = tcp_delivered_.find(uid);
        return it == tcp_delivered_.end() ? 0 : it->second.size();
    }

    std::vector<uint8_t> lastTcpPayload(UserId uid) {
        std::lock_guard<std::mutex> lock(tcp_mutex_);
        auto it = tcp_delivered_.find(uid);
        if (it == tcp_delivered_.end() || it->second.empty()) return {};
        return it->second.back();
    }

    VoiceCrypto makeCrypto(UserId uid) {
        VoiceCrypto crypto;
        crypto.setSessionKey(keys_[uid].data());
        return crypto;
    }

    std::string db_path_;
    std::shared_ptr<Database> db_;
    std::shared_ptr<ChannelManager> channel_mgr_;
    std::shared_ptr<VideoRelay> relay_;
    std::shared_ptr<boost::asio::io_context> io_ctx_;
    std::shared_ptr<UdpSocket> relay_udp_;

    std::unordered_map<UserId, std::array<uint8_t, CRYPTO_KEY_SIZE>> keys_;
    std::array<uint8_t, CRYPTO_KEY_SIZE> key_a_{};
    std::array<uint8_t, CRYPTO_KEY_SIZE> key_b_{};
    std::array<uint8_t, CRYPTO_KEY_SIZE> key_c_{};

    std::mutex tcp_mutex_;
    std::map<UserId, std::vector<std::vector<uint8_t>>> tcp_delivered_;
    std::set<UserId> tcp_enabled_;

    ChannelId lobby_id_;
    ChannelId room_id_;
    UserId user_a_;
    UserId user_b_;
    UserId user_c_;
};

// ============================================================
// Tests
// ============================================================

TEST_F(VideoRelayTcpTest, TcpSenderDoesNotDuplicateDelivery) {
    // Both users have a registered UDP endpoint (normal LAN setup).
    relay_->addClientMapping(user_a_, makeEndpoint(41001), lobby_id_);
    relay_->addClientMapping(user_b_, makeEndpoint(41002), lobby_id_);

    // user_a sends one frame over the TCP tunnel first. Under the old code
    // this created a bogus "0.0.0.0:0" mapping for user_a.
    VoiceCrypto crypto_a = makeCrypto(user_a_);
    const std::vector<uint8_t> payload_a = {1, 2, 3, 4, 5};
    auto packet_a = buildVideoPacket(crypto_a, user_a_, lobby_id_, 1, payload_a, true);
    boost::asio::ip::udp::endpoint dummy_endpoint;
    relay_->handleVideoPacket(packet_a.data(), static_cast<uint32_t>(packet_a.size()),
                              dummy_endpoint, user_a_);

    // Now user_b sends a UDP frame; user_a should receive it exactly once
    // (TCP preferred). Previously the bogus endpoint produced a second copy.
    tcp_enabled_ = {user_a_};
    VoiceCrypto crypto_b = makeCrypto(user_b_);
    const std::vector<uint8_t> payload_b = {9, 8, 7};
    auto packet_b = buildVideoPacket(crypto_b, user_b_, lobby_id_, 2, payload_b, false);
    relay_->handleVideoPacket(packet_b.data(), static_cast<uint32_t>(packet_b.size()),
                              makeEndpoint(41002));

    EXPECT_EQ(tcpDeliveryCount(user_a_), 1u);

    // And the delivered frame really is user_b's payload.
    VoiceCrypto rx_a = makeCrypto(user_a_);
    std::vector<uint8_t> plaintext;
    uint64_t sender_id = 0;
    ASSERT_TRUE(parseAndDecrypt(rx_a, lastTcpPayload(user_a_), plaintext, &sender_id));
    EXPECT_EQ(sender_id, user_b_.value);
    EXPECT_EQ(plaintext, payload_b);

    io_ctx_->run_for(std::chrono::milliseconds(50));
}

TEST_F(VideoRelayTcpTest, TcpOnlyReceiverReceivesViaTcp) {
    // user_b has NO UDP mapping (client_video_udp_port == 0 / pure TCP mode),
    // but has an authenticated TCP session (callback returns true).
    relay_->addClientMapping(user_a_, makeEndpoint(41011), lobby_id_);
    tcp_enabled_ = {user_b_};

    VoiceCrypto crypto_a = makeCrypto(user_a_);
    const std::vector<uint8_t> payload = {0xAA, 0xBB, 0xCC, 0xDD};
    auto packet = buildVideoPacket(crypto_a, user_a_, lobby_id_, 10, payload, false);
    relay_->handleVideoPacket(packet.data(), static_cast<uint32_t>(packet.size()),
                              makeEndpoint(41011));

    ASSERT_EQ(tcpDeliveryCount(user_b_), 1u);

    VoiceCrypto rx_b = makeCrypto(user_b_);
    std::vector<uint8_t> plaintext;
    uint64_t sender_id = 0;
    uint64_t channel_id = 0;
    ASSERT_TRUE(parseAndDecrypt(rx_b, lastTcpPayload(user_b_), plaintext,
                                &sender_id, &channel_id));
    EXPECT_EQ(plaintext, payload);
    EXPECT_EQ(sender_id, user_a_.value);
    EXPECT_EQ(channel_id, lobby_id_.value);

    io_ctx_->run_for(std::chrono::milliseconds(50));
}

TEST_F(VideoRelayTcpTest, ChannelIsolationKeepsOtherChannelsOut) {
    relay_->addClientMapping(user_a_, makeEndpoint(41021), lobby_id_);
    relay_->addClientMapping(user_b_, makeEndpoint(41022), lobby_id_);
    relay_->addClientMapping(user_c_, makeEndpoint(41023), room_id_);

    // All three could receive over TCP if they were in the same channel.
    tcp_enabled_ = {user_a_, user_b_, user_c_};

    VoiceCrypto crypto_a = makeCrypto(user_a_);
    const std::vector<uint8_t> payload = {42, 43, 44};
    auto packet = buildVideoPacket(crypto_a, user_a_, lobby_id_, 20, payload, false);
    relay_->handleVideoPacket(packet.data(), static_cast<uint32_t>(packet.size()),
                              makeEndpoint(41021));

    EXPECT_EQ(tcpDeliveryCount(user_b_), 1u);
    EXPECT_EQ(tcpDeliveryCount(user_c_), 0u);

    io_ctx_->run_for(std::chrono::milliseconds(50));
}

TEST_F(VideoRelayTcpTest, TcpPathRejectsSpoofedHeaderSenderId) {
    relay_->addClientMapping(user_b_, makeEndpoint(41031), lobby_id_);
    tcp_enabled_ = {user_b_};

    VoiceCrypto crypto_a = makeCrypto(user_a_);
    // Header claims sender_id = user_b, but the authenticated TCP session is user_a.
    const std::vector<uint8_t> payload = {1, 1, 1};
    auto packet = buildVideoPacket(crypto_a, user_b_, lobby_id_, 30, payload, true);

    boost::asio::ip::udp::endpoint dummy_endpoint;
    relay_->handleVideoPacket(packet.data(), static_cast<uint32_t>(packet.size()),
                              dummy_endpoint, user_a_);

    EXPECT_EQ(tcpDeliveryCount(user_b_), 0u);
    EXPECT_EQ(relay_->packetsDropped(), 1u);
}

TEST_F(VideoRelayTcpTest, TcpPathBackfillsMissingSenderIdAndRebuildsAad) {
    relay_->addClientMapping(user_b_, makeEndpoint(41041), lobby_id_);
    tcp_enabled_ = {user_b_};

    VoiceCrypto crypto_a = makeCrypto(user_a_);
    const std::vector<uint8_t> payload = {7, 7, 7, 7};
    // Sender omits sender_id in the header; relay must backfill it and
    // re-encrypt with the updated header as AAD.
    auto packet = buildVideoPacket(crypto_a, user_a_, lobby_id_, 40, payload,
                                   true, /*omit_sender_id=*/true);

    boost::asio::ip::udp::endpoint dummy_endpoint;
    relay_->handleVideoPacket(packet.data(), static_cast<uint32_t>(packet.size()),
                              dummy_endpoint, user_a_);

    ASSERT_EQ(tcpDeliveryCount(user_b_), 1u);

    VoiceCrypto rx_b = makeCrypto(user_b_);
    std::vector<uint8_t> plaintext;
    uint64_t sender_id = 0;
    ASSERT_TRUE(parseAndDecrypt(rx_b, lastTcpPayload(user_b_), plaintext, &sender_id));
    EXPECT_EQ(plaintext, payload);
    EXPECT_EQ(sender_id, user_a_.value);

    io_ctx_->run_for(std::chrono::milliseconds(50));
}

TEST_F(VideoRelayTcpTest, UdpFallbackWorksWithoutTcpSession) {
    // user_b has no TCP session (callback returns false) but a UDP endpoint.
    boost::asio::ip::udp::socket receiver(*io_ctx_);
    receiver.open(boost::asio::ip::udp::v4());
    receiver.bind(boost::asio::ip::udp::endpoint(
        boost::asio::ip::make_address("127.0.0.1"), 0));
    receiver.non_blocking(true);
    const auto receiver_ep = receiver.local_endpoint();

    relay_->addClientMapping(user_a_, makeEndpoint(41051), lobby_id_);
    relay_->addClientMapping(user_b_, receiver_ep, lobby_id_);
    tcp_enabled_ = {};

    VoiceCrypto crypto_a = makeCrypto(user_a_);
    const std::vector<uint8_t> payload = {5, 5, 5, 5, 5, 5};
    auto packet = buildVideoPacket(crypto_a, user_a_, lobby_id_, 50, payload, false);
    relay_->handleVideoPacket(packet.data(), static_cast<uint32_t>(packet.size()),
                              makeEndpoint(41051));

    // Drive the relay's async UDP send.
    std::vector<uint8_t> received(2048);
    boost::asio::ip::udp::endpoint from;
    boost::system::error_code ec;
    size_t received_size = 0;
    for (int attempt = 0; attempt < 50 && received_size == 0; ++attempt) {
        io_ctx_->run_for(std::chrono::milliseconds(10));
        received_size = receiver.receive_from(
            boost::asio::buffer(received), from, 0, ec);
        if (ec == boost::asio::error::would_block ||
            ec == boost::asio::error::try_again) {
            received_size = 0;
            ec.clear();
        } else if (ec) {
            break;
        }
    }

    ASSERT_EQ(ec.value(), 0) << ec.message();
    ASSERT_GT(received_size, 0u);
    std::vector<uint8_t> udp_packet(received.begin(),
                                    received.begin() + static_cast<long>(received_size));

    VoiceCrypto rx_b = makeCrypto(user_b_);
    std::vector<uint8_t> plaintext;
    ASSERT_TRUE(parseAndDecrypt(rx_b, udp_packet, plaintext));
    EXPECT_EQ(plaintext, payload);
}

// ============================================================
// 1v1 视频通话：call_id 媒体隔离
// ============================================================

TEST_F(VideoRelayTcpTest, CallIdOnlyDeliversToRegisteredParticipants) {
    // A/B/C 同频道；只有 A/B 是 call=777 的参与者。
    relay_->addClientMapping(user_c_, makeEndpoint(41061), lobby_id_);
    tcp_enabled_ = {user_a_, user_b_, user_c_};
    relay_->registerCallParticipant(777, user_a_);
    relay_->registerCallParticipant(777, user_b_);

    VoiceCrypto crypto_a = makeCrypto(user_a_);
    const std::vector<uint8_t> payload = {0x11, 0x22, 0x33};
    auto packet = buildVideoPacket(crypto_a, user_a_, lobby_id_, 60, payload,
                                   true, false, 777);

    boost::asio::ip::udp::endpoint dummy_endpoint;
    relay_->handleVideoPacket(packet.data(), static_cast<uint32_t>(packet.size()),
                              dummy_endpoint, user_a_);

    EXPECT_EQ(tcpDeliveryCount(user_b_), 1u);
    EXPECT_EQ(tcpDeliveryCount(user_c_), 0u);

    VoiceCrypto rx_b = makeCrypto(user_b_);
    std::vector<uint8_t> plaintext;
    uint64_t call_id = 0;
    ASSERT_TRUE(parseAndDecrypt(rx_b, lastTcpPayload(user_b_), plaintext,
                                nullptr, nullptr, &call_id));
    EXPECT_EQ(plaintext, payload);
    EXPECT_EQ(call_id, 777u);
}

TEST_F(VideoRelayTcpTest, CallIdPacketFromNonParticipantIsDropped) {
    tcp_enabled_ = {user_b_};
    relay_->registerCallParticipant(888, user_b_);

    VoiceCrypto crypto_a = makeCrypto(user_a_);
    const std::vector<uint8_t> payload = {0xDE, 0xAD};
    auto packet = buildVideoPacket(crypto_a, user_a_, lobby_id_, 61, payload,
                                   true, false, 888);

    boost::asio::ip::udp::endpoint dummy_endpoint;
    relay_->handleVideoPacket(packet.data(), static_cast<uint32_t>(packet.size()),
                              dummy_endpoint, user_a_);

    EXPECT_EQ(tcpDeliveryCount(user_b_), 0u);
    EXPECT_GE(relay_->packetsDropped(), 1u);
}

TEST_F(VideoRelayTcpTest, CallIdZeroStillBroadcastsWithinChannel) {
    // 回归：call_id == 0 必须保持原有频道广播语义。
    ASSERT_TRUE(channel_mgr_->moveUserToChannel(user_c_, lobby_id_).ok());
    tcp_enabled_ = {user_b_, user_c_};

    VoiceCrypto crypto_a = makeCrypto(user_a_);
    const std::vector<uint8_t> payload = {0x01, 0x02, 0x03};
    auto packet = buildVideoPacket(crypto_a, user_a_, lobby_id_, 62, payload,
                                   true, false, /*call_id=*/0);

    boost::asio::ip::udp::endpoint dummy_endpoint;
    relay_->handleVideoPacket(packet.data(), static_cast<uint32_t>(packet.size()),
                              dummy_endpoint, user_a_);

    EXPECT_EQ(tcpDeliveryCount(user_b_), 1u);
    EXPECT_EQ(tcpDeliveryCount(user_c_), 1u);
}

TEST_F(VideoRelayTcpTest, CallIdAllowsCrossChannelDelivery) {
    // 1v1 媒体按 call 路由，不依赖同频道：A(Lobby) 与 C(RoomB) 可互发。
    tcp_enabled_ = {user_c_};
    relay_->registerCallParticipant(999, user_a_);
    relay_->registerCallParticipant(999, user_c_);

    VoiceCrypto crypto_a = makeCrypto(user_a_);
    const std::vector<uint8_t> payload = {0xCA, 0xFE};
    auto packet = buildVideoPacket(crypto_a, user_a_, lobby_id_, 63, payload,
                                   true, false, 999);

    boost::asio::ip::udp::endpoint dummy_endpoint;
    relay_->handleVideoPacket(packet.data(), static_cast<uint32_t>(packet.size()),
                              dummy_endpoint, user_a_);

    EXPECT_EQ(tcpDeliveryCount(user_c_), 1u);
}

}  // namespace
}  // namespace nevo
