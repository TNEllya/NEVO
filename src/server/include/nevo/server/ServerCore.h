#pragma once
/**
 * @file ServerCore.h
 * @brief NEVO Server Core
 *
 * ServerCore is the main entry class for the NEVO VoIP server, responsible for:
 *   - TCP connection acceptance (control channel)
 *   - UDP voice packet reception and relay
 *   - Client session lifecycle management
 *   - Server startup and graceful shutdown
 *
 * Architecture:
 *   - TCP control channel: for control messages (login, channel management, key exchange)
 *   - UDP voice channel: for real-time voice data transmission (low latency)
 *   - Both channels are linked through ClientSession (shared user state)
 *
 * Threading model:
 *   - io_context runs on a multi-threaded thread pool
 *   - All async operations are sequenced through strand
 *   - Shared state is protected by mutex
 *
 * Usage:
 * @code
 *   boost::asio::io_context io_ctx;
 *   nevo::ServerCore server(io_ctx, 24800, 24801);
 *   server.initialize("nevo_server.db");
 *   server.start();
 *   // Run io_context thread pool...
 *   server.shutdown();
 * @endcode
 */

#include "nevo/core/common/Types.h"
#include "nevo/core/common/Result.h"
#include "nevo/core/model/Permission.h"
#include "nevo/server/ServerConfig.h"
#include "nevo/network/TcpConnection.h"
#include "nevo/network/UdpSocket.h"
#include "nevo/network/VoiceCrypto.h"

// Protobuf generated
#include "common.pb.h"

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>

#include <memory>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <thread>
#include <functional>
#include <chrono>
#include <optional>

namespace nevo {

// ============================================================
// Forward declarations
// ============================================================

class Database;
class ChannelManager;
class ClientSession;
class AudioRelay;
class VideoRelay;
class ControlServer;

// ============================================================
// Status snapshots (for UI display)
// ============================================================

/// Session information snapshot
struct SessionSnapshot {
    uint64_t session_id = 0;            ///< Session ID
    uint64_t user_id = 0;               ///< User ID (0 if not authenticated)
    std::string username;               ///< Username
    std::string remote_address;         ///< Remote address
    std::string current_channel;        ///< Current channel name
    bool is_authenticated = false;      ///< Whether authenticated
    bool is_speaking = false;           ///< Whether currently speaking
    bool is_muted = false;              ///< Whether muted
};

/// Channel information snapshot
struct ChannelSnapshot {
    uint64_t channel_id = 0;            ///< Channel ID
    std::string channel_name;           ///< Channel name
    uint64_t parent_id = 0;             ///< Parent channel ID
    uint32_t user_count = 0;            ///< Number of users in channel
};

/// Server overall status snapshot
struct ServerStatusSnapshot {
    bool is_running = false;                           ///< Whether running
    uint16_t tcp_port = 0;                             ///< TCP port
    uint16_t udp_port = 0;                             ///< UDP port
    size_t active_sessions = 0;                        ///< Active session count
    size_t authenticated_users = 0;                    ///< Authenticated user count
    size_t total_channels = 0;                         ///< Total channel count
    uint64_t packets_relayed = 0;                      ///< Packets relayed
    uint64_t packets_dropped = 0;                      ///< Packets dropped
    uint64_t uptime_seconds = 0;                       ///< Uptime (seconds)
    std::vector<SessionSnapshot> sessions;             ///< Session list
    std::vector<ChannelSnapshot> channels;             ///< Channel list
    std::string ipv4_address;                          ///< Local IPv4 address
    std::string ipv6_address;                          ///< Local IPv6 address
};

/// 1v1 视频通话的服务器端状态（仅信令/媒体路由用）
struct VideoCallInfo {
    uint64_t call_id = 0;
    UserId caller;
    UserId callee;
    bool accepted = false;
    std::chrono::steady_clock::time_point created_at;
};

/// createVideoCall 的失败原因
enum class VideoCallCreateResult {
    Ok,
    InvalidTarget,
    AlreadyExists,
    CallerBusy,
    CalleeBusy,
};

// ============================================================
// ServerCore class
// ============================================================

/**
 * @class ServerCore
 * @brief NEVO Server Core
 *
 * Main server class, coordinating all subsystems.
 * Non-copyable, non-movable.
 */
class ServerCore {
public:
    /**
     * @brief Constructor
     * @param io_ctx    Boost.Asio I/O context reference
     * @param tcp_port  TCP listening port (control channel)
     * @param udp_port  UDP listening port (voice channel)
     */
    ServerCore(boost::asio::io_context& io_ctx,
               uint16_t tcp_port,
               uint16_t udp_port);

