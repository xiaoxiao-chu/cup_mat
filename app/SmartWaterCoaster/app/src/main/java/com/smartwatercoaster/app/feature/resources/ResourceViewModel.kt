package com.smartwatercoaster.app.feature.resources

import com.smartwatercoaster.app.media.ResourcePackageCodec
import android.graphics.Bitmap
import android.net.Uri
import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.viewModelScope
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.di.AppContainer
import com.smartwatercoaster.app.core.model.AudioSlotInfo
import com.smartwatercoaster.app.core.model.AudioSpec
import com.smartwatercoaster.app.core.model.ConnectionState
import com.smartwatercoaster.app.core.model.ImageSlotInfo
import com.smartwatercoaster.app.core.model.ImageSlotType
import com.smartwatercoaster.app.core.model.ImageSpec
import com.smartwatercoaster.app.core.model.ResourceType
import com.smartwatercoaster.app.core.model.UploadProgress
import com.smartwatercoaster.app.core.model.UploadState
import com.smartwatercoaster.app.core.model.UploadTaskRequest
import com.smartwatercoaster.app.data.ble.BleManager
import com.smartwatercoaster.app.media.audio.AudioMetadata
import com.smartwatercoaster.app.media.audio.AudioPlaybackState
import com.smartwatercoaster.app.media.audio.AudioPlayer
import com.smartwatercoaster.app.media.audio.AudioProcessor
import com.smartwatercoaster.app.media.audio.ProcessedAudio
import com.smartwatercoaster.app.media.audio.TrimRange
import com.smartwatercoaster.app.media.image.CropRect
import com.smartwatercoaster.app.media.image.ImageProcessor
import com.smartwatercoaster.app.media.image.ProcessedImage
import com.smartwatercoaster.app.transfer.UploadManager
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

enum class ResourceTab {
    IMAGE,
    AUDIO
}

data class ImageEditDraft(
    val slotType: ImageSlotType,
    val sourceUri: Uri,
    val previewBitmap: Bitmap? = null,
    val cropRect: CropRect = CropRect(),
    val processedImage: ProcessedImage? = null,
    val isProcessing: Boolean = false,
    val errorMessage: String? = null
)

data class AudioEditDraft(
    val slotInfo: AudioSlotInfo,
    val sourceUri: Uri,
    val metadata: AudioMetadata? = null,
    val trimRange: TrimRange = TrimRange(0L, 0L),
    val processedAudio: ProcessedAudio? = null,
    val isProcessing: Boolean = false,
    val errorMessage: String? = null
)

data class ResourceUiState(
    val isConnected: Boolean = false,
    val selectedTab: ResourceTab = ResourceTab.IMAGE,
    val isLoadingSlots: Boolean = false,
    val imageSlots: List<ImageSlotInfo> = emptyList(),
    val audioSlots: List<AudioSlotInfo> = emptyList(),
    val imageSpec: ImageSpec = ImageSpec(),
    val audioSpec: AudioSpec = AudioSpec(),
    val storageFreeBytes: Long = 0L,
    val storageTotalBytes: Long = 0L,
    val uploadProgress: UploadProgress = UploadProgress(),
    val imageEditDraft: ImageEditDraft? = null,
    val audioEditDraft: AudioEditDraft? = null,
    val audioPlaybackState: AudioPlaybackState = AudioPlaybackState(),
    val errorMessage: String? = null,
    val successMessage: String? = null
)

