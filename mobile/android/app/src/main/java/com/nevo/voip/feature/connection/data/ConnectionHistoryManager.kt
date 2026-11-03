package com.nevo.voip.feature.connection.data

import android.content.Context
import android.util.Log
import com.nevo.voip.core.datastore.NevoPreferences
import com.nevo.voip.core.database.dao.ServerHistoryDao
import com.nevo.voip.core.database.entity.ServerHistoryEntity
import dagger.hilt.android.qualifiers.ApplicationContext
import kotlinx.coroutines.flow.firstOrNull
import javax.inject.Inject
import javax.inject.Singleton

data class ConnectionCredentials(
    val host: String,
    val port: Int,
    val username: String
)

@Singleton
class ConnectionHistoryManager @Inject constructor(
    private val serverHistoryDao: ServerHistoryDao,
    @ApplicationContext private val context: Context
) {
    companion object {
        private const val TAG = "ConnHistoryMgr"
    }

    private val preferences = NevoPreferences(context)

    suspend fun saveConnectionHistory(
        host: String,
        port: Int,
        username: String,
        serverName: String
    ) {
        try {
            val historyEntity = ServerHistoryEntity(
                host = host,
                port = port,
                username = username,
                lastConnectedAt = System.currentTimeMillis(),
                serverName = serverName
            )
            serverHistoryDao.insertOrUpdate(historyEntity)
            Log.d(TAG, "Connection history saved: $host:$port")
        } catch (e: Exception) {
            Log.e(TAG, "Failed to save connection history", e)
        }
    }

    suspend fun getLastConnection(): ConnectionCredentials? {
        return try {
            val host = preferences.lastConnectedHost.firstOrNull()
            val port = preferences.lastConnectedPort.firstOrNull()
            val username = preferences.lastUsername.firstOrNull()

            if (host != null && port != null && username != null && host.isNotBlank()) {
                ConnectionCredentials(host, port, username)
            } else {
                null
            }
        } catch (e: Exception) {
            Log.e(TAG, "Failed to get last connection", e)
            null
        }
    }
}
