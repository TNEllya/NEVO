package com.nevo.voip.feature.connection.data

import com.nevo.voip.core.crypto.CryptoManager
import com.nevo.voip.core.network.TcpConnectionManager
import kotlinx.coroutines.CoroutineScope

data class MessageContext(
    val tcpConnectionManager: TcpConnectionManager,
    val cryptoManager: CryptoManager,
    val currentPrivateKey: ByteArray,
    val scope: CoroutineScope,
    // 密钥轮换回写回调：由 ConnectionRepository 提供，
    // 用于在轮换完成后替换本地持有的私钥与会话密钥。
    val onKeysRotated: ((newPrivateKey: ByteArray, newSessionKey: ByteArray) -> Unit)? = null
)
