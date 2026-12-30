import assert from "node:assert/strict"
import { surface } from "./surface.mjs"

globalThis.GPUTextureUsage = {RENDER_ATTACHMENT:16,TEXTURE_BINDING:4,COPY_DST:2}
globalThis.GPUBufferUsage = {UNIFORM:64,COPY_DST:8}
Object.defineProperty(globalThis,"navigator",{value:{gpu:{getPreferredCanvasFormat:()=>"bgra8unorm"}}})
const memory = new WebAssembly.Memory({initial:1})
const data = new Uint32Array(memory.buffer)
const jobs = new Map(), frames = []
const device = {
    createTexture:spec=>({...spec,createView:()=>({})}),
    createSampler:()=>({}),createBuffer:spec=>spec,
    createShaderModule:spec=>spec,createPipelineLayout:spec=>spec,
    createRenderPipelineAsync(spec) {
        assert(!jobs.has(spec.label))
        const job = Promise.withResolvers()
        jobs.set(spec.label,job)
        return job.promise
    },
    queue:{
        writeBuffer() {},
        onSubmittedWorkDone() {
            const frame = Promise.withResolvers()
            frames.push(frame)
            return frame.promise
        }
    }
}
const canvas = {getContext:()=>({configure(){}})}
const gpu = surface(device,canvas,()=>memory,()=>"fn main() {}")
assert.equal(gpu.gpu_prepare(0,0),false)
data.set([128,96,0,0,0,2,1,64,16,1])
new Uint8Array(memory.buffer,40).set([0,1,0,1,0])
new Float32Array(memory.buffer,48,1)[0]=1
data[14]=1
data.set([4,4,1,0,1],16)
assert(gpu.gpu_surface_layers(0,0,0,0,64,1))
for (const way of [[128,0,0,0],[0,2,0,0],[0,0,0,2],[8,3,0,0],[1,4,1,0],[0,5,0,0]]) {
    data.set([1,0,0,0,...way])
    assert.equal(gpu.gpu_prepare(0,2),false)
}
assert.equal(jobs.size,0)
data.set([7,0,1,0,1,3,0,0,2,4,0,0])
assert(gpu.gpu_prepare(0,3))
assert(gpu.gpu_prepare(0,3))
assert.equal(gpu.gpu_prepared(),0)
assert.deepEqual([...jobs.keys()],["surface.vert/surface_7.frag/1/0","shadow.vert//0/0",
    "post.vert/post_1.frag/0/0","post.vert/polish_2.frag/0/0"])
const flush = ()=>new Promise(resolve=>setImmediate(resolve))
jobs.values().next().value.resolve({})
await flush()
assert.equal(gpu.gpu_prepared(),0.25)
for (const job of jobs.values()) job.resolve({})
await flush()
assert.equal(gpu.gpu_prepared(),1)
assert(gpu.gpu_prepare(0,3))
const first = gpu.present(true)
frames[0].resolve()
await first
await gpu.present(true)
let ready=false
const third = gpu.present(true).then(()=>ready=true)
await flush()
assert(!ready)
frames[1].resolve()
await third
frames[2].resolve()

const slices = []
device.queue.writeTexture = ({origin,mipLevel},bytes,layout,size)=>{
    slices.push([origin[2],mipLevel,layout.bytesPerRow,...size])
}
data.set([8,4,5,2,4,4,0,0,0,0])
assert(gpu.gpu_textures(0,1))
assert(gpu.gpu_texture_layer(0,4,40,64))
assert(gpu.gpu_texture_layer(0,5,40,16))
assert(gpu.gpu_texture_layer(0,6,40,16))
assert(gpu.gpu_texture_layer(0,7,40,4))
assert(gpu.gpu_texture_layer(0,8,40,2))
assert(!gpu.gpu_texture_layer(0,9,40,2))
assert(!gpu.gpu_texture_layer(0,5,40,64))
assert.deepEqual(slices,[[4,0,16,8,4,1],[0,1,8,4,2,1],[1,1,8,4,2,1],[0,2,4,2,1,1],[0,3,2,1,1,1]])
console.log("Surface preparation, reuse, progress, frame pacing and volume slices passed.")
