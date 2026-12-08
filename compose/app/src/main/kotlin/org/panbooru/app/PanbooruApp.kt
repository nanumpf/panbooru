package org.panbooru.app

import android.app.Application

open class PanbooruApp : Application() {
    lateinit var backend: Backend
        private set

    override fun onCreate() {
        super.onCreate()
        backend = createBackend()
    }

    /** Host tests replace this with a backend that cannot reach the network. */
    protected open fun createBackend(): Backend = Backend(this)
}
