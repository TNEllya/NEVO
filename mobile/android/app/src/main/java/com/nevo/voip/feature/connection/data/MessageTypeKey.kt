package com.nevo.voip.feature.connection.data

import com.nevo.voip.core.protocol.MessageType
import dagger.MapKey

@MapKey
annotation class MessageTypeKey(val value: MessageType)