class ResourceViewModel(
    private val bleManager: BleManager,
    private val imageProcessor: ImageProcessor,
    private val audioProcessor: AudioProcessor,
    private val audioPlayer: AudioPlayer,
    private val uploadManager: UploadManager
) : ViewModel() {

    private val _uiState = MutableStateFlow(ResourceUiState())
    val uiState: StateFlow<ResourceUiState> = _uiState.asStateFlow()

    private var lastLoadedDeviceId: String? = null
    private var previousUploadState: UploadState = UploadState.IDLE

    init {
        observeBleState()
        observeUploadProgress()
        observeAudioPlayback()
    }

    private fun observeBleState() {
        viewModelScope.launch {
            bleManager.connectionState.collect { state ->
                when (state) {
                    is ConnectionState.Connected -> {
                        val info = state.deviceInfo
                        val shouldLoad = lastLoadedDeviceId != state.device.id || !_uiState.value.isConnected
                        lastLoadedDeviceId = state.device.id
                        _uiState.update { current ->
                            current.copy(
                                isConnected = true,
                                imageSpec = info.imageSpec,
                                audioSpec = info.audioSpec,
                                storageFreeBytes = info.storageFreeBytes,
                                storageTotalBytes = info.storageTotalBytes
                            )
                        }
                        if (shouldLoad) {
                            refreshSlots()
                        }
                    }

                    else -> {
                        lastLoadedDeviceId = null
                        _uiState.update { current ->
                            current.copy(
                                isConnected = false,
                                isLoadingSlots = false
                            )
                        }
                    }
                }
            }
        }

        viewModelScope.launch {
            bleManager.currentDeviceInfo.collect { info ->
                if (info != null) {
                    _uiState.update { current ->
                        current.copy(
                            imageSpec = info.imageSpec,
                            audioSpec = info.audioSpec,
                            storageFreeBytes = info.storageFreeBytes,
                            storageTotalBytes = info.storageTotalBytes
                        )
                    }
                }
            }
        }
    }

    private fun observeUploadProgress() {
        viewModelScope.launch {
            uploadManager.uploadProgress.collect { progress ->
                val justSucceeded = progress.state == UploadState.SUCCESS &&
                    previousUploadState != UploadState.SUCCESS
                previousUploadState = progress.state

                _uiState.update { current ->
                    current.copy(
                        uploadProgress = progress,
                        successMessage = if (justSucceeded) {
                            "${progress.displayName} 上传并校验成功"
                        } else {
                            current.successMessage
                        }
                    )
                }

                if (justSucceeded) {
                    refreshSlots()
                    bleManager.refreshDeviceInfo()
                }
            }
        }
    }

    private fun observeAudioPlayback() {
        viewModelScope.launch {
            audioPlayer.playbackState.collect { playback ->
                _uiState.update { it.copy(audioPlaybackState = playback) }
            }
        }
    }

    fun importResource(bytes: ByteArray) {
        if (!_uiState.value.isConnected || _uiState.value.uploadProgress.isActive) return
        viewModelScope.launch {
            try {
                val metadata = ResourcePackageCodec.inspect(bytes)
                val request = UploadTaskRequest(resourceType = ResourceType.RESOURCE, slotIndex = metadata.slotId,
                    payloadBytes = bytes, crc32 = ResourcePackageCodec.crc32(bytes), displayName = metadata.title)
                when (val result = uploadManager.startUpload(request)) {
                    is AppResult.Success -> Unit
                    is AppResult.Error -> _uiState.update { it.copy(errorMessage = result.error.message) }
                }
            } catch (e: IllegalArgumentException) {
                _uiState.update { it.copy(errorMessage = e.message ?: "资源文件无效") }
            } catch (e: IllegalStateException) {
                _uiState.update { it.copy(errorMessage = e.message ?: "资源文件无效") }
            }
        }
    }

    fun showImportError(message: String) { _uiState.update { it.copy(errorMessage = message) } }

    fun selectTab(tab: ResourceTab) {
        _uiState.update { it.copy(selectedTab = tab) }
    }

    fun refreshSlots() {
        if (bleManager.connectionState.value !is ConnectionState.Connected) return
        viewModelScope.launch {
            _uiState.update { it.copy(isLoadingSlots = true, errorMessage = null) }
            val imageResult = bleManager.queryImageSlots()
            val audioResult = bleManager.queryAudioSlots()

            var firstError: String? = null
            val images = when (imageResult) {
                is AppResult.Success -> imageResult.data
                is AppResult.Error -> {
                    firstError = imageResult.error.message
                    _uiState.value.imageSlots
                }
            }
            val audios = when (audioResult) {
                is AppResult.Success -> audioResult.data
                is AppResult.Error -> {
                    if (firstError == null) firstError = audioResult.error.message
                    _uiState.value.audioSlots
                }
            }

            _uiState.update { current ->
                current.copy(
                    isLoadingSlots = false,
                    imageSlots = images,
                    audioSlots = audios,
                    errorMessage = firstError
                )
            }
        }
    }

    fun startImageEdit(slotType: ImageSlotType, uri: Uri) {
        _uiState.update {
            it.copy(
                imageEditDraft = ImageEditDraft(
                    slotType = slotType,
                    sourceUri = uri,
                    isProcessing = true
                ),
                errorMessage = null
            )
        }
        viewModelScope.launch {
            when (val result = imageProcessor.loadPreview(uri)) {
                is AppResult.Success -> {
                    _uiState.update { current ->
                        val draft = current.imageEditDraft ?: return@update current
                        if (draft.sourceUri != uri) return@update current
                        current.copy(
                            imageEditDraft = draft.copy(
                                previewBitmap = result.data,
                                isProcessing = false,
                                errorMessage = null
                            )
                        )
                    }
                }
                is AppResult.Error -> {
                    _uiState.update { current ->
                        val draft = current.imageEditDraft ?: return@update current
                        if (draft.sourceUri != uri) return@update current
                        current.copy(
                            imageEditDraft = draft.copy(
                                isProcessing = false,
                                errorMessage = result.error.message
                            )
                        )
                    }
                }
            }
        }
    }

    fun updateCropRect(cropRect: CropRect) {
        val left = cropRect.left.coerceIn(0f, 0.99f)
        val top = cropRect.top.coerceIn(0f, 0.99f)
        val right = cropRect.right.coerceIn(left + 0.01f, 1f)
        val bottom = cropRect.bottom.coerceIn(top + 0.01f, 1f)
        val normalized = CropRect(left = left, top = top, right = right, bottom = bottom)

        _uiState.update { current ->
            val draft = current.imageEditDraft ?: return@update current
            current.copy(
                imageEditDraft = draft.copy(
                    cropRect = normalized,
                    processedImage = null,
                    errorMessage = null
                )
            )
        }
    }

    fun processAndUploadImage() {
        val currentState = _uiState.value
        val draft = currentState.imageEditDraft ?: return
        if (!currentState.isConnected) {
            _uiState.update {
                it.copy(imageEditDraft = draft.copy(errorMessage = "设备未连接，无法上传图片"))
            }
            return
        }
        if (currentState.uploadProgress.isActive) {
            _uiState.update {
                it.copy(imageEditDraft = draft.copy(errorMessage = "当前已有资源正在传输中，请稍候"))
            }
            return
        }

        viewModelScope.launch {
            _uiState.update { state ->
                state.copy(
                    imageEditDraft = state.imageEditDraft?.copy(
                        isProcessing = true,
                        errorMessage = null
                    )
                )
            }

            val spec = ResourcePackageCodec.imageSpec(draft.slotType.slotIndex)
            val processed = when (val processResult = imageProcessor.processImage(draft.sourceUri, draft.cropRect, spec)) {
                is AppResult.Success -> processResult.data
                is AppResult.Error -> {
                    _uiState.update { state ->
                        state.copy(
                            imageEditDraft = state.imageEditDraft?.copy(
                                isProcessing = false,
                                errorMessage = processResult.error.message
                            )
                        )
                    }
                    return@launch
                }
            }

            val freeBytes = _uiState.value.storageFreeBytes
            when (val validation = imageProcessor.validateImage(processed, spec.copy(maxBytes = spec.maxBytes - ResourcePackageCodec.HEADER_SIZE), (freeBytes - ResourcePackageCodec.HEADER_SIZE - 4096).coerceAtLeast(0))) {
                is AppResult.Success -> Unit
                is AppResult.Error -> {
                    _uiState.update { state ->
                        state.copy(
                            imageEditDraft = state.imageEditDraft?.copy(
                                isProcessing = false,
                                processedImage = processed,
                                errorMessage = validation.error.message
                            )
                        )
                    }
                    return@launch
                }
            }

            _uiState.update { state ->
                state.copy(imageEditDraft = null, errorMessage = null, successMessage = null)
            }

            val packaged = ResourcePackageCodec.image(draft.slotType.slotIndex, processed.encodedBytes)
            val request = UploadTaskRequest(
                resourceType = ResourceType.IMAGE,
                slotIndex = draft.slotType.slotIndex,
                payloadBytes = packaged,
                crc32 = ResourcePackageCodec.crc32(packaged),
                displayName = draft.slotType.displayName
            )

            when (val uploadResult = uploadManager.startUpload(request)) {
                is AppResult.Success -> Unit
                is AppResult.Error -> {
                    _uiState.update { it.copy(errorMessage = uploadResult.error.message) }
                }
            }
        }
    }

    fun dismissImageEdit() {
        _uiState.update { it.copy(imageEditDraft = null) }
    }

    fun startAudioEdit(slotInfo: AudioSlotInfo, uri: Uri) {
        audioPlayer.stop()
        _uiState.update {
            it.copy(
                audioEditDraft = AudioEditDraft(
                    slotInfo = slotInfo,
                    sourceUri = uri,
                    isProcessing = true
                ),
                errorMessage = null
            )
        }

        viewModelScope.launch {
            when (val metadataResult = audioProcessor.extractMetadata(uri)) {
                is AppResult.Success -> {
                    val metadata = metadataResult.data
                    val maxDuration = ResourcePackageCodec.audioSpec(slotInfo.slotIndex).maxDurationMs
                    val initialEnd = if (metadata.durationMs > 0L) {
                        minOf(metadata.durationMs, maxDuration)
                    } else {
                        maxDuration
                    }
                    val loadResult = audioPlayer.load(uri)
                    val loadWarning = (loadResult as? AppResult.Error)?.error?.message

                    _uiState.update { current ->
                        val draft = current.audioEditDraft ?: return@update current
                        if (draft.sourceUri != uri) return@update current
                        current.copy(
                            audioEditDraft = draft.copy(
                                metadata = metadata,
                                trimRange = TrimRange(startMs = 0L, endMs = initialEnd),
                                isProcessing = false,
                                errorMessage = loadWarning
                            )
                        )
                    }
                }
                is AppResult.Error -> {
                    _uiState.update { current ->
                        val draft = current.audioEditDraft ?: return@update current
                        if (draft.sourceUri != uri) return@update current
                        current.copy(
                            audioEditDraft = draft.copy(
                                isProcessing = false,
                                errorMessage = metadataResult.error.message
                            )
                        )
                    }
                }
            }
        }
    }

    fun updateTrimRange(trimRange: TrimRange) {
        _uiState.update { current ->
            val draft = current.audioEditDraft ?: return@update current
            val totalDuration = draft.metadata?.durationMs ?: trimRange.endMs
            val start = trimRange.startMs.coerceIn(0L, totalDuration.coerceAtLeast(0L))
            val end = trimRange.endMs.coerceIn(start, totalDuration.coerceAtLeast(start))
            current.copy(
                audioEditDraft = draft.copy(
                    trimRange = TrimRange(startMs = start, endMs = end),
                    processedAudio = null,
                    errorMessage = null
                )
            )
        }
    }

    fun toggleAudioPreview() {
        if (_uiState.value.audioPlaybackState.isPlaying) {
            audioPlayer.pause()
        } else {
            val range = _uiState.value.audioEditDraft?.trimRange
            audioPlayer.play(
                startMs = range?.startMs,
                endMs = range?.endMs?.takeIf { it > (range.startMs) }
            )
        }
    }

    fun seekAudio(ms: Long) {
        audioPlayer.seekTo(ms.coerceAtLeast(0L))
    }

    fun processAndUploadAudio() {
        val currentState = _uiState.value
        val draft = currentState.audioEditDraft ?: return
        if (!currentState.isConnected) {
            _uiState.update {
                it.copy(audioEditDraft = draft.copy(errorMessage = "设备未连接，无法上传音频"))
            }
            return
        }
        if (currentState.uploadProgress.isActive) {
            _uiState.update {
                it.copy(audioEditDraft = draft.copy(errorMessage = "当前已有资源正在传输中，请稍候"))
            }
            return
        }

        audioPlayer.stop()

        viewModelScope.launch {
            _uiState.update { state ->
                state.copy(
                    audioEditDraft = state.audioEditDraft?.copy(
                        isProcessing = true,
                        errorMessage = null
                    )
                )
            }

            val spec = ResourcePackageCodec.audioSpec(draft.slotInfo.slotIndex)
            val processed = when (val processResult = audioProcessor.processAudio(draft.sourceUri, draft.trimRange, spec)) {
                is AppResult.Success -> processResult.data
                is AppResult.Error -> {
                    _uiState.update { state ->
                        state.copy(
                            audioEditDraft = state.audioEditDraft?.copy(
                                isProcessing = false,
                                errorMessage = processResult.error.message
                            )
                        )
                    }
                    return@launch
                }
            }

            val freeBytes = _uiState.value.storageFreeBytes
            when (val validation = audioProcessor.validateAudio(processed, spec.copy(maxBytes = spec.maxBytes - ResourcePackageCodec.HEADER_SIZE), (freeBytes - ResourcePackageCodec.HEADER_SIZE - 4096).coerceAtLeast(0))) {
                is AppResult.Success -> Unit
                is AppResult.Error -> {
                    _uiState.update { state ->
                        state.copy(
                            audioEditDraft = state.audioEditDraft?.copy(
                                isProcessing = false,
                                processedAudio = processed,
                                errorMessage = validation.error.message
                            )
                        )
                    }
                    return@launch
                }
            }

            _uiState.update { state ->
                state.copy(audioEditDraft = null, errorMessage = null, successMessage = null)
            }

            val packaged = ResourcePackageCodec.audio(draft.slotInfo.slotIndex, processed.encodedBytes)
            val request = UploadTaskRequest(
                resourceType = ResourceType.AUDIO,
                slotIndex = draft.slotInfo.slotIndex,
                payloadBytes = packaged,
                crc32 = ResourcePackageCodec.crc32(packaged),
                displayName = draft.slotInfo.displayName,
                durationMs = processed.durationMs
            )

            when (val uploadResult = uploadManager.startUpload(request)) {
                is AppResult.Success -> Unit
                is AppResult.Error -> {
                    _uiState.update { it.copy(errorMessage = uploadResult.error.message) }
                }
            }
        }
    }

    fun dismissAudioEdit() {
        audioPlayer.stop()
        _uiState.update { it.copy(audioEditDraft = null) }
    }

    fun cancelUpload() {
        viewModelScope.launch {
            uploadManager.cancelUpload()
        }
    }

    fun dismissUploadResult() {
        uploadManager.resetState()
    }

    fun clearMessages() {
        _uiState.update { it.copy(errorMessage = null, successMessage = null) }
    }

    override fun onCleared() {
        audioPlayer.stop()
        super.onCleared()
    }

    companion object {
        fun factory(container: AppContainer): ViewModelProvider.Factory =
            factory(
                bleManager = container.bleManager,
                imageProcessor = container.imageProcessor,
                audioProcessor = container.audioProcessor,
                audioPlayer = container.audioPlayer,
                uploadManager = container.uploadManager
            )

        fun factory(
            bleManager: BleManager,
            imageProcessor: ImageProcessor,
            audioProcessor: AudioProcessor,
            audioPlayer: AudioPlayer,
            uploadManager: UploadManager
        ): ViewModelProvider.Factory = object : ViewModelProvider.Factory {
            @Suppress("UNCHECKED_CAST")
            override fun <T : ViewModel> create(modelClass: Class<T>): T {
                if (modelClass.isAssignableFrom(ResourceViewModel::class.java)) {
                    return ResourceViewModel(
                        bleManager = bleManager,
                        imageProcessor = imageProcessor,
                        audioProcessor = audioProcessor,
                        audioPlayer = audioPlayer,
                        uploadManager = uploadManager
                    ) as T
                }
                throw IllegalArgumentException("Unknown ViewModel class: ${modelClass.name}")
            }
        }
    }
}
