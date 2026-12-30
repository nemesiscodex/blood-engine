const stride = 24 // gpu.Vertex, two float3 attributes
const shader = `
struct Vertex {
    @builtin(position) position: vec4f,
    @location(0) color: vec3f,
}

@vertex fn project(@location(0) position: vec3f, @location(1) color: vec3f) -> Vertex {
    return Vertex(vec4f(position, 1), color);
}

@fragment fn solid(vertex: Vertex) -> @location(0) vec4f {
    return vec4f(vertex.color, 1);
}`

// The wasm32 layout is the same 60-byte Target used by the native host.
// Read the fields individually so padding after the six byte flags is ignored.
function readTarget(buffer, address) {
    const t = new DataView(buffer, address >>> 0, 60)
    const u32 = offset => t.getUint32(offset, true)
    const f32 = offset => t.getFloat32(offset, true)
    const width = u32(0), height = u32(4), samples = u32(20)
    const r = f32(8), g = f32(12), b = f32(16)
    if (![r, g, b, f32(52)].every(v => v >= 0 && v <= 1) ||
        ![1, 4].includes(samples) || u32(24) || u32(28) || u32(32) !== 8 ||
        u32(36) || u32(40) || t.getUint16(44, true) || f32(48) !== 1 || u32(56)) return null
    return { width, height, samples, clearValue: { r, g, b, a: 1 } }
}

export function graphics(canvas, device, memory) {
    const context = canvas.getContext("webgpu")
    if (!context) throw Error("This browser could not create a WebGPU canvas.")
    const format = navigator.gpu.getPreferredCanvasFormat()
    const module = device.createShaderModule({ code: shader })
    let scene, message = ""

    function reject(reason) {
        message = reason
        return false
    }

    function pipeline(samples, depth) {
        return device.createRenderPipeline({
            layout: "auto",
            vertex: {
                module, entryPoint: "project",
                buffers: [{ arrayStride: stride, attributes: [
                    { shaderLocation: 0, offset: 0, format: "float32x3" },
                    { shaderLocation: 1, offset: 12, format: "float32x3" }
                ] }]
            },
            fragment: { module, entryPoint: "solid", targets: [{ format }] },
            primitive: { cullMode: "back" },
            multisample: { count: samples },
            depthStencil: {
                format: "depth16unorm", depthWriteEnabled: depth,
                depthCompare: depth ? "less" : "always"
            }
        })
    }

    function reserve(capacity, address, window) {
        if (scene || !window) return reject("Expected a closed session and a windowed target.")
        if (capacity < 3 || capacity > Math.floor(Math.min(0xffffffff, device.limits.maxBufferSize) / stride))
            return reject("Vertex capacity outside WebGPU limits.")
        const target = readTarget(memory(), address)
        if (!target) return reject("WebGPU needs a solid target with 1 or 4 samples.")
        const { width, height, samples, clearValue } = target
        const limit = device.limits.maxTextureDimension2D
        if (!width || !height || width > limit || height > limit || width * height * 4 > 0xffffffff)
            return reject("Target dimensions outside WebGPU limits.")
        canvas.width = width
        canvas.height = height
        canvas.style.setProperty("--aspect", width / height)
        context.configure({ device, format })
        const texture = format => device.createTexture({
            size: [width, height], sampleCount: samples, format,
            usage: GPUTextureUsage.RENDER_ATTACHMENT
        })
        const vertices = device.createBuffer({
            size: Number(capacity) * stride, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST
        })
        const depth = texture("depth16unorm")
        const color = samples === 1 ? null : texture(format)
        scene = {
            vertices, count: 0, clearValue, depth, color,
            depthView: depth.createView(), colorView: color?.createView(),
            tested: pipeline(samples, true), plain: pipeline(samples, false)
        }
        return true
    }

    function update(ptr, count) {
        const bytes = count * stride
        const buffer = memory()
        if (!scene || count <= 0 || count % 3 || bytes > scene.vertices.size ||
            (ptr >>> 0) + bytes > buffer.byteLength) return reject("Invalid solid triangle list.")
        device.queue.writeBuffer(scene.vertices, 0, buffer, ptr >>> 0, bytes)
        scene.count = count
        return true
    }

    function frame(depth, rgb, length) {
        if (length) return reject("Synchronous frame capture is unavailable on the web.")
        if (!scene?.count) return reject("Upload triangles before drawing.")
        const view = context.getCurrentTexture().createView()
        const encoder = device.createCommandEncoder()
        const pass = encoder.beginRenderPass({
            colorAttachments: [{
                view: scene.colorView ?? view, resolveTarget: scene.color ? view : undefined,
                loadOp: "clear", clearValue: scene.clearValue, storeOp: scene.color ? "discard" : "store"
            }],
            depthStencilAttachment: {
                view: scene.depthView, depthClearValue: 1, depthLoadOp: "clear", depthStoreOp: "discard"
            }
        })
        pass.setPipeline(depth ? scene.tested : scene.plain)
        pass.setVertexBuffer(0, scene.vertices)
        pass.draw(scene.count)
        pass.end()
        device.queue.submit([encoder.finish()])
        return true
    }

    function close() {
        if (!scene) return
        scene.vertices.destroy()
        scene.depth.destroy()
        scene.color?.destroy()
        scene = null
        context.unconfigure()
    }

    return {
        error: () => message,
        imports: {
            gpu_open(ptr, count, target, window) {
                if (count % 3) return reject("Incomplete solid triangles.")
                if (!reserve(count, target, window)) return false
                if (update(ptr, count)) return true
                close()
                return false
            },
            gpu_reserve: reserve, gpu_update: update, gpu_frame: frame, gpu_close: close,
            gpu_error(ptr, length) {
                const out = new Uint8Array(memory(), ptr >>> 0, Math.min(length >>> 0, 256))
                return BigInt(new TextEncoder().encodeInto(message, out).written)
            }
        }
    }
}
