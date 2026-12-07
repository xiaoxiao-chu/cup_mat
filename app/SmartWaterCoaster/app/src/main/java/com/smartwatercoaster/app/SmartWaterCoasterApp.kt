package com.smartwatercoaster.app

import android.app.Application
import com.smartwatercoaster.app.core.di.AppContainer

class SmartWaterCoasterApp : Application() {
    lateinit var container: AppContainer
        private set

    override fun onCreate() {
        super.onCreate()
        container = AppContainer(applicationContext)
    }
}
