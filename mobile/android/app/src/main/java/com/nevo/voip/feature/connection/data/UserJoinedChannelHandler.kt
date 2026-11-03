package com.nevo.voip.feature.connection.data

import com.nevo.voip.core.model.UserJoinedChannel
import com.nevo.voip.core.protocol.MessageType
import kotlinx.coroutines.flow.MutableSharedFlow
import javax.inject.Inject

class UserJoinedChannelHandler @Inject constructor(
    private val userJoinedChannel: MutableSharedFlow<UserJoinedChannel>
) : MessageHandler<UserJoinedChannel> {
    override val messageType = MessageType.USER_JOINED_CHANNEL

    override suspend fun handle(message: UserJoinedChannel, context: MessageContext) {
        userJoinedChannel.emit(message)
    }
}
