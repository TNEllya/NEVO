package com.nevo.voip.feature.connection.data

import com.nevo.voip.core.model.ChannelListUpdate
import com.nevo.voip.core.model.ChatBroadcast
import com.nevo.voip.core.model.ServerMessage
import com.nevo.voip.core.model.UserJoinedChannel
import com.nevo.voip.core.model.UserLeftChannel
import com.nevo.voip.core.model.UserSpeaking
import com.nevo.voip.core.protocol.MessageType
import dagger.Module
import dagger.Provides
import dagger.hilt.InstallIn
import dagger.hilt.components.SingletonComponent
import dagger.multibindings.IntoMap
import kotlinx.coroutines.flow.MutableSharedFlow
import javax.inject.Singleton

@Module
@InstallIn(SingletonComponent::class)
object ConnectionModule {

    // ReconnectStrategy binding
    @Provides
    @Singleton
    fun provideReconnectStrategy(impl: ExponentialBackoffReconnectStrategy): ReconnectStrategy = impl

    // Shared flows provided as singletons for cross-component communication
    @Provides
    @Singleton
    fun provideChannelListUpdatesFlow(): MutableSharedFlow<ChannelListUpdate> =
        MutableSharedFlow(replay = 1, extraBufferCapacity = 16)

    @Provides
    @Singleton
    fun provideUserJoinedChannelFlow(): MutableSharedFlow<UserJoinedChannel> =
        MutableSharedFlow(extraBufferCapacity = 16)

    @Provides
    @Singleton
    fun provideUserLeftChannelFlow(): MutableSharedFlow<UserLeftChannel> =
        MutableSharedFlow(extraBufferCapacity = 16)

    @Provides
    @Singleton
    fun provideUserSpeakingFlow(): MutableSharedFlow<UserSpeaking> =
        MutableSharedFlow(extraBufferCapacity = 16)

    @Provides
    @Singleton
    fun provideChatMessagesFlow(): MutableSharedFlow<ChatBroadcast> =
        MutableSharedFlow(extraBufferCapacity = 64)

    @Provides
    @Singleton
    fun provideServerMessagesFlow(): MutableSharedFlow<ServerMessage> =
        MutableSharedFlow(extraBufferCapacity = 16)

    // MessageHandler bindings via @IntoMap
    @Provides
    @IntoMap
    @MessageTypeKey(MessageType.CHANNEL_LIST_UPDATE)
    fun bindChannelListUpdateHandler(
        handler: ChannelListUpdateHandler
    ): MessageHandler<*> = handler

    @Provides
    @IntoMap
    @MessageTypeKey(MessageType.USER_JOINED_CHANNEL)
    fun bindUserJoinedChannelHandler(
        handler: UserJoinedChannelHandler
    ): MessageHandler<*> = handler

    @Provides
    @IntoMap
    @MessageTypeKey(MessageType.USER_LEFT_CHANNEL)
    fun bindUserLeftChannelHandler(
        handler: UserLeftChannelHandler
    ): MessageHandler<*> = handler

    @Provides
    @IntoMap
    @MessageTypeKey(MessageType.USER_SPEAKING)
    fun bindUserSpeakingHandler(
        handler: UserSpeakingHandler
    ): MessageHandler<*> = handler

    @Provides
    @IntoMap
    @MessageTypeKey(MessageType.CHAT_BROADCAST)
    fun bindChatBroadcastHandler(
        handler: ChatBroadcastHandler
    ): MessageHandler<*> = handler

    @Provides
    @IntoMap
    @MessageTypeKey(MessageType.SERVER_MESSAGE)
    fun bindServerMessageHandler(
        handler: ServerMessageHandler
    ): MessageHandler<*> = handler

    @Provides
    @IntoMap
    @MessageTypeKey(MessageType.KEY_ROTATION_REQUEST)
    fun bindKeyRotationRequestHandler(
        handler: KeyRotationRequestHandler
    ): MessageHandler<*> = handler
}
