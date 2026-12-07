package com.smartwatercoaster.app.transfer

import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.UploadProgress
import com.smartwatercoaster.app.core.model.UploadTaskRequest
import kotlinx.coroutines.flow.StateFlow

interface UploadManager {
    val uploadProgress: StateFlow<UploadProgress>

    suspend fun startUpload(request: UploadTaskRequest): AppResult<Unit>
    suspend fun cancelUpload()
    fun resetState()
}
