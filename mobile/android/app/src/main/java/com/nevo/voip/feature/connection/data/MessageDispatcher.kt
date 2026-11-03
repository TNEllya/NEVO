package com.nevo.voip.feature.connection.data

import android.util.Log
import com.nevo.voip.core.protocol.MessageType
import com.nevo.voip.core.protocol.ProtocolSerializer
import javax.inject.Inject
import javax.inject.Singleton

@Singleton
class MessageDispatcher @Inject constructor(
    private val handlers: Map<MessageType, @JvmSuppressWildcards MessageHandler<*>>
) {
    companion object {
        private const val TAG = "MsgDispatcher"
    }

    suspend fun dispatch(messageTypeId: Int, payload: ByteArray, context: MessageContext) {
        try {
            val (decodedType, deserialized) = ProtocolSerializer.deserializeControlMessage(payload)
            Log.d(TAG, "dispatch: msgTypeId=$messageTypeId, decodedType=$decodedType, obj=${deserialized?.javaClass?.simpleName}")

            if (deserialized == null) {
                Log.w(TAG, "dispatch: deserialized message is null")
                return
            }

            val msgType = MessageType.fromId(messageTypeId)
            if (msgType == null) {
                Log.w(TAG, "dispatch: unknown message type id=$messageTypeId")
                return
            }

            val handler = handlers[msgType]
            if (handler != null) {
                @Suppress("UNCHECKED_CAST")
                (handler as MessageHandler<Any>).handle(deserialized, context)
            } else {
                Log.d(TAG, "dispatch: no handler for msgType=$msgType")
            }
        } catch (e: Exception) {
            Log.e(TAG, "dispatchMessage error: msgTypeId=$messageTypeId", e)
        }
    }
}
