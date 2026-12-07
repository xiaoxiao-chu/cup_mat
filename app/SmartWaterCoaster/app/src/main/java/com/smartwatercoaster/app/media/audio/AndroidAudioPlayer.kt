package com.smartwatercoaster.app.media.audio

import android.content.Context
import android.media.MediaPlayer
import android.net.Uri
import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext

class AndroidAudioPlayer(
    private val context: Context
) : AudioPlayer {

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val _playbackState = MutableStateFlow(AudioPlaybackState())
    override val playbackState: StateFlow<AudioPlaybackState> = _playbackState.asStateFlow()

    private val loadMutex = Mutex()
    private val lock = Any()
    private var mediaPlayer: MediaPlayer? = null
    private var progressJob: Job? = null
    @Volatile
    private var trimEndMs: Long? = null
    @Volatile
    private var isReleased: Boolean = false

    override suspend fun load(uri: Uri): AppResult<Unit> = loadMutex.withLock {
        if (isReleased) {
            return@withLock AppResult.Error(AppError.Cancelled("播放器已释放"))
        }
        stopProgressPolling()
        releasePlayerInternal()

        try {
            val preparedPlayer = withContext(Dispatchers.IO) {
                MediaPlayer().apply {
                    setDataSource(context, uri)
                    prepare()
                }
            }
            val durationMs = runCatching { preparedPlayer.duration.toLong().coerceAtLeast(0L) }
                .getOrDefault(0L)

            preparedPlayer.setOnCompletionListener {
                stopProgressPolling()
                val endPos = trimEndMs ?: durationMs
                _playbackState.update {
                    it.copy(
                        isPlaying = false,
                        positionMs = endPos.coerceIn(0L, durationMs)
                    )
                }
            }
            preparedPlayer.setOnErrorListener { _, what, extra ->
                stopProgressPolling()
                _playbackState.update {
                    it.copy(
                        isPlaying = false,
                        errorMessage = "音频播放失败 (what=$what, extra=$extra)"
                    )
                }
                true
            }

            var stalePlayer: MediaPlayer? = null
            val cancelledDuringLoad = synchronized(lock) {
                if (isReleased) {
                    stalePlayer = preparedPlayer
                    true
                } else {
                    stalePlayer = mediaPlayer
                    mediaPlayer = preparedPlayer
                    trimEndMs = null
                    false
                }
            }
            stalePlayer?.let { safeReleaseMediaPlayer(it) }
            if (cancelledDuringLoad) {
                return@withLock AppResult.Error(AppError.Cancelled("播放器已释放"))
            }

            _playbackState.value = AudioPlaybackState(
                isLoaded = true,
                isPlaying = false,
                positionMs = 0L,
                durationMs = durationMs,
                errorMessage = null
            )
            AppResult.Success(Unit)
        } catch (t: Throwable) {
            releasePlayerInternal()
            _playbackState.value = AudioPlaybackState(
                isLoaded = false,
                isPlaying = false,
                positionMs = 0L,
                durationMs = 0L,
                errorMessage = "加载音频失败: ${t.message ?: "未知错误"}"
            )
            AppResult.Error(AppError.MediaProcessError("加载音频失败: ${t.message ?: "未知错误"}", t))
        }
    }

    override fun play(startMs: Long?, endMs: Long?) {
        synchronized(lock) {
            val player = mediaPlayer ?: return
            val durationMs = _playbackState.value.durationMs
            val effectiveEnd = endMs?.coerceIn(0L, durationMs)
            trimEndMs = effectiveEnd

            try {
                val targetStart = startMs?.coerceIn(0L, durationMs)
                if (targetStart != null) {
                    player.seekTo(targetStart.toInt())
                }
                if (!player.isPlaying) {
                    player.start()
                }
                val initialPos = targetStart ?: runCatching { player.currentPosition.toLong() }
                    .getOrDefault(_playbackState.value.positionMs)
                _playbackState.update {
                    it.copy(
                        isPlaying = true,
                        positionMs = initialPos.coerceIn(0L, durationMs),
                        errorMessage = null
                    )
                }
                startProgressPolling()
            } catch (e: IllegalStateException) {
                stopProgressPolling()
                _playbackState.update {
                    it.copy(
                        isPlaying = false,
                        errorMessage = "播放器状态异常: ${e.message ?: "无法播放"}"
                    )
                }
            }
        }
    }

    override fun pause() {
        stopProgressPolling()
        synchronized(lock) {
            val player = mediaPlayer ?: return
            try {
                if (player.isPlaying) {
                    player.pause()
                }
                val pos = runCatching { player.currentPosition.toLong() }
                    .getOrDefault(_playbackState.value.positionMs)
                _playbackState.update {
                    it.copy(
                        isPlaying = false,
                        positionMs = pos.coerceIn(0L, it.durationMs)
                    )
                }
            } catch (_: IllegalStateException) {
                _playbackState.update { it.copy(isPlaying = false) }
            }
        }
    }

    override fun seekTo(positionMs: Long) {
        synchronized(lock) {
            val player = mediaPlayer ?: return
            val clamped = positionMs.coerceIn(0L, _playbackState.value.durationMs)
            try {
                player.seekTo(clamped.toInt())
                _playbackState.update { it.copy(positionMs = clamped) }
            } catch (_: IllegalStateException) {
                // Ignore seek when player is not in valid state
            }
        }
    }

    override fun stop() {
        stopProgressPolling()
        synchronized(lock) {
            trimEndMs = null
            val player = mediaPlayer ?: return
            try {
                if (player.isPlaying) {
                    player.pause()
                }
                player.seekTo(0)
            } catch (_: IllegalStateException) {
                // Ignore stop when player is not in valid state
            }
            _playbackState.update {
                it.copy(
                    isPlaying = false,
                    positionMs = 0L
                )
            }
        }
    }

    override fun release() {
        isReleased = true
        stopProgressPolling()
        releasePlayerInternal()
        _playbackState.value = AudioPlaybackState()
        scope.cancel()
    }

    private fun startProgressPolling() {
        progressJob?.cancel()
        progressJob = scope.launch {
            while (isActive) {
                // Delay before polling so async seekTo() settles before checking currentPosition >= endLimit
                delay(PROGRESS_POLL_INTERVAL_MS)
                val reachedEnd = synchronized(lock) {
                    val player = mediaPlayer ?: return@synchronized true
                    try {
                        if (!player.isPlaying) {
                            _playbackState.update { it.copy(isPlaying = false) }
                            return@synchronized true
                        }
                        val currentPos = player.currentPosition.toLong()
                            .coerceIn(0L, _playbackState.value.durationMs)
                        val endLimit = trimEndMs
                        if (endLimit != null && currentPos >= endLimit) {
                            player.pause()
                            _playbackState.update {
                                it.copy(
                                    isPlaying = false,
                                    positionMs = endLimit
                                )
                            }
                            true
                        } else {
                            _playbackState.update {
                                it.copy(
                                    isPlaying = true,
                                    positionMs = currentPos
                                )
                            }
                            false
                        }
                    } catch (_: IllegalStateException) {
                        _playbackState.update { it.copy(isPlaying = false) }
                        true
                    }
                }
                if (reachedEnd) {
                    break
                }
            }
        }
    }

    private fun stopProgressPolling() {
        progressJob?.cancel()
        progressJob = null
    }

    private fun releasePlayerInternal() {
        val player = synchronized(lock) {
            trimEndMs = null
            val existing = mediaPlayer
            mediaPlayer = null
            existing
        }
        if (player != null) {
            safeReleaseMediaPlayer(player)
        }
    }

    private fun safeReleaseMediaPlayer(player: MediaPlayer) {
        runCatching {
            if (player.isPlaying) {
                player.stop()
            }
        }
        runCatching { player.reset() }
        runCatching { player.release() }
    }

    companion object {
        private const val PROGRESS_POLL_INTERVAL_MS = 100L
    }
}