    /// Destructor
    ~ServerCore();

    // Non-copyable and non-movable
    ServerCore(const ServerCore&) = delete;
    ServerCore& operator=(const ServerCore&) = delete;
    ServerCore(ServerCore&&) = delete;
    ServerCore& operator=(ServerCore&&) = delete;

    // ============================================================
    // Lifecycle management
    // ============================================================

    /**
     * @brief Initialize the server
     *
     * Initializes database, channel manager, audio relay, and other subsystems.
     *
     * @param db_path Database file path
     * @return Result<void> Success or error
     */
    Result<void> initialize(const std::string& db_path);

    /**
     * @brief Start the server
     *
     * Starts TCP accept loop and UDP receive loop.
     * This method is non-blocking; the server runs on the io_context thread pool.
     */
    void start();

    /**
     * @brief Gracefully shut down the server
     *
     * Steps:
     *   1. Stop accepting new connections
     *   2. Disconnect all existing clients
     *   3. Close UDP socket
     *   4. Close TCP acceptor
     */
    void shutdown();

    /**
     * @brief Check if the server is running
     * @return true if the server has started and not yet shut down
     */
    bool isRunning() const;

    /**
     * @brief Get the UDP listening port
     * @return UDP port number
     */
    uint16_t udpPort() const { return udp_port_; }

    // ============================================================
    // Client event callbacks
    // ============================================================

    /**
     * @brief Client connected callback
     *
     * Called by ClientSession after successful user login.
     * Adds the session to the active session list.
     *
     * @param session Client session
     */
    void onClientConnected(std::shared_ptr<ClientSession> session);

    /**
     * @brief Client disconnected callback
     *
     * Called by ClientSession when disconnecting.
     * Removes from the active session list and cleans up AudioRelay mappings.
     *
     * @param session Client session
     */
    void onClientDisconnected(std::shared_ptr<ClientSession> session);

    // ============================================================
    // Status snapshots (for UI polling)
    // ============================================================

    /**
     * @brief Get the current server status snapshot
     *
     * Thread-safe, can be called from any thread. Returns a complete copy of the current state.
     */
    ServerStatusSnapshot getStatusSnapshot() const;

    /**
     * @brief Get the list of active sessions
     *
     * Returns session information for all connected clients.
     */
    std::vector<SessionSnapshot> getActiveSessions() const;

    // ============================================================
    // Simple stat queries
    // ============================================================

    /// Get total connected client count
    int totalClients() const;

    /// Get authenticated client count
    int authenticatedClients() const;

    /// Get total channel count
    int totalChannels() const;

    /// Get total packets relayed
    uint64_t packetsRelayed() const;

    /// Get total packets dropped
    uint64_t packetsDropped() const;

    /// Get server start time (ms since epoch), 0 if not started
    uint64_t startTimeMs() const;

    // ============================================================
    // UI callback hooks (optional, set by GUI layer)
    // ============================================================

    /// Client connect/disconnect callback function type
    using ClientEventCallback = std::function<void(const SessionSnapshot&, bool connected)>;

    /// Server status change callback function type
    using StatusCallback = std::function<void(const ServerStatusSnapshot&)>;

