// Game controller input for Android. Pads are paired in the phone's Bluetooth settings; this module
// catches their key and stick events before React Native sees them and sends each pad's state to
// JS as "onPadChange", in the layout baggd-ble's GamepadState uses (Bluepad32 bit values, stick up
// negative). The app maps it to valves; nothing here can move anything by itself.
package co.baggd.gamepad

import android.content.Context
import android.hardware.input.InputManager
import android.os.Handler
import android.os.Looper
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Window
import expo.modules.kotlin.modules.Module
import expo.modules.kotlin.modules.ModuleDefinition
import kotlin.math.abs
import kotlin.math.max

class BaggdGamepadModule : Module() {
  private class Pad(val deviceId: Int, var name: String, val rightStickOnZ: Boolean) {
    var buttons = 0
    var keyDpad = 0
    var hatDpad = 0
    var misc = 0
    val axes = FloatArray(6) // lx ly rx ry brake throttle
    var sent: FloatArray? = null
    var sentBits = -1

    fun neutral() {
      buttons = 0
      keyDpad = 0
      hatDpad = 0
      misc = 0
      axes.fill(0f)
    }
  }

  /** Wraps the activity's window callback so pad events reach us first. */
  private class PadCallback(val wrapped: Window.Callback, val owner: BaggdGamepadModule) : Window.Callback by wrapped {
    override fun dispatchKeyEvent(event: KeyEvent): Boolean =
      owner.onKey(event) || wrapped.dispatchKeyEvent(event)

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean =
      owner.onMotion(event) || wrapped.dispatchGenericMotionEvent(event)
  }

  // Touched on the main thread only.
  private val pads = HashMap<Int, Pad>()
  private val main = Handler(Looper.getMainLooper())
  private var inputManager: InputManager? = null
  private var hookedWindow: Window? = null

  private val deviceListener = object : InputManager.InputDeviceListener {
    override fun onInputDeviceAdded(deviceId: Int) = refreshDevice(deviceId)
    override fun onInputDeviceChanged(deviceId: Int) = refreshDevice(deviceId)
    override fun onInputDeviceRemoved(deviceId: Int) = removePad(deviceId)
  }

  override fun definition() = ModuleDefinition {
    Name("BaggdGamepad")

    Events("onPadChange", "onPadDisconnect")

    OnCreate {
      main.post {
        val context = appContext.reactContext ?: return@post
        val im = context.getSystemService(Context.INPUT_SERVICE) as? InputManager ?: return@post
        inputManager = im
        im.registerInputDeviceListener(deviceListener, main)
        im.inputDeviceIds.forEach { refreshDevice(it) }
        hook()
      }
    }

    OnActivityEntersForeground {
      main.post {
        hook()
        // A pad released while the app was away would otherwise look held.
        pads.values.forEach { it.neutral(); publish(it, force = true) }
      }
    }

    OnActivityEntersBackground {
      main.post { pads.values.forEach { it.neutral() } }
    }

    OnDestroy {
      main.post {
        inputManager?.unregisterInputDeviceListener(deviceListener)
        inputManager = null
        unhook()
        pads.clear()
      }
    }

    // The first listener gets every pad that is already connected.
    OnStartObserving("onPadChange") {
      main.post { pads.values.forEach { publish(it, force = true) } }
    }
  }

  // ---------------------------------------------------------------- window hook

  private fun hook() {
    val window = appContext.currentActivity?.window ?: return
    if (window === hookedWindow && window.callback is PadCallback) return
    val current = window.callback ?: return
    if (current !is PadCallback) window.callback = PadCallback(current, this)
    hookedWindow = window
  }

  private fun unhook() {
    val window = hookedWindow ?: return
    val current = window.callback
    if (current is PadCallback && current.owner === this) window.callback = current.wrapped
    hookedWindow = null
  }

  // ---------------------------------------------------------------- devices

