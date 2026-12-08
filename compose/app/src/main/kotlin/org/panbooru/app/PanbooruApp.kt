package org.panbooru.app

import android.app.Application

class PanbooruApp : Application() {
    lateinit var backend: Backend
        private set

    override fun onCreate() {
        super.onCreate()
        backend = Backend(this)
    }
}