    /// Set client connect/disconnect event callback (thread-safe)
    void setClientEventCallback(ClientEventCallback callback);

    /// Set server status change callback (thread-safe)
    void setStatusCallback(StatusCallback callback);

    /// Trigger status update (for internal use)
    void notifyStatusUpdate() const;

    // Direct callback members (simpler alternative for GUI injection)
    std::function<void(const SessionSnapshot&, bool connected)> onClientEvent;
    std::function<void(bool running)> onServerStateChanged;
    std::function<void(const std::string& level, const std::string& message)> onLogMessage;
    std::function<void(UserId user_id, const std::string& username)> onAdminAuthenticated;

    // ============================================================
    // Hot-applicable configuration setters
    // ============================================================

    /// Relay a TCP voice frame to AudioRelay (called by ClientSession)
    void relayTcpVoicePacket(const uint8_t* data, uint32_t size, UserId sender_id);

    /// Relay a TCP video frame to VideoRelay (called by ClientSession)
    void relayTcpVideoPacket(const uint8_t* data, uint32_t size, UserId sender_id);

    /// Set max users limit (takes effect immediately)
    void setMaxUsers(int max_users);

    /// Get current max users limit
    int maxUsers() const;

    /// Set welcome message (takes effect immediately for new connections)
    void setWelcomeMessage(const std::string& message);

    /// Get current welcome message
    std::string welcomeMessage() const;

    /// Set log level (takes effect immediately)
    void setLogLevel(const std::string& level);

    /// Get current log level
    std::string logLevel() const;

    // ============================================================
    // SSL/TLS configuration
    // ============================================================

    /// Enable or disable TLS on the TCP control channel (must call before start())
    void setSslEnabled(bool enabled);

    /// Check if TLS is enabled
    bool isSslEnabled() const;

    /// Set the server TLS certificate file (PEM format, must call before start())
    void setSslCertificateFile(const std::string& cert_path);

    /// Set the server TLS private key file (PEM format, must call before start())
    void setSslPrivateKeyFile(const std::string& key_path);

    /// Set the CA certificate file for client certificate verification (mTLS, optional)
    void setSslCaFile(const std::string& ca_path);

    // ============================================================
    // Control server (for Python GUI IPC)
    // ============================================================

    /// Set the control port for the IPC control server (must call before start())
    void setControlPort(uint16_t port);

    /// Get the control server (nullptr if not started)
    ControlServer* controlServer();

    // ============================================================
    // Queries
    // ============================================================

    /**
     * @brief Get database pointer
     * @return Database shared_ptr
     */
    std::shared_ptr<Database> database();

    /**
     * @brief Get channel manager pointer
     * @return Channel manager shared_ptr
     */
    std::shared_ptr<ChannelManager> channelManager();

    /**
     * @brief Get the server session key for voice encryption (legacy shared key)
     * @return Pointer to 32-byte session key
     */
    const uint8_t* serverSessionKey() const { return server_session_key_.data(); }

    /**
     * @brief 为指定客户端生成独立的会话密钥，并用其公钥加密
     *
     * @param user_id          用户 ID
     * @param client_public_key 客户端 Curve25519 公钥（32 字节）
     * @param reuse_existing   同账号多设备场景下，若该用户已有会话密钥则复用（用于重复登录）；
     *                         密钥轮换时需传 false 以强制生成新密钥
     * @return 加密后的会话密钥（crypto_box_seal 密文），失败返回空 vector
     */
    std::vector<uint8_t> generateSessionKeyForClient(
        UserId user_id,
        const std::vector<uint8_t>& client_public_key,
        bool reuse_existing = false);

    /**
     * @brief 获取指定客户端的明文会话密钥
     * @param user_id 用户 ID
     * @return 32 字节密钥指针，不存在返回 nullptr
     */
    const uint8_t* getClientSessionKey(UserId user_id) const;

