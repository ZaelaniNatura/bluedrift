package com.bluedrift.game

import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.util.Log
import android.view.Choreographer
import android.view.Gravity
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import java.io.File
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

class MainActivity : Activity(), SurfaceHolder.Callback {
    private val ui = Handler(Looper.getMainLooper())
    private var renderThread: HandlerThread? = null
    private var renderHandler: Handler? = null
    private var choreographer: Choreographer? = null   // render thread only
    private var looping = false                          // render thread only
    @Volatile private var resumed = false
    @Volatile private var surfaceReady = false

    private var debugText: TextView? = null
    private var nativeOk = false

    private var fps60 = false
    private var resIndex = 1
    private val resValues = floatArrayOf(0.60f, 0.75f, 0.90f, 1.00f)
    private var todMode = 0

    private val frameCb = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (!looping) return
            try {
                Native.frame(frameTimeNanos)
            } catch (t: Throwable) {
                Native.logLine("EXCEPTION in frame(): " + Log.getStackTraceString(t))
                looping = false
                return
            }
            choreographer?.postFrameCallback(this)
        }
    }

    private val poller = object : Runnable {
        override fun run() {
            val tv = debugText
            if (nativeOk && tv != null && tv.visibility == View.VISIBLE) tv.text = Native.getDebugText()
            if (resumed) ui.postDelayed(this, 400)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        installCrashHandler()

        try {
            Native.init(filesDir.absolutePath)
            nativeOk = true
        } catch (t: Throwable) {
            val tv = TextView(this)
            tv.setTextColor(Color.WHITE)
            tv.setBackgroundColor(Color.rgb(90, 0, 0))
            tv.textSize = 12f
            tv.text = "Native library failed to load:\n" + Log.getStackTraceString(t) +
                "\nDevice ABIs: " + Build.SUPPORTED_ABIS.joinToString()
            setContentView(tv)
            return
        }
        reportPreviousCrash()
        Native.logLine("Device: ${Build.MANUFACTURER} ${Build.MODEL}, Android ${Build.VERSION.RELEASE} (SDK ${Build.VERSION.SDK_INT}), ABIs ${Build.SUPPORTED_ABIS.joinToString()}")

        val thread = HandlerThread("BlueDriftRender")
        thread.start()
        renderThread = thread
        val rh = Handler(thread.looper)
        renderHandler = rh
        rh.post { choreographer = Choreographer.getInstance() }

        val root = FrameLayout(this)
        val surface = SurfaceView(this)
        surface.holder.addCallback(this)
        root.addView(surface, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
        root.addView(ControlsView(this), FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))

        val tv = TextView(this)
        tv.typeface = Typeface.MONOSPACE
        tv.textSize = 8.5f
        tv.setTextColor(Color.WHITE)
        tv.setBackgroundColor(0x99000000.toInt())
        tv.setPadding(8, 4, 8, 4)
        tv.maxLines = 20
        debugText = tv
        root.addView(tv, FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.START))

        val row = LinearLayout(this)
        row.orientation = LinearLayout.HORIZONTAL
        val dbg = makeButton("DBG") { tv.visibility = if (tv.visibility == View.VISIBLE) View.GONE else View.VISIBLE }
        val fpsBtn = makeButton("30 FPS") {}
        fpsBtn.setOnClickListener {
            fps60 = !fps60
            fpsBtn.text = if (fps60) "60 FPS" else "30 FPS"
            Native.setOption(0, if (fps60) 60f else 30f)
        }
        val resBtn = makeButton("RES 75") {}
        resBtn.setOnClickListener {
            resIndex = (resIndex + 1) % resValues.size
            resBtn.text = "RES " + (resValues[resIndex] * 100).toInt()
            Native.setOption(1, resValues[resIndex])
        }
        val todBtn = makeButton("TIME: OFF") {}
        todBtn.setOnClickListener {
            todMode = (todMode + 1) % 3
            todBtn.text = arrayOf("TIME: OFF", "TIME: SLOW", "TIME: FAST")[todMode]
            Native.setOption(2, todMode.toFloat())
        }
        val copy = makeButton("COPY") {
            val cm = getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
            cm.setPrimaryClip(ClipData.newPlainText("BlueDrift log", buildReport()))
            Toast.makeText(this, "Log copied. Paste it into your message.", Toast.LENGTH_SHORT).show()
        }
        val share = makeButton("SHARE") {
            val i = Intent(Intent.ACTION_SEND)
            i.type = "text/plain"
            i.putExtra(Intent.EXTRA_TEXT, buildReport())
            startActivity(Intent.createChooser(i, "Send log"))
        }
        for (b in listOf(dbg, fpsBtn, resBtn, todBtn, copy, share)) row.addView(b)
        root.addView(row, FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.END))

        setContentView(root)
        // Apply defaults to native side (matches button labels).
        Native.setOption(0, 30f)
        Native.setOption(1, resValues[resIndex])
        Native.setOption(2, 0f)
    }

    private fun makeButton(label: String, onClick: () -> Unit): TextView {
        val b = TextView(this)
        b.text = label
        b.textSize = 10f
        b.setTextColor(Color.WHITE)
        b.setBackgroundColor(0xAA102030.toInt())
        b.setPadding(14, 10, 14, 10)
        b.gravity = Gravity.CENTER
        val lp = LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT)
        lp.setMargins(3, 3, 3, 3)
        b.layoutParams = lp
        b.setOnClickListener { onClick() }
        return b
    }

    private fun buildReport(): String {
        val sb = StringBuilder()
        sb.append("== BlueDrift report ==\n")
        sb.append(Native.getReport())
        val prev = File(filesDir, "prev_log.txt")
        if (prev.exists()) {
            sb.append("\n== previous run log (tail) ==\n")
            try {
                sb.append(prev.readLines().takeLast(120).joinToString("\n"))
            } catch (_: Throwable) {
            }
        }
        return sb.toString()
    }

    private fun installCrashHandler() {
        val old = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { t, e ->
            try {
                File(filesDir, "crash.txt").writeText("Thread ${t.name}\n" + Log.getStackTraceString(e))
            } catch (_: Throwable) {
            }
            old?.uncaughtException(t, e)
        }
    }

    private fun reportPreviousCrash() {
        val f = File(filesDir, "crash.txt")
        if (f.exists()) {
            try {
                Native.logLine("PREVIOUS JAVA CRASH:\n" + f.readText())
            } catch (_: Throwable) {
            }
            f.delete()
        }
    }

    private fun hideSystemUi() {
        @Suppress("DEPRECATION")
        window.decorView.systemUiVisibility = (View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
            or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_FULLSCREEN
            or View.SYSTEM_UI_FLAG_LAYOUT_STABLE or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
            or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN)
    }

    // Runs on the render thread; starts or stops the Choreographer loop depending on state.
    private fun updateLoop() {
        val want = resumed && surfaceReady
        val c = choreographer ?: return
        if (want && !looping) {
            looping = true
            c.postFrameCallback(frameCb)
        } else if (!want && looping) {
            looping = false
            c.removeFrameCallback(frameCb)
        }
    }

    override fun onResume() {
        super.onResume()
        if (!nativeOk) return
        hideSystemUi()
        resumed = true
        renderHandler?.post { updateLoop() }
        ui.post(poller)
    }

    override fun onPause() {
        super.onPause()
        if (!nativeOk) return
        resumed = false
        renderHandler?.post { updateLoop() }
        Native.setMove(0f, 0f)
        Native.setVertical(0f)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus && nativeOk) hideSystemUi()
    }

    override fun onDestroy() {
        super.onDestroy()
        renderThread?.quitSafely()
    }

    // ---- SurfaceHolder.Callback ----
    override fun surfaceCreated(holder: SurfaceHolder) {
        Native.setSurface(holder.surface)
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        renderHandler?.post {
            Native.surfaceChanged(width, height)
            surfaceReady = true
            updateLoop()
        }
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        val latch = CountDownLatch(1)
        val rh = renderHandler
        if (rh == null) return
        rh.post {
            surfaceReady = false
            updateLoop()
            Native.surfaceDestroyed()
            latch.countDown()
        }
        latch.await(2, TimeUnit.SECONDS)
    }
}
