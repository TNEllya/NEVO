package com.nevo.voip.feature.connection.data

import com.nevo.voip.core.model.ServerMessage
import com.nevo.voip.core.protocol.MessageType
import kotlinx.coroutines.flow.MutableSharedFlow
import javax.inject.Inject

class ServerMessageHandler @Inject constructor(
    private val serverMessages: MutableSharedFlow<ServerMessage>
) : MessageHandler<ServerMessage> {
    override val messageType = MessageType.SERVER_MESSAGE

    override suspend fun handle(message: ServerMessage, context: MessageContext) {
        serverMessages.emit(message)
    }
}
