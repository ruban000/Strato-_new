/*
 * SPDX-License-Identifier: MPL-2.0
 * Copyright © 2023 Strato Team and Contributors (https://github.com/strato-emu/)
 */

package org.stratoemu.strato.model

import androidx.lifecycle.LiveData
import androidx.lifecycle.MutableLiveData
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import android.util.Log

class TaskViewModel : ViewModel() {
    private val _result = MutableLiveData<Any>()
    val result : LiveData<Any> = _result

    private val _isComplete = MutableLiveData<Boolean>()
    val isComplete : LiveData<Boolean> = _isComplete

    private val _isRunning = MutableLiveData<Boolean>()
    val isRunning : LiveData<Boolean> = _isRunning

    lateinit var task : () -> Any

    init {
        clear()
    }

    fun clear() {
        _result.value = Any()
        _isComplete.value = false
        _isRunning.value = false
    }

    fun runTask() {
        if (_isRunning.value == true) {
            return
        }
        _isRunning.value = true

        viewModelScope.launch(Dispatchers.IO) {
            try {
                _result.postValue(task())
            } catch (e : Exception) {
                Log.e("StratoTask", "Background task failed", e)
                _result.postValue(e)
            } finally {
                // Always release the progress dialog, including when import or extraction fails.
                _isComplete.postValue(true)
            }
        }
    }
}
