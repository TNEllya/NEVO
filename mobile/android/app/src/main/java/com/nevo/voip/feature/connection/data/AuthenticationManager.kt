package com.nevo.voip.feature.connection.data

import android.content.Context
import android.util.Log
import com.nevo.voip.core.crypto.CryptoManager
import com.nevo.voip.core.datastore.NevoPreferences
import com.nevo.voip.core.model.LoginRequest
import com.nevo.voip.core.model.LoginResponse
import com.nevo.voip.core.network.TcpConnectionManager
import com.nevo.voip.core.protocol.MessageType
import com.nevo.voip.core.protocol.ProtocolSerializer
import dagger.hilt.android.qualifiers.ApplicationContext
import javax.inject.Inject
import javax.inject.Singleton

data class AuthenticationResult(
    val loginResponse: LoginResponse,
    val sessionKey: ByteArray,
    val serverUdpPort: Int,
    val sessionToken: String,
    val userId: Long,
    val serverName: String,
    val privateKey: ByteArray
)

@Singleton
class AuthenticationManager @Inject constructor(
    private val cryptoManager: CryptoManager,
    @ApplicationContext private val context: Context
) {
    companion object {
        private const val TAG = "AuthMgr"
    }

    private val preferences = NevoPreferences(context)

    suspend fun authenticate(
        username: String,
        password: String,
        host: String,
        port: Int,
        tcpConnectionManager: TcpConnectionManager
    ): Result<AuthenticationResult> {
        val nativeCryptoAvailable = cryptoManager.init()

        // Generate key pair
        val publicKey: ByteArray
        val privateKey: ByteArray
        try {
            val (pub, priv) = cryptoManager.generateKeyPair()
            publicKey = pub
            privateKey = priv
        } catch (e: Exception) {
            val error = "Crypto initialization failed: ${e.message}"
            Log.e(TAG, error)
            return Result.failure(Exception(error))
        }

        // Build and send login request
        // 注意：控制通道（TCP）当前无 TLS，密码以明文字节直接发送。
        // 生产部署必须启用服务端 TLS（NEVO_TLS）后再上线；本任务不实现 TLS。
        val authCredential = password.toByteArray(Charsets.UTF_8)
        val keyExchangeMethods = if (nativeCryptoAvailable) {
            listOf("X25519+crypto_box_seal", "X25519")
        } else {
            listOf("X25519")
        }
        val clientPublicKey = if (nativeCryptoAvailable) publicKey else ByteArray(0)
        val loginRequest = LoginRequest(
            username = username,
            authCredential = authCredential,
            keyExchangeMethods = keyExchangeMethods,
            clientPublicKey = clientPublicKey,
            clientUdpPort = 0,
            clientVideoUdpPort = 0
        )

        val serialized = ProtocolSerializer.serializeControlMessage(MessageType.LOGIN_REQUEST, loginRequest)
        Log.d(TAG, "Sending LoginRequest: ${serialized.size} bytes")
        val sendResult = tcpConnectionManager.sendMessage(
            MessageType.LOGIN_REQUEST.id,
            serialized
        )
        if (sendResult.isFailure) {
            val error = sendResult.exceptionOrNull()?.message ?: "Failed to send login request"
            Log.e(TAG, "Send login failed: $error")
            return Result.failure(sendResult.exceptionOrNull() ?: Exception(error))
        }
        Log.d(TAG, "LoginRequest sent, waiting for response...")

        // Read login response
        val readResult = tcpConnectionManager.readMessage()
        if (readResult.isFailure) {
            val error = readResult.exceptionOrNull()?.message ?: "Failed to read login response"
            Log.e(TAG, "Read login response failed: $error")
            return Result.failure(readResult.exceptionOrNull() ?: Exception(error))
        }

        val (messageType, payload) = readResult.getOrThrow()
        Log.d(TAG, "Received message type=$messageType payloadSize=${payload.size}")
        if (messageType != MessageType.LOGIN_RESPONSE.id) {
            val error = "Unexpected message type: $messageType"
            Log.e(TAG, error)
            return Result.failure(Exception(error))
        }

        val (decodedType, deserializedMsg) = ProtocolSerializer.deserializeControlMessage(payload)
        Log.d(TAG, "Deserialized control message: decodedType=$decodedType, msg=${deserializedMsg?.javaClass?.simpleName}")
        val loginResponse = deserializedMsg as? LoginResponse
            ?: return Result.failure(Exception("Failed to decode login response"))

        if (loginResponse.result != 0) {
            val error = "Login failed with result code: ${loginResponse.result}"
            Log.e(TAG, error)
            return Result.failure(Exception(error))
        }

        // Decrypt session key
        // 安全铁律：失败即断开。会话密钥解密失败即中止连接并报错给用户，
        // 不做任何降级（不再把服务端公钥截断当私钥重试，更不把密文当会话密钥）。
        val sessionKey = try {
            decryptSessionKey(loginResponse, privateKey)
        } catch (e: Exception) {
            Log.e(TAG, "Session key decryption failed: ${e.message}")
            return Result.failure(e)
        }
        val serverUdpPort = loginResponse.serverUdpPort
        val sessionToken = loginResponse.sessionToken
        val userId = loginResponse.userInfo?.id ?: 0

        val serverName = loginResponse.userInfo?.username?.let {
            if (it.isNotBlank()) it else host
        } ?: host

        // Save last connection info to preferences
        preferences.setLastConnectedHost(host)
        preferences.setLastConnectedPort(port)
        preferences.setLastUsername(username)

        return Result.success(
            AuthenticationResult(
                loginResponse = loginResponse,
                sessionKey = sessionKey,
                serverUdpPort = serverUdpPort,
                sessionToken = sessionToken,
                userId = userId,
                serverName = serverName,
                privateKey = privateKey
            )
        )
    }

    private fun decryptSessionKey(loginResponse: LoginResponse, privateKey: ByteArray): ByteArray {
        // 密钥协商只走 X25519 + crypto_box_seal 一条路径：
        // 解密失败直接抛错（由 authenticate 捕获后断开连接），不使用任何降级密钥。
        return cryptoManager.decryptSealed(loginResponse.encryptedSessionKey, privateKey)
            ?: throw IllegalStateException("会话密钥解密失败，无法建立安全连接")
    }
}