    /**
     * @brief 移除客户端的会话密钥（断开连接时调用）
     * @param user_id 用户 ID
     */
    void removeClientSessionKey(UserId user_id);

    /**
     * @brief 直接设置客户端的会话密钥（用于共享密钥回退模式）
     * @param user_id 用户 ID
     * @param key 密钥数据指针
     * @param key_size 密钥长度（必须为 CRYPTO_KEY_SIZE）
     */
    void setClientSessionKey(UserId user_id, const uint8_t* key, size_t key_size);

    /**
     * @brief Broadcast channel list update to all connected clients
     *
     * Sends a ChannelListUpdate protobuf message to every authenticated
     * client session. Should be called after any channel modification
     * (create, delete, rename, user join/leave).
     */
    void broadcastChannelListUpdate();

    /// 设置频道采样率（仅管理员；保存后在 channel list 广播中下发）
    void setChannelQuality(uint64_t channel_id, uint32_t sample_rate);
    /// 读取频道采样率（未设置时返回 48000）
    uint32_t channelQuality(uint64_t channel_id) const;
    void broadcastScreenShareState(UserId sharer_id, bool is_sharing,
                                   int source_type, const std::string& source_name,
                                   int width, int height);

    /**
     * @brief Update AudioRelay channel mapping for a user
     *
     * Called when a user joins/leaves a channel to keep AudioRelay's
     * client_map_ channel information in sync.
     *
     * @param user_id    User ID
     * @param channel_id New channel ID
     */
    void updateAudioRelayChannel(UserId user_id, ChannelId channel_id);

    void updateVideoRelayChannel(UserId user_id, ChannelId channel_id);
    void addVideoRelayMapping(UserId user_id,
                              const boost::asio::ip::udp::endpoint& ep,
                              ChannelId channel_id);
    void removeVideoRelayMapping(UserId user_id);
    uint16_t videoUdpPort() const { return video_udp_port_; }

    /**
     * @brief Broadcast user joined channel notification to all clients
     * @param user_info User info of the joined user
     * @param channel_id Channel the user joined
     */
    void broadcastUserJoined(const common::UserInfo& user_info, ChannelId channel_id);

    /**
     * @brief Broadcast user left channel notification to all clients
     * @param user_id User ID of the left user
     * @param channel_id Channel the user left
     */
    void broadcastUserLeft(UserId user_id, ChannelId channel_id);

    /**
     * @brief Broadcast user speaking state change to all clients
     * @param user_id User ID
     * @param speaking Whether the user is speaking
     */
    void broadcastUserSpeaking(UserId user_id, bool speaking);

    /**
     * @brief Broadcast a chat message to all users in a specific channel
     * @param sender_id Sender user ID
     * @param sender_name Sender username
     * @param channel_id Target channel ID
     * @param text Chat message text
     */
    void broadcastChatMessage(UserId sender_id,
                               const std::string& sender_name,
                               ChannelId channel_id,
                               const std::string& text);

    /**
     * @brief Perform a key rotation and notify all clients
     *
     * Generates a new server session key, moves the current key to old,
     * and sends KeyRotationRequest to all authenticated clients.
     * Called periodically by the key rotation timer.
     */
    void rotateSessionKey();

    /**
     * @brief Get the permission manager
     * @return PermissionManager pointer
     */
    PermissionManager* permissionManager();

    /**
     * @brief Find client session by user ID
     * @param user_id User ID
     * @return Client session, nullptr if not found
     */
    std::shared_ptr<ClientSession> getClientSession(UserId user_id);

    // ============================================================
    // 1v1 视频通话信令注册表
    // ============================================================

    /// 登记一个 pending 通话；同一用户同时只能参与一个通话
    VideoCallCreateResult createVideoCall(uint64_t call_id, UserId caller, UserId callee);

    /// 查询通话（不存在返回 nullopt）
    std::optional<VideoCallInfo> getVideoCall(uint64_t call_id) const;

