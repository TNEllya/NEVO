package com.nevo.voip.feature.connection.data

import com.nevo.voip.core.model.UserSpeaking
import com.nevo.voip.core.protocol.MessageType
import kotlinx.coroutines.flow.MutableSharedFlow
import javax.inject.Inject

class UserSpeakingHandler @Inject constructor(
    private val userSpeaking: MutableSharedFlow<UserSpeaking>
) : MessageHandler<UserSpeaking> {
    override val messageType = MessageType.USER_SPEAKING

    override suspend fun handle(message: UserSpeaking, context: MessageContext) {
        userSpeaking.emit(message)
    }
}
