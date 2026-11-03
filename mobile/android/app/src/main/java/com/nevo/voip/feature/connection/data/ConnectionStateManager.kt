package com.nevo.voip.feature.connection.data

import android.util.Log
import com.nevo.voip.core.network.ConnectionState
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import javax.inject.Inject
import javax.inject.Singleton

@Singleton
class ConnectionStateManager @Inject constructor() {
    companion object {
        private const val TAG = "ConnStateMgr"
    }

    private val _connectionState = MutableStateFlow<ConnectionState>(ConnectionState.Disconnected)
    val connectionState: StateFlow<ConnectionState> = _connectionState.asStateFlow()

    fun updateState(newState: ConnectionState, reason: String = "") {
        val oldState = _connectionState.value
        if (oldState == newState) return
        Log.d(TAG, "State: $oldState -> $newState${if (reason.isNotBlank()) ", reason: $reason" else ""}")
        _connectionState.value = newState
    }

    fun getCurrentState(): ConnectionState = _connectionState.value

    fun isConnected(): Boolean = _connectionState.value is ConnectionState.Connected

    fun isError(): Boolean = _connectionState.value is ConnectionState.Error

    fun reset() {
        _connectionState.value = ConnectionState.Disconnected
    }
}