    /// 被叫接受通话：标记 accepted 并向 VideoRelay 登记双方
    bool acceptVideoCall(uint64_t call_id, UserId callee);

    /// 结束通话：仅参与者可结束；返回被移除的通话信息
    std::optional<VideoCallInfo> endVideoCall(uint64_t call_id, UserId requester);

    /// 用户断线：移除其参与的所有通话并返回（由调用方发送 PeerDisconnected）
    std::vector<VideoCallInfo> removeVideoCallsForUser(UserId user_id);

    // ============================================================
    // 管理员管理
    // ============================================================

    /**
     * @brief 验证管理员密码
     *
     * 比对客户端提供的密码与服务器配置的管理员密码。
     * 匹配成功则将用户提升为管理员权限组。
     *
     * @param user_id   申请认证的用户 ID
     * @param password  客户端提供的管理员密码
     * @return Result<void> 成功或错误信息
     */
    Result<void> authenticateAdmin(UserId user_id, const std::string& password);

    /**
     * @brief 校验管理员密码（仅哈希校验，不涉及用户会话）
     *
     * 供管理面（ControlServer / Web 管理端）登录使用。
     *
     * @param password 管理员密码
     * @return Result<void> 成功或错误（Incorrect admin password / not set）
     */
    Result<void> verifyAdminPassword(const std::string& password);

    /**
     * @brief 设置服务器名称
     * @param server_name 新的服务器名称
     * @return Result<void>
     */
    Result<void> setServerName(const std::string& server_name);

    /// Get current server name
    std::string serverName() const;

    /// Collect local IPv4/IPv6 addresses (non-loopback, up interfaces)
    std::pair<std::string, std::string> collectLocalAddresses() const;

    /// Set admin password (via IPC config) — persists encrypted hash to disk
    void setAdminPassword(const std::string& password);

    /// Check if admin password is set
    bool isAdminPasswordSet() const;

    // ============================================================
    // 管理面认证令牌（ControlServer / Web 管理端 IPC 鉴权）
    // ============================================================

    /**
     * @brief 生成新的管理认证令牌（会使旧令牌立即失效）
     * @return 新的令牌（hex 字符串）
     */
    std::string generateAdminAuthToken();

    /**
     * @brief 获取当前管理认证令牌（不存在则生成）
     * @return 令牌（hex 字符串）
     */
    std::string ensureAdminAuthToken();

    /// 校验管理认证令牌（常量时间比较）
    bool verifyAdminAuthToken(const std::string& token) const;

    /// 是否已存在管理认证令牌
    bool hasAdminAuthToken() const;

    ServerConfig config() const;

private:
    // ============================================================
    // Coroutine methods
    // ============================================================

    /**
     * @brief TCP accept loop (coroutine)
     *
     * Continuously accepts new TCP connections, creating a ClientSession for each.
     * Each new connection's TCP socket is managed by TcpConnection.
     */
    boost::asio::awaitable<void> acceptTcpLoop();

    /**
     * @brief UDP receive loop (coroutine)
     *
     * Continuously receives UDP voice data packets and forwards them to AudioRelay.
     */
    boost::asio::awaitable<void> receiveUdpLoop();

    boost::asio::awaitable<void> receiveVideoUdpLoop();

    /**
     * @brief Start the periodic key rotation timer
     *
     * Every KEY_ROTATION_INTERVAL_SEC seconds, generates a new session key
     * and sends KeyRotationRequest to all authenticated clients.
     */
    void startKeyRotationTimer();

    /**
     * @brief Stop the key rotation timer
     */
    void stopKeyRotationTimer();

    /// 启动/停止 pending 视频通话超时清理定时器
    void startVideoCallSweepTimer();
    void stopVideoCallSweepTimer();
    void sweepExpiredVideoCalls();

    // ============================================================
    // Member variables
    // ============================================================

    /// I/O context reference
    boost::asio::io_context& io_ctx_;

