// Bit positions match the physical key and mouse masks in gpu.blood.
const codes = [
    "ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown", "KeyW", "KeyA", "KeyS", "KeyD",
    "Space", "Escape", "Enter", "ShiftLeft", "KeyR", "KeyF", "KeyC", "KeyE", "KeyQ",
    "Mouse0", "Mouse2", "KeyG", "KeyJ", "KeyT", "KeyP", "Digit1", "Digit2", "Digit3",
    "Digit4", "WheelUp", "WheelDown", "Tab"
]
const bits = new Map(codes.map((code, index) => [code, 1 << index]))
bits.set("ShiftRight", bits.get("ShiftLeft"))

export function controls(canvas, signal) {
    const down = new Set()
    let pending = 0, toggle = false, keys = 0, pressed = 0
    let x = 0, y = 0, pointerX = 0, pointerY = 0
    function press(code) {
        down.add(code)
        pending |= bits.get(code)
        if (code === "Space") toggle = !toggle
    }
    function reset() {
        down.clear()
        pending = 0
        toggle = false
    }
    window.addEventListener("blur", reset, { signal })
    window.addEventListener("keydown", e => {
        if (e.metaKey || e.ctrlKey || e.altKey || !bits.has(e.code)) return
        e.preventDefault()
        if (!e.repeat) press(e.code)
    }, { signal })
    window.addEventListener("keyup", e => down.delete(e.code), { signal })
    function point(e) {
        const rect = canvas.getBoundingClientRect()
        x = (e.clientX - rect.left) * canvas.width / rect.width
        y = (e.clientY - rect.top) * canvas.height / rect.height
    }
    canvas.addEventListener("pointermove", point, { signal })
    canvas.addEventListener("mousedown", e => {
        point(e)
        if (e.button === 0 || e.button === 2) press("Mouse" + e.button)
    }, { signal })
    window.addEventListener("mouseup", e => down.delete("Mouse" + e.button), { signal })
    canvas.addEventListener("contextmenu", e => e.preventDefault(), { signal })
    canvas.addEventListener("wheel", e => {
        if (!e.deltaY || e.ctrlKey) return
        e.preventDefault()
        pending |= bits.get(e.deltaY < 0 ? "WheelUp" : "WheelDown")
    }, { signal, passive: false })

    function poll(escapeCloses) {
        pressed = pending
        pending = keys = 0
        for (const code of down) keys |= bits.get(code)
        pointerX = x
        pointerY = y
        const result = escapeCloses && (pressed & bits.get("Escape")) ? 1 : toggle ? 2 : 0
        toggle = false
        return result
    }
    return {
        gpu_poll: () => poll(true), gpu_poll_input: () => poll(false),
        gpu_keys: () => keys, gpu_pressed: () => pressed,
        gpu_pointer_x: () => pointerX, gpu_pointer_y: () => pointerY
    }
}
