package com.nevo.voip.feature.connection.data

import android.util.Log
import com.nevo.voip.core.model.KeyRotationRequest
import com.nevo.voip.core.model.KeyRotationResponse
import com.nevo.voip.core.protocol.MessageType
import com.nevo.voip.core.protocol.ProtocolSerializer
import javax.inject.Inject

class KeyRotationRequestHandler @Inject constructor() : MessageHandler<KeyRotationRequest> {
    companion object {
        private const val TAG = "KeyRotationHandler"
    }

    override val messageType = MessageType.KEY_ROTATION_REQUEST

    override suspend fun handle(message: KeyRotationRequest, context: MessageContext) {
        try {
            // 解密服务器下发的新会话密钥（失败即中止轮换，继续使用原密钥）
            val newSessionKey = context.cryptoManager.decryptSealed(
                message.encryptedSessionKey,
                context.currentPrivateKey
            ) ?: run {
                Log.w(TAG, "handleKeyRotation: 会话密钥解密失败，中止密钥轮换")
                return
            }

            // 生成本地新密钥对（first=公钥，second=私钥）
            val newKeyPair = context.cryptoManager.generateKeyPair()

            val response = KeyRotationResponse(
                newClientPublicKey = newKeyPair.first,
                keyEpoch = message.keyEpoch
            )
            val serialized = ProtocolSerializer.serializeControlMessage(
                MessageType.KEY_ROTATION_RESPONSE, response
            )
            context.tcpConnectionManager.sendMessage(
                MessageType.KEY_ROTATION_RESPONSE.id,
                serialized
            )

            // 响应发送成功后再回写本地私钥与会话密钥，
            // 避免"服务端已记录新公钥、本地仍持旧私钥"的不一致。
            // 剩余缺口：VoiceEngine（语音通道）持有的会话密钥暂未同步更新，
            // 轮换后需重新加入频道才会使用新会话密钥（见 ChannelViewModel.startVoiceEngine）。
            context.onKeysRotated?.invoke(newKeyPair.second, newSessionKey)
        } catch (e: Exception) {
            Log.e(TAG, "handleKeyRotation: 密钥轮换失败，保持原有密钥", e)
        }
    }
}
