package com.nevo.voip.feature.connection.data

import javax.inject.Inject
import javax.inject.Singleton
import kotlin.random.Random

interface ReconnectStrategy {
    fun shouldReconnect(attempt: Int): Boolean
    fun getDelay(attempt: Int): Long
    fun getMaxAttempts(): Int
}

@Singleton
class ExponentialBackoffReconnectStrategy @Inject constructor() : ReconnectStrategy {
    companion object {
        private const val MAX_ATTEMPTS = 5
        private const val BASE_DELAY_MS = 2000L
        private const val MAX_DELAY_MS = 60_000L
        // ±20% 随机抖动，避免多客户端同时重连造成服务器拥塞
        private const val JITTER_RATIO = 0.2
    }

    override fun shouldReconnect(attempt: Int): Boolean = attempt < MAX_ATTEMPTS

    override fun getDelay(attempt: Int): Long {
        // 真指数退避：delay = min(base * 2^attempt, maxDelay)，外加 ±20% 随机抖动
        val exponential = BASE_DELAY_MS * (1L shl attempt.coerceIn(0, 40))
        val capped = exponential.coerceAtMost(MAX_DELAY_MS)
        val jitterMax = (capped * JITTER_RATIO).toLong()
        val jitter = (Random.nextDouble() * 2 * jitterMax).toLong() - jitterMax
        return (capped + jitter).coerceAtLeast(0L)
    }

    override fun getMaxAttempts(): Int = MAX_ATTEMPTS
}
