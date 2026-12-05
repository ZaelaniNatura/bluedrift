package com.bluedrift.game

/** JNI bridge. Every call except the input setters must come from the render thread. */
object Native {
    init {
        System.loadLibrary("bluedrift")
    }

    external fun init(filesDir: String)
    external fun setSurface(surface: android.view.Surface)   // UI thread, from surfaceCreated
    external fun surfaceChanged(w: Int, h: Int)               // render thread
    external fun surfaceDestroyed()                           // render thread
    external fun frame(frameTimeNanos: Long)                  // render thread

    // Input (UI thread, thread-safe on the native side)
    external fun setMove(x: Float, y: Float)
    external fun setVertical(v: Float)
    external fun addLook(dx: Float, dy: Float)
    external fun setOption(id: Int, value: Float)             // 0 fps, 1 resolution scale, 2 time-of-day mode

    external fun getDebugText(): String
    external fun getReport(): String
    external fun logLine(s: String)
}
