package com.smartwatercoaster.app.core.di

import android.content.Context
import com.smartwatercoaster.app.core.common.DefaultDispatchersProvider
import com.smartwatercoaster.app.core.common.DispatchersProvider
import com.smartwatercoaster.app.data.ble.BleManager
import com.smartwatercoaster.app.data.ble.BleProtocolConfig
import com.smartwatercoaster.app.data.ble.DefaultBleManager
import com.smartwatercoaster.app.data.ble.FakeBleClient
import com.smartwatercoaster.app.data.ble.RealBleClient
import com.smartwatercoaster.app.data.prefs.AppPreferences
import com.smartwatercoaster.app.data.prefs.DataStoreAppPreferences
import com.smartwatercoaster.app.media.audio.AndroidAudioPlayer
import com.smartwatercoaster.app.media.audio.AndroidAudioProcessor
import com.smartwatercoaster.app.media.audio.AudioPlayer
import com.smartwatercoaster.app.media.audio.AudioProcessor
import com.smartwatercoaster.app.media.image.AndroidImageProcessor
import com.smartwatercoaster.app.media.image.ImageProcessor
import com.smartwatercoaster.app.transfer.DefaultUploadManager
import com.smartwatercoaster.app.transfer.UploadManager
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.launch

/**
 * 应用级手动依赖注入容器。
 * 统一管理 BLE、偏好设置、媒体处理、音频播放与资源上传单例。
 */
class AppContainer(context: Context) {

    private val appContext: Context = context.applicationContext

    val dispatchers: DispatchersProvider = DefaultDispatchersProvider()

    val appScope: CoroutineScope = CoroutineScope(SupervisorJob() + dispatchers.io)

    val appPreferences: AppPreferences = DataStoreAppPreferences(context = appContext)

    val protocolConfig: BleProtocolConfig = BleProtocolConfig()

    val fakeBleClient: FakeBleClient = FakeBleClient(
        config = protocolConfig,
        scope = appScope
    )

    val realBleClient: RealBleClient = RealBleClient(
        context = appContext,
        config = protocolConfig
    )

    val bleManager: BleManager = DefaultBleManager(
        realClient = realBleClient,
        fakeClient = fakeBleClient,
        protocolConfig = protocolConfig,
        initialSimulatedMode = true,
        scope = appScope
    )

    val imageProcessor: ImageProcessor = AndroidImageProcessor(
        context = appContext,
        dispatchers = dispatchers
    )

    val audioProcessor: AudioProcessor = AndroidAudioProcessor(
        context = appContext,
        dispatchers = dispatchers
    )

    val audioPlayer: AudioPlayer = AndroidAudioPlayer(context = appContext)

    val uploadManager: UploadManager = DefaultUploadManager(
        bleManager = bleManager,
        dispatchers = dispatchers,
        scope = appScope
    )

    init {
        appScope.launch {
            appPreferences.useSimulatedBle
                .distinctUntilChanged()
                .collect { enabled ->
                    bleManager.setSimulatedMode(enabled)
                }
        }
    }
}
