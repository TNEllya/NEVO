package com.nevo.voip.core.datastore

import android.content.Context
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.runBlocking

private val Context.dataStore: DataStore<Preferences> by preferencesDataStore(name = "nevo_preferences")

class NevoPreferences(private val context: Context) {

    companion object {
        val KEY_THEME_MODE = stringPreferencesKey("theme_mode")
        val KEY_LANGUAGE = stringPreferencesKey("language")
        val KEY_PTT_ENABLED = booleanPreferencesKey("ptt_enabled")
        val KEY_VAD_SENSITIVITY = intPreferencesKey("vad_sensitivity")
        val KEY_NOISE_SUPPRESSION_LEVEL = intPreferencesKey("noise_suppression_level")
        // 只收录我的声音（目标说话人）：开关与 192 维声纹嵌入。
        // 嵌入用逗号分隔的定点小数存字符串，避免二进制 blob 的兼容问题。
        val KEY_TARGET_SPEAKER_ENABLED = booleanPreferencesKey("target_speaker_enabled")
        val KEY_TARGET_SPEAKER_EMBEDDING = stringPreferencesKey("target_speaker_embedding")
        val KEY_LAST_CONNECTED_HOST = stringPreferencesKey("last_connected_host")
        val KEY_LAST_CONNECTED_PORT = intPreferencesKey("last_connected_port")
        val KEY_LAST_USERNAME = stringPreferencesKey("last_username")

        const val THEME_LIGHT = "LIGHT"
        const val THEME_DARK = "DARK"
        const val THEME_SYSTEM = "SYSTEM"

        const val LANGUAGE_EN = "en"
        const val LANGUAGE_ZH_CN = "zh_CN"
        const val LANGUAGE_ZH_TW = "zh_TW"
    }

    val themeMode: Flow<String> = context.dataStore.data.map { preferences ->
        preferences[KEY_THEME_MODE] ?: THEME_SYSTEM
    }

    val language: Flow<String> = context.dataStore.data.map { preferences ->
        preferences[KEY_LANGUAGE] ?: LANGUAGE_EN
    }

    val languageSnapshot: String
        get() = runBlocking(Dispatchers.IO) {
            context.dataStore.data.first()[KEY_LANGUAGE] ?: LANGUAGE_EN
        }

    val pttEnabled: Flow<Boolean> = context.dataStore.data.map { preferences ->
        preferences[KEY_PTT_ENABLED] ?: false
    }

    val vadSensitivity: Flow<Int> = context.dataStore.data.map { preferences ->
        preferences[KEY_VAD_SENSITIVITY] ?: 1
    }

    val noiseSuppressionLevel: Flow<Int> = context.dataStore.data.map { preferences ->
        preferences[KEY_NOISE_SUPPRESSION_LEVEL] ?: 1
    }

    val targetSpeakerEnabled: Flow<Boolean> = context.dataStore.data.map { preferences ->
        preferences[KEY_TARGET_SPEAKER_ENABLED] ?: false
    }

    /** 192 维声纹嵌入；没录过就是 null。存的是逗号分隔的小数。 */
    val targetSpeakerEmbedding: Flow<FloatArray?> = context.dataStore.data.map { preferences ->
        val raw = preferences[KEY_TARGET_SPEAKER_EMBEDDING]
        if (raw.isNullOrBlank()) {
            null
        } else {
            val values = raw.split(',').mapNotNull { it.trim().toFloatOrNull() }
            if (values.isEmpty()) null else values.toFloatArray()
        }
    }

    val lastConnectedHost: Flow<String> = context.dataStore.data.map { preferences ->
        preferences[KEY_LAST_CONNECTED_HOST] ?: ""
    }

    val lastConnectedPort: Flow<Int> = context.dataStore.data.map { preferences ->
        preferences[KEY_LAST_CONNECTED_PORT] ?: 0
    }

    val lastUsername: Flow<String> = context.dataStore.data.map { preferences ->
        preferences[KEY_LAST_USERNAME] ?: ""
    }

    suspend fun setThemeMode(mode: String) {
        context.dataStore.edit { preferences ->
            preferences[KEY_THEME_MODE] = mode
        }
    }

    suspend fun setLanguage(lang: String) {
        context.dataStore.edit { preferences ->
            preferences[KEY_LANGUAGE] = lang
        }
    }

    suspend fun setPttEnabled(enabled: Boolean) {
        context.dataStore.edit { preferences ->
            preferences[KEY_PTT_ENABLED] = enabled
        }
    }

    suspend fun setVadSensitivity(level: Int) {
        context.dataStore.edit { preferences ->
            preferences[KEY_VAD_SENSITIVITY] = level.coerceIn(0, 3)
        }
    }

    suspend fun setNoiseSuppressionLevel(level: Int) {
        context.dataStore.edit { preferences ->
            preferences[KEY_NOISE_SUPPRESSION_LEVEL] = level.coerceIn(0, 3)
        }
    }

    suspend fun setTargetSpeakerEnabled(enabled: Boolean) {
        context.dataStore.edit { preferences ->
            preferences[KEY_TARGET_SPEAKER_ENABLED] = enabled
        }
    }

    /** 传 null 或空数组表示清除声纹。 */
    suspend fun setTargetSpeakerEmbedding(embedding: FloatArray?) {
        context.dataStore.edit { preferences ->
            if (embedding == null || embedding.isEmpty()) {
                preferences.remove(KEY_TARGET_SPEAKER_EMBEDDING)
            } else {
                // 定点小数 + Locale.US：某些地区把小数点写成逗号，会和分隔符打架。
                preferences[KEY_TARGET_SPEAKER_EMBEDDING] = embedding.joinToString(",") { value ->
                    String.format(java.util.Locale.US, "%.6f", value)
                }
            }
        }
    }

    suspend fun setLastConnectedHost(host: String) {
        context.dataStore.edit { preferences ->
            preferences[KEY_LAST_CONNECTED_HOST] = host
        }
    }

    suspend fun setLastConnectedPort(port: Int) {
        context.dataStore.edit { preferences ->
            preferences[KEY_LAST_CONNECTED_PORT] = port
        }
    }

    suspend fun setLastUsername(username: String) {
        context.dataStore.edit { preferences ->
            preferences[KEY_LAST_USERNAME] = username
        }
    }
}