import assert from "node:assert/strict"
import { readFile } from "node:fs/promises"
import { controls } from "../target/web/input.mjs"
import { graphics } from "../target/web/gpu.mjs"

// Drive the actual module with browser events and inspect what it submits.
// Only the device is absent. Check the final pixels separately in a browser.
globalThis.window = new EventTarget()
const canvas = new EventTarget()
canvas.style = { setProperty() {} }
canvas.getContext = kind => {
    assert.equal(kind, "webgpu")
    return { configure() {}, unconfigure() {}, getCurrentTexture: texture }
}
function texture() {
    return { createView() {}, destroy() {} }
}
Object.defineProperty(globalThis, "navigator", {
    value: { gpu: { getPreferredCanvasFormat: () => "bgra8unorm" } }
})
globalThis.GPUTextureUsage = { RENDER_ATTACHMENT: 16 }
globalThis.GPUBufferUsage = { VERTEX: 32, COPY_DST: 8 }
let depth, uploads = 0
const device = {
    limits: { maxTextureDimension2D: 8192, maxBufferSize: 1 << 28 },
    createShaderModule() {},
    createTexture: texture,
    createBuffer: ({ size }) => ({ size, destroy() {} }),
    createRenderPipeline: spec => spec.depthStencil,
    queue: {
        submit() {},
        writeBuffer(_, offset, data, ptr, size) {
            assert.equal(offset, 0)
            assert.equal(size, 120 * 24)
            const vertices = new Float32Array(data, ptr, 120 * 6)
            assert.ok(vertices[3] > vertices[4])
            assert.ok(vertices[363] < vertices[364])
            uploads++
        }
    },
    createCommandEncoder: () => ({
        beginRenderPass: () => ({
            setPipeline(spec) {
                depth = spec.depthWriteEnabled
                assert.equal(spec.depthCompare, depth ? "less" : "always")
            },
            setVertexBuffer() {},
            draw(count) { assert.equal(count, 120) },
            end() {}
        }),
        finish() {}
    })
}
const events = new AbortController()
const gpu = graphics(canvas, device, () => game.memory.buffer)
const env = { ...gpu.imports, ...controls(canvas, events.signal) }
const allowed = await readFile("web/imports", "utf8")
assert.deepEqual(Object.keys(env).sort(), allowed.trim().split("\n").sort())
const bytes = await readFile("target/web/game.wasm")
const { instance } = await WebAssembly.instantiate(bytes, { env })
const game = instance.exports
game.__wasm_call_ctors?.()
const handle = game.web_start()
assert.notEqual(handle, 0n)
assert.equal(canvas.width, 960)
assert.equal(canvas.height, 640)
assert.equal(game.web_start(), 0n)
assert.equal(env.gpu_update(0, 4), false)
assert.equal(env.gpu_update(0, 123), false)
assert.equal(env.gpu_frame(true, 0, 1), false)
const ptr = game.blood_alloc(256, 16) >>> 0
const length = env.gpu_error(ptr, 256)
assert.equal(typeof length, "bigint")
assert.match(new TextDecoder().decode(new Uint8Array(game.memory.buffer, ptr, Number(length))), /capture/)
game.blood_free(ptr, 256)

function tap(code) {
    for (const type of ["keydown", "keyup"]) window.dispatchEvent(Object.assign(new Event(type), { code }))
}
for (const [taps, expected] of [[0, true], [1, false], [2, false], [1, true]]) {
    for (let i = 0; i < taps; i++) tap("Space")
    assert.equal(game.web_step(handle), 1)
    assert.equal(env.gpu_pressed(), taps ? 256 : 0)
    assert.equal(env.gpu_keys(), 0)
    assert.equal(game.web_draw(handle), 1)
    assert.equal(depth, expected)
}
const size = game.memory.buffer.byteLength
for (let i = 0; i < 600; i++) {
    assert.equal(game.web_step(handle), 1)
    assert.equal(game.web_draw(handle), 1)
}
assert.equal(game.memory.buffer.byteLength, size)
assert.equal(uploads, 1)
tap("Escape")
assert.equal(game.web_step(handle), 0)
game.web_stop(handle)
assert.equal(env.gpu_frame(true, 0, 0), false)
events.abort()
console.log("Web viewer passed setup, input, depth, storage, rejection and shutdown checks.")
