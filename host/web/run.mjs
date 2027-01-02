import { graphics } from "./gpu.mjs"
import { controls } from "./input.mjs"

const canvas = document.querySelector("canvas")
const status = document.querySelector("output")
const events = new AbortController()
let device, game, handle, request, stopped = false

function stop(error) {
    if (stopped) return
    stopped = true
    events.abort()
    cancelAnimationFrame(request)
    try {
        if (handle) game.web_stop(handle)
    } catch (failure) {
        error ??= failure
    }
    device?.destroy()
    canvas.hidden = true
    status.textContent = error?.message || "Stopped. Reload to play again."
    if (error) console.error(error)
}

async function start() {
    if (!navigator.gpu) throw Error("WebGPU is unavailable. Use a WebGPU browser on localhost or HTTPS.")
    const adapter = await navigator.gpu.requestAdapter()
    if (!adapter) throw Error("No WebGPU adapter is available. Check hardware acceleration and WebGPU support.")
    device = await adapter.requestDevice()
    device.lost.then(info => stop(Error("WebGPU device lost. " + info.message)))
    device.addEventListener("uncapturederror", e => stop(e.error))

    const gpu = graphics(canvas, device, () => game.memory.buffer)
    const env = { ...gpu.imports, ...controls(canvas, events.signal) }
    const response = await fetch("./game.wasm")
    if (!response.ok) throw Error("Could not load game.wasm (HTTP " + response.status + ").")
    const { instance } = await WebAssembly.instantiate(await response.arrayBuffer(), { env })
    if (stopped) return
    game = instance.exports
    game.__wasm_call_ctors?.()
    handle = game.web_start()
    if (!handle) throw Error(gpu.error() || "Game setup failed.")
    status.textContent = ""
    canvas.hidden = false
    const tick = 1000 / 60
    let last, elapsed = 0
    document.addEventListener("visibilitychange", () => {
        last = undefined
        elapsed = 0
    }, { signal: events.signal })

    function frame(now) {
        try {
            // Drop time spent in a hidden tab and bound catch-up after a stall.
            if (document.hidden) {
                request = requestAnimationFrame(frame)
                return
            }
            elapsed += Math.min(now - (last ?? now), 5 * tick)
            last = now
            while (elapsed >= tick) {
                if (!game.web_step(handle)) return stop()
                elapsed -= tick
            }
            if (!game.web_draw(handle)) return stop(Error(gpu.error() || "Drawing failed."))
            request = requestAnimationFrame(frame)
        } catch (error) {
            // A trap retires the instance. Even web_stop would trap again.
            handle = 0n
            stop(error)
        }
    }
    request = requestAnimationFrame(frame)
}

start().catch(stop)
