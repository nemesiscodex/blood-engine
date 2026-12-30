const formats = ["rgba8unorm","bc7-rgba-unorm","bc5-rg-unorm","r8unorm","rg8unorm",
    "rgba16float","rg11b10ufloat","r32float","bc4-r-unorm","bc6h-rgb-ufloat"]
const blockSize = [4,16,16,1,2,8,4,4,8,16]

export function images(device) {
    const usage = GPUTextureUsage
    const samplers = new Map(), pipelines = new Map()
    function sampler(nearest=false, repeat=false) {
        const key = Number(nearest)+2*Number(repeat)
        if (!samplers.has(key)) {
            const filter = nearest?"nearest":"linear"
            const mode = repeat?"repeat":"clamp-to-edge"
            samplers.set(key,device.createSampler({magFilter:filter,minFilter:filter,mipmapFilter:filter,
                addressModeU:mode,addressModeV:mode,addressModeW:mode}))
        }
        return samplers.get(key)
    }

    // Render each smaller level from the preceding one, including odd dimensions.
    function mips(encoder,image,layer) {
        const {texture} = image
        const format = texture.format
        if (!pipelines.has(format)) {
            const module = device.createShaderModule({code:`
                @group(0) @binding(0) var picture: texture_2d<f32>;
                @group(0) @binding(1) var linearFilter: sampler;
                struct Input { @builtin(position) p: vec4f, @location(0) uv: vec2f }
                @vertex fn vs(@builtin(vertex_index) i:u32) -> Input {
                    let uv = vec2f(f32((i<<1u)&2u),f32(i&2u));
                    return Input(vec4f(uv*vec2f(2,-2)+vec2f(-1,1),0,1),uv);
                }
                @fragment fn fs(i:Input)->@location(0) vec4f { return textureSample(picture,linearFilter,i.uv); }`})
            pipelines.set(format,device.createRenderPipeline({layout:"auto",vertex:{module},
                fragment:{module,targets:[{format}]}}))
        }
        const pipeline = pipelines.get(format)
        function level(i) {
            return texture.createView({dimension:"2d",baseArrayLayer:layer,arrayLayerCount:1,
                baseMipLevel:i,mipLevelCount:1})
        }
        let previous = level(0)
        for (let i=1;i<texture.mipLevelCount;i++) {
            const next = level(i)
            const pass = encoder.beginRenderPass({colorAttachments:[{view:next,loadOp:"clear",storeOp:"store"}]})
            pass.setPipeline(pipeline)
            pass.setBindGroup(0,device.createBindGroup({layout:pipeline.getBindGroupLayout(0),
                entries:[{binding:0,resource:previous},{binding:1,resource:sampler()}]}))
            pass.draw(3)
            pass.end()
            previous = next
        }
    }
    function create(size,format,options={}) {
        const {levels=1,samples=1,dimension="2d",flags=usage.RENDER_ATTACHMENT|usage.TEXTURE_BINDING} = options
        const texture = device.createTexture({size, format, usage:flags, mipLevelCount:levels,
            dimension:dimension==="3d"?"3d":"2d",sampleCount:samples})
        return {texture,view:texture.createView({dimension}),sampler:sampler(options.nearest,options.repeat)}
    }
    function load([width,height,layers,shape,index,levels,filter,wrap,written]) {
        const size = [width,height,layers]
        const full = levels || 1+Math.floor(Math.log2(Math.max(width,height)))
        const dimension = ["2d","2d-array","3d","cube"][shape]
        const format = formats[index]
        const compressed = format.startsWith("bc")
        const flags = usage.TEXTURE_BINDING | usage.COPY_DST | (written?usage.STORAGE_BINDING:0) |
            (levels?0:usage.RENDER_ATTACHMENT)
        const image = create(size,format,{dimension,levels:full,nearest:!!filter,repeat:!wrap,flags})
        image.upload = (z,data) => {
            if (index === 7) {
                const depth = new Uint16Array(data.buffer,data.byteOffset,data.byteLength/2)
                data = Float32Array.from(depth,v=>v/65535)
            }
            // A volume upload is one slice, numbered across successively smaller levels.
            let first = 0, end = levels || 1
            if (dimension === "3d") {
                while (first < end && z >= Math.max(1,layers>>first)) {
                    z -= Math.max(1,layers>>first)
                    first++
                }
                if (first === end) return false
                end = first+1
            }
            let offset = 0
            for (let level=first;level<end;level++) {
                const side = compressed?4:1
                const w = Math.ceil(Math.max(1,width>>level)/side)
                const h = Math.ceil(Math.max(1,height>>level)/side)
                const bytesPerRow = w*blockSize[index]
                if (dimension === "3d" && bytesPerRow*h !== data.byteLength) return false
                device.queue.writeTexture({texture:image.texture,origin:[0,0,z],mipLevel:level},data,
                    {bytesPerRow,offset},[w*side,h*side,1])
                offset += bytesPerRow*h
            }
            if (offset !== data.byteLength) throw Error("Unexpected texture size for "+format+": "+data.byteLength+" vs "+offset)
            if (!levels) {
                const encoder = device.createCommandEncoder()
                mips(encoder,image,z)
                device.queue.submit([encoder.finish()])
            }
            return true
        }
        return image
    }
    return {create,load,mips,sampler}
}
