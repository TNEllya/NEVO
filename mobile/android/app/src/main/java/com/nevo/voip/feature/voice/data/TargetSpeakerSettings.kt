package com.nevo.voip.feature.voice.data

import android.util.Log
import com.nevo.voip.core.datastore.NevoPreferences
import kotlinx.coroutines.flow.first

/**
 * 「只收录我的声音」（目标说话人提取）在 Android 侧的落地逻辑。
 *
 * 三件事：
 *   1. 开关与 192 维声纹嵌入存在 DataStore（见 [NevoPreferences]）；
 *   2. 开麦之前把嵌入交给 native，由 native 决定是否真的能开（模型未随包时会拒绝）；
 *   3. 只有 native 明确接受嵌入时才让 TseStage 进链路——否则开着只是白加 21ms 延迟。
 */
object TargetSpeakerSettings {
    private const val TAG = "TargetSpeaker"

    /** 与 src/core 的 TseMaskProvider::setEmbedding 以及桌面端 embedModel 一致。 */
    const val EMBEDDING_DIM = 192

    data class Result(val requested: Boolean, val applied: Boolean, val reason: String)

    suspend fun apply(preferences: NevoPreferences, voiceEngine: VoiceEngine): Result {
        val requested = preferences.targetSpeakerEnabled.first()
        if (!requested) {
            voiceEngine.setTargetSpeakerEnabled(false)
            return Result(false, false, "disabled")
        }

        val embedding = preferences.targetSpeakerEmbedding.first()
        if (embedding == null || embedding.size != EMBEDDING_DIM) {
            voiceEngine.setTargetSpeakerEnabled(false)
            Log.w(TAG, "target speaker requested but no $EMBEDDING_DIM-dim embedding stored")
            return Result(true, false, "no-embedding")
        }

        val accepted = runCatching { voiceEngine.setSpeakerEmbedding(embedding) }.getOrDefault(false)
        if (!accepted) {
            voiceEngine.setTargetSpeakerEnabled(false)
            Log.w(TAG, "native rejected the embedding (model not bundled?)")
            return Result(true, false, "embedding-rejected")
        }

        val enabled = runCatching { voiceEngine.setTargetSpeakerEnabled(true) }.getOrDefault(false)
        return Result(true, enabled, if (enabled) "enabled" else "engine-rejected")
    }
}
