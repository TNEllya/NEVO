package com.nevo.voip.feature.connection.data

import com.nevo.voip.core.protocol.MessageType

interface MessageHandler<T : Any> {
    val messageType: MessageType
    suspend fun handle(message: T, context: MessageContext)
}
