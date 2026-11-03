package com.nevo.voip.feature.connection.data

import android.util.Log
import com.nevo.voip.core.model.ChannelListUpdate
import com.nevo.voip.core.protocol.MessageType
import kotlinx.coroutines.flow.MutableSharedFlow
import javax.inject.Inject

class ChannelListUpdateHandler @Inject constructor(
    private val channelListUpdates: MutableSharedFlow<ChannelListUpdate>
) : MessageHandler<ChannelListUpdate> {
    companion object {
        private const val TAG = "ChannelListHandler"
    }

    override val messageType = MessageType.CHANNEL_LIST_UPDATE

    override suspend fun handle(message: ChannelListUpdate, context: MessageContext) {
        Log.d(TAG, "handleChannelListUpdate: ${message.channels.size} channels, emitting...")
        channelListUpdates.emit(message)
    }
}
