package com.bluedrift.game

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.view.MotionEvent
import android.view.View

/**
 * Transparent touch layer: floating joystick (left), drag-look (right), ascend/descend buttons (bottom right).
 * Each finger keeps the role it was given when it touched down.
 */
class ControlsView(ctx: Context) : View(ctx) {
    private val dp = ctx.resources.displayMetrics.density
    private val joyRadius = 64f * dp
    private val btnRadius = 34f * dp

    private var joyId = -1
    private var joyOx = 0f
    private var joyOy = 0f
    private var joyX = 0f
    private var joyY = 0f
    private var lookId = -1
    private var lastX = 0f
    private var lastY = 0f
    private var upId = -1
    private var downId = -1

    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL; color = Color.argb(50, 255, 255, 255) }
    private val ring = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE; strokeWidth = 2f * dp; color = Color.argb(110, 255, 255, 255)
    }
    private val knob = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL; color = Color.argb(130, 255, 255, 255) }
    private val path = Path()

    private fun upCx() = width - 70f * dp
    private fun upCy() = height - 150f * dp
    private fun downCy() = height - 66f * dp

    private fun hit(x: Float, y: Float, cx: Float, cy: Float): Boolean {
        val dx = x - cx
        val dy = y - cy
        return dx * dx + dy * dy <= (btnRadius * 1.3f) * (btnRadius * 1.3f)
    }

    private fun pushVertical() {
        val v = (if (upId != -1) 1f else 0f) - (if (downId != -1) 1f else 0f)
        Native.setVertical(v)
    }

    private fun onDown(id: Int, x: Float, y: Float) {
        if (upId == -1 && hit(x, y, upCx(), upCy())) {
            upId = id; pushVertical()
        } else if (downId == -1 && hit(x, y, upCx(), downCy())) {
            downId = id; pushVertical()
        } else if (joyId == -1 && x < width * 0.42f) {
            joyId = id; joyOx = x; joyOy = y; joyX = 0f; joyY = 0f
        } else if (lookId == -1 && x >= width * 0.42f) {
            lookId = id; lastX = x; lastY = y
        }
    }

    private fun onMove(id: Int, x: Float, y: Float) {
        if (id == joyId) {
            var dx = x - joyOx
            var dy = y - joyOy
            val len = Math.sqrt((dx * dx + dy * dy).toDouble()).toFloat()
            if (len > joyRadius) {
                dx *= joyRadius / len; dy *= joyRadius / len
            }
            joyX = dx / joyRadius
            joyY = -dy / joyRadius
            val mag = Math.sqrt((joyX * joyX + joyY * joyY).toDouble()).toFloat()
            if (mag < 0.12f) Native.setMove(0f, 0f) else Native.setMove(joyX, joyY)
        } else if (id == lookId) {
            Native.addLook(x - lastX, y - lastY)
            lastX = x; lastY = y
        }
    }

    private fun onUp(id: Int) {
        when (id) {
            joyId -> { joyId = -1; joyX = 0f; joyY = 0f; Native.setMove(0f, 0f) }
            lookId -> lookId = -1
            upId -> { upId = -1; pushVertical() }
            downId -> { downId = -1; pushVertical() }
        }
    }

    private fun cancelAll() {
        joyId = -1; lookId = -1; upId = -1; downId = -1
        joyX = 0f; joyY = 0f
        Native.setMove(0f, 0f)
        Native.setVertical(0f)
    }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val i = e.actionIndex
                onDown(e.getPointerId(i), e.getX(i), e.getY(i))
            }
            MotionEvent.ACTION_MOVE -> {
                for (i in 0 until e.pointerCount) onMove(e.getPointerId(i), e.getX(i), e.getY(i))
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> onUp(e.getPointerId(e.actionIndex))
            MotionEvent.ACTION_CANCEL -> cancelAll()
        }
        invalidate()
        return true
    }

    private fun drawTriangle(c: Canvas, cx: Float, cy: Float, up: Boolean, active: Boolean) {
        c.drawCircle(cx, cy, btnRadius, if (active) knob else fill)
        c.drawCircle(cx, cy, btnRadius, ring)
        val s = btnRadius * 0.45f
        path.reset()
        if (up) {
            path.moveTo(cx, cy - s); path.lineTo(cx - s, cy + s * 0.7f); path.lineTo(cx + s, cy + s * 0.7f)
        } else {
            path.moveTo(cx, cy + s); path.lineTo(cx - s, cy - s * 0.7f); path.lineTo(cx + s, cy - s * 0.7f)
        }
        path.close()
        c.drawPath(path, knob)
    }

    override fun onDraw(c: Canvas) {
        if (joyId != -1) {
            c.drawCircle(joyOx, joyOy, joyRadius, fill)
            c.drawCircle(joyOx, joyOy, joyRadius, ring)
            c.drawCircle(joyOx + joyX * joyRadius, joyOy - joyY * joyRadius, joyRadius * 0.38f, knob)
        } else {
            val hx = 110f * dp
            val hy = height - 110f * dp
            c.drawCircle(hx, hy, joyRadius, fill)
            c.drawCircle(hx, hy, joyRadius, ring)
        }
        drawTriangle(c, upCx(), upCy(), true, upId != -1)
        drawTriangle(c, upCx(), downCy(), false, downId != -1)
    }
}