    /// TCP listening port
    uint16_t tcp_port_;

    /// UDP listening port
    uint16_t udp_port_;

    /// TCP acceptor
    boost::asio::ip::tcp::acceptor tcp_acceptor_;

    /// UDP socket (voice channel)
    std::shared_ptr<UdpSocket> udp_socket_;

    /// Database
    std::shared_ptr<Database> db_;

    /// Channel manager
    mutable std::mutex channel_quality_mutex_;
    std::unordered_map<uint64_t, uint32_t> channel_quality_;

    std::shared_ptr<ChannelManager> channel_mgr_;

    /// Permission manager
    std::unique_ptr<PermissionManager> perm_mgr_;

    /// Audio relay
    std::shared_ptr<AudioRelay> audio_relay_;

    uint16_t video_udp_port_ = 0;
    std::shared_ptr<UdpSocket> video_udp_socket_;
    std::shared_ptr<VideoRelay> video_relay_;

    /// Active client sessions: SessionId -> ClientSession
    std::unordered_map<SessionId, std::shared_ptr<ClientSession>> sessions_;

    /// User ID -> SessionId mapping (for fast lookup)
    std::unordered_map<UserId, SessionId> user_session_map_;

    /// Mutex (protects session list)
    mutable std::mutex sessions_mutex_;

    /// Server running state
    std::atomic<bool> running_{false};

    /// Server shutdown flag
    std::atomic<bool> shutdown_requested_{false};

    /// Server start time (ms since epoch)
    uint64_t start_time_ms_ = 0;

    /// Client event callback
    ClientEventCallback client_event_cb_;

    /// Status callback
    StatusCallback status_cb_;

    /// Server session key for voice encryption (32 bytes) — 兼容旧模式
    std::array<uint8_t, CRYPTO_KEY_SIZE> server_session_key_{};

    /// 每客户端独立的会话密钥
    std::unordered_map<UserId, std::array<uint8_t, CRYPTO_KEY_SIZE>> client_session_keys_;
    mutable std::mutex client_keys_mutex_;

    /// Hot-applicable config fields (protected by sessions_mutex_)
    int max_users_ = 100;
    std::string welcome_message_ = "Welcome to the NEVO server!";
    std::string log_level_ = "info";
    std::string server_name_ = "NEVO Server";
    std::string admin_password_hash_;

    /// 管理面认证令牌（ControlServer/Web 管理端 IPC 鉴权，进程内有效）
    mutable std::mutex admin_auth_token_mutex_;
    std::string admin_auth_token_;

    /// Admin password file path (derived from db_path)
    std::string password_file_path_;

    /// Save admin password hash to encrypted local file
    void saveAdminPassword();

    /// Load admin password hash from encrypted local file
    void loadAdminPassword();

    /// Control server for Python GUI IPC
    uint16_t control_port_ = 24433;
    std::unique_ptr<ControlServer> control_server_;

    /// Local addresses advertised in status snapshots
    std::string ipv4_address_;
    std::string ipv6_address_;

    /// Detect and cache the first non-loopback IPv4/IPv6 addresses
    void updateLocalAddresses();

    /// Key rotation timer
    std::unique_ptr<boost::asio::steady_timer> key_rotation_timer_;

    /// 1v1 视频通话注册表（独立锁，不嵌套 sessions_mutex_）
    mutable std::mutex video_calls_mutex_;
    std::unordered_map<uint64_t, VideoCallInfo> video_calls_;
    std::unique_ptr<boost::asio::steady_timer> video_call_sweep_timer_;

    /// Key epoch counter (incremented on each rotation)
    uint64_t key_epoch_ = 0;

    /// SSL/TLS configuration
    bool ssl_enabled_ = false;
    std::string ssl_cert_file_;
    std::string ssl_key_file_;
    std::string ssl_ca_file_;
    std::unique_ptr<boost::asio::ssl::context> ssl_ctx_;
};

} // namespace nevo
