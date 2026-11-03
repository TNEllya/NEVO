package com.nevo.voip.feature.connection.data

import com.nevo.voip.core.model.UserLeftChannel
import com.nevo.voip.core.protocol.MessageType
import kotlinx.coroutines.flow.MutableSharedFlow
import javax.inject.Inject

class UserLeftChannelHandler @Inject constructor(
    private val userLeftChannel: MutableSharedFlow<UserLeftChannel>
) : MessageHandler<UserLeftChannel> {
    override val messageType = MessageType.USER_LEFT_CHANNEL

    override suspend fun handle(message: UserLeftChannel, context: MessageContext) {
        userLeftChannel.emit(message)
    }
}
