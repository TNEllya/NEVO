package com.nevo.voip.feature.connection.data

import com.nevo.voip.core.model.ChatBroadcast
import com.nevo.voip.core.protocol.MessageType
import kotlinx.coroutines.flow.MutableSharedFlow
import javax.inject.Inject

class ChatBroadcastHandler @Inject constructor(
    private val chatMessages: MutableSharedFlow<ChatBroadcast>
) : MessageHandler<ChatBroadcast> {
    override val messageType = MessageType.CHAT_BROADCAST

    override suspend fun handle(message: ChatBroadcast, context: MessageContext) {
        chatMessages.emit(message)
    }
}