  private fun isPad(device: InputDevice): Boolean {
    if (device.isVirtual) return false
    val s = device.sources
    return (s and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
      (s and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
  }

  private fun refreshDevice(deviceId: Int) {
    val device = InputDevice.getDevice(deviceId)
    if (device == null || !isPad(device)) {
      removePad(deviceId)
      return
    }
    val existing = pads[deviceId]
    if (existing != null) {
      existing.name = device.name
      return
    }
    // Most pads put the right stick on Z / RZ; some use RX / RY.
    val onZ = device.getMotionRange(MotionEvent.AXIS_Z) != null && device.getMotionRange(MotionEvent.AXIS_RZ) != null
    val pad = Pad(deviceId, device.name, onZ)
    pads[deviceId] = pad
    publish(pad, force = true)
  }

  private fun removePad(deviceId: Int) {
    if (pads.remove(deviceId) == null) return
    sendEvent("onPadDisconnect", mapOf("id" to "android-$deviceId"))
  }

  private fun padFor(deviceId: Int): Pad? {
    pads[deviceId]?.let { return it }
    refreshDevice(deviceId)
    return pads[deviceId]
  }

  // ---------------------------------------------------------------- input

  /** True if the event came from a pad and was used. */
  internal fun onKey(event: KeyEvent): Boolean {
    val pad = padFor(event.deviceId) ?: return false
    val down = when (event.action) {
      KeyEvent.ACTION_DOWN -> true
      KeyEvent.ACTION_UP -> false
      else -> return false
    }
    fun set(bits: Int, value: Int) = if (down) bits or value else bits and value.inv()
    when (event.keyCode) {
      KeyEvent.KEYCODE_BUTTON_A -> pad.buttons = set(pad.buttons, 0x0001)
      KeyEvent.KEYCODE_BUTTON_B -> pad.buttons = set(pad.buttons, 0x0002)
      KeyEvent.KEYCODE_BUTTON_X -> pad.buttons = set(pad.buttons, 0x0004)
      KeyEvent.KEYCODE_BUTTON_Y -> pad.buttons = set(pad.buttons, 0x0008)
      KeyEvent.KEYCODE_BUTTON_L1 -> pad.buttons = set(pad.buttons, 0x0010)
      KeyEvent.KEYCODE_BUTTON_R1 -> pad.buttons = set(pad.buttons, 0x0020)
      KeyEvent.KEYCODE_BUTTON_L2 -> pad.buttons = set(pad.buttons, 0x0040)
      KeyEvent.KEYCODE_BUTTON_R2 -> pad.buttons = set(pad.buttons, 0x0080)
      KeyEvent.KEYCODE_DPAD_UP -> pad.keyDpad = set(pad.keyDpad, 0x01)
      KeyEvent.KEYCODE_DPAD_DOWN -> pad.keyDpad = set(pad.keyDpad, 0x02)
      KeyEvent.KEYCODE_DPAD_RIGHT -> pad.keyDpad = set(pad.keyDpad, 0x04)
      KeyEvent.KEYCODE_DPAD_LEFT -> pad.keyDpad = set(pad.keyDpad, 0x08)
      KeyEvent.KEYCODE_BUTTON_MODE -> pad.misc = set(pad.misc, 0x01)
      // Start, select and stick clicks are unused but still swallowed, so B never acts as Back
      // and the D-pad never moves focus around the screen.
      KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_SELECT,
      KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR -> return true
      else -> return false
    }
    publish(pad, force = false)
    return true
  }

  /** True if the event came from a pad's sticks, triggers or hat and was used. */
  internal fun onMotion(event: MotionEvent): Boolean {
    if (event.action != MotionEvent.ACTION_MOVE) return false
    val s = event.source
    val fromPad = (s and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK ||
      (s and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
    if (!fromPad) return false
    val pad = padFor(event.deviceId) ?: return false
    pad.axes[0] = event.getAxisValue(MotionEvent.AXIS_X)
    pad.axes[1] = event.getAxisValue(MotionEvent.AXIS_Y)
    pad.axes[2] = event.getAxisValue(if (pad.rightStickOnZ) MotionEvent.AXIS_Z else MotionEvent.AXIS_RX)
    pad.axes[3] = event.getAxisValue(if (pad.rightStickOnZ) MotionEvent.AXIS_RZ else MotionEvent.AXIS_RY)
    pad.axes[4] = max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE))
    pad.axes[5] = max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS))
    val hx = event.getAxisValue(MotionEvent.AXIS_HAT_X)
    val hy = event.getAxisValue(MotionEvent.AXIS_HAT_Y)
    pad.hatDpad = (if (hy < -0.5f) 0x01 else 0) or (if (hy > 0.5f) 0x02 else 0) or
      (if (hx > 0.5f) 0x04 else 0) or (if (hx < -0.5f) 0x08 else 0)
    publish(pad, force = false)
    return true
  }

  // ---------------------------------------------------------------- output

  private fun publish(pad: Pad, force: Boolean) {
    val dpad = pad.keyDpad or pad.hatDpad
    val bits = pad.buttons or (dpad shl 16) or (pad.misc shl 24)
    val last = pad.sent
    // Stick noise would otherwise send an event per tiny movement.
    if (!force && last != null && bits == pad.sentBits && pad.axes.indices.all { abs(pad.axes[it] - last[it]) < 0.02f }) return
    pad.sent = pad.axes.copyOf()
    pad.sentBits = bits
    sendEvent(
      "onPadChange",
      mapOf(
        "id" to "android-${pad.deviceId}",
        "name" to pad.name,
        "lx" to pad.axes[0].toDouble(),
        "ly" to pad.axes[1].toDouble(),
        "rx" to pad.axes[2].toDouble(),
        "ry" to pad.axes[3].toDouble(),
        "brake" to pad.axes[4].toDouble(),
        "throttle" to pad.axes[5].toDouble(),
        "buttons" to pad.buttons,
        "dpad" to dpad,
        "misc" to pad.misc,
      ),
    )
  }
}
