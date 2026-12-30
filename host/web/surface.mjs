import { images } from "./images.mjs"
import { programs } from "./programs.mjs"

const vertex = {arrayStride:64,attributes:[0,1,2,3].map(shaderLocation=>({
    shaderLocation,offset:shaderLocation*16,format:"float32x4"
}))}
const order = {arrayStride:4,stepMode:"instance",attributes:[{shaderLocation:4,offset:0,format:"uint32"}]}
const skin = {arrayStride:12,attributes:[
    {shaderLocation:5,offset:0,format:"uint8x4"},{shaderLocation:6,offset:4,format:"unorm16x4"}
]}
const overlay = {arrayStride:36,attributes:[
    {shaderLocation:0,offset:0,format:"float32x4"},{shaderLocation:1,offset:16,format:"float32x4"},
    {shaderLocation:2,offset:32,format:"uint32"}
]}
const over = {srcFactor:"one",dstFactor:"one-minus-src-alpha"}
const premultiplied = {color:over,alpha:over}
const straight = {color:{...over,srcFactor:"src-alpha"},alpha:over}
const variant = (name,id) => name+(id?"_"+id:"")+".frag"
const resource = buffer => ({buffer})
const clear = view => ({view,loadOp:"clear",storeOp:"store"})
const depth = view => ({view,depthLoadOp:"clear",depthClearValue:1,depthStoreOp:"store"})

function sampled(inputs,tables=[],offset=inputs.length) {
    const entries = []
    inputs.forEach((image,i)=>{
        if (image) {
            entries[i] = image.view
            entries[i+32] = image.sampler
        }
    })
    tables.forEach((table,i)=>entries[offset+i]=resource(table))
    return entries
}

// Surface sessions use the same data layout and draw ordering as gpu.Gpu.
// The caller owns the device, canvas, shader library and WebAssembly memory.
export function surface(device,canvas,memory,source) {
    const context = canvas.getContext("webgpu")
    const format = navigator.gpu.getPreferredCanvasFormat()
    const plan = programs(device,source), image = images(device)
    const usage = GPUBufferUsage, queue = device.queue
    const bytes = (p,n)=>new Uint8Array(memory().buffer,p>>>0,n)
    const words = (p,n)=>new Uint32Array(memory().buffer,p>>>0,n)
    const pipelines = new Map(), passes = [], replacements = new Map()
    const pending = new Set(), building = new Map(), failures = new Map()
    let preparation = [], previous
    let formats, samples, shadowSize, atlas, comparison, frame, faces, scene, z, resolved, pyramid, posted, polish
    let arrays, extras, tables, sheets, screen, hud, hudCount=0
    let vertices, indices, corners, vertexRoom, meshes, models, elements, skins, instances, meshIDs, joints, ids
    let spans=[], casters=[], visible=[], casting=[], finish=0, last=0
    function buffer(size,flags=usage.UNIFORM) {
        return device.createBuffer({size:Math.max(4,size),usage:flags|usage.COPY_DST})
    }
    function upload(target,at,p,n) {
        for (let i=0;i<n;i+=16777216) queue.writeBuffer(target,at+i,bytes(p+i,Math.min(n-i,16777216)))
        return true
    }
    function copy(p,n,flags) {
        const result = buffer(n,flags)
        upload(result,0,p,n)
        return result
    }
    function open(count,p,window,sync,a,n) {
        const [w,h,,,,requested,post,size,uniforms,filter] = words(p,10)
        const [color,second,prepass,shadow,upscale] = bytes(p+40,5)
        const scale = new Float32Array(memory().buffer,p+48,1)[0]
        if (frame || !w || !h || !n || !post || !size || !filter || prepass || shadow!==1 || upscale || scale!==1 ||
            !words(p+56,1)[0] || ![1,2,4].includes(requested)) return false
        canvas.width=w
        canvas.height=h
        context.configure({device,format,alphaMode:"opaque"})
        samples = requested===2 ? 4 : requested
        shadowSize = size
        atlas = image.create([3*size,2*size],"depth16unorm",{nearest:true})
        comparison = {...atlas,sampler:device.createSampler({compare:"less-equal",minFilter:"linear",magFilter:"linear"})}
        frame = buffer(uniforms*16)
        faces = Array.from({length:6},(_,i)=>{
            const block = buffer(frame.size+16)
            queue.writeBuffer(block,frame.size,new Float32Array([i,0,0,0]))
            return block
        })
        const colors = ["rgba16float","rg11b10ufloat","rgba8unorm","rg16float"]
        formats = [colors[color],colors[second]]
        resolved = formats.map(f=>image.create([w,h],f,{nearest:true}))
        const background = [...new Float32Array(memory().buffer,p+8,3),1]
        scene = resolved.map(({texture,view},i)=>{
            const attachment = samples===1 ? clear(view) : {
                ...clear(image.create([w,h],texture.format,{samples}).view),resolveTarget:view,storeOp:"discard"
            }
            if (!i) attachment.clearValue = background
            return attachment
        })
        z = image.create([w,h],"depth24plus",{samples})
        const half = [Math.ceil(w/2),Math.ceil(h/2)]
        pyramid = image.create(half,"rgba16float",{levels:1+Math.floor(Math.log2(Math.max(...half)))})
        posted = image.create([w,h],"rgb10a2unorm")
        polish = buffer(128)
        screen = buffer(16)
        queue.writeBuffer(screen,0,new Float32Array([w,h,0,0]))
        arrays = Array.from({length:n},(_,i)=>{
            const [w,h,d,f,l] = words(a+i*20,5)
            return image.load([w,h,d,1,f,l,0,0,0])
        })
        return true
    }

    function compute(p,len,info,inputs,count,outputs,total) {
        const name = new TextDecoder().decode(bytes(p,len))+".comp"
        const data = words(info,10)
        const read = Array.from(words(inputs,count))
        if (read.some(i=>i!==103 && !extras[i])) return false
        const program = plan(null,null,name,read.indexOf(103))
        const spec = {label:name,...program.stages}
        const own = buffer(Math.max(1,data[8])*16)
        const write = Array.from({length:total},(_,i)=>{
            const [index,baseMipLevel] = words(outputs+i*8,2)
            return extras[index].texture.createView({baseMipLevel,mipLevelCount:1})
        })
        const resources = [
            sampled(read.map(i=>i===103?atlas:extras[i]),tables.slice(0,data[9])),
            write,[resource(frame),resource(own)]
        ]
        const job = {program,resources,own,groups:data.slice(0,3),after:data[6],always:data[7]}
        passes.push(job)
        if (device.createComputePipelineAsync) {
            pending.add(device.createComputePipelineAsync(spec).then(result=>job.pipeline=result))
        } else job.pipeline = device.createComputePipeline(spec)
        return true
    }
    function dispatch(encoder,after) {
        passes.forEach((job,i)=>{
            if (job.after!==after || !(job.always || job.run)) return
            const pass = encoder.beginComputePass()
            pass.setPipeline(job.pipeline)
            job.program.bind(pass,job.resources,i)
            pass.dispatchWorkgroups(...job.groups)
            pass.end()
            job.run=false
        })
    }
    function use(pass,vs,fs,buffers,targets,resources,face=-1,cull=0,blend=0,warm=false) {
        const shadow = face>=0
        const main = buffers[0]===vertex && !shadow
        const key = [vs,fs,cull,blend].join("/")
        if (!pipelines.has(key)) {
            if (failures.has(key)) throw failures.get(key)
            if (building.has(key)) {
                if (!warm) pending.add(building.get(key))
                return
            }
            const stages = plan(vs,fs).stages
            const spec = {
                label:key,layout:stages.layout,vertex:{...stages.vertex,buffers},
                fragment:fs?{...stages.fragment,targets:targets.map((format,index)=>({
                    format,writeMask:blend && main?(index===1?0:7):15,
                    blend:blend && index===0?(buffers[0]===overlay?straight:premultiplied):undefined
                }))}:undefined,
                primitive:{cullMode:cull?"back":"none"},
                multisample:{count:main?samples:1},
                depthStencil:main||shadow?{format:shadow?"depth16unorm":"depth24plus",
                    depthWriteEnabled:!blend,depthCompare:"less"}:undefined
            }
            if (device.createRenderPipelineAsync) {
                const task = device.createRenderPipelineAsync(spec).then(
                    result=>pipelines.set(key,result), error=>failures.set(key,error)
                ).finally(()=>building.delete(key))
                building.set(key,task)
                if (!warm) pending.add(task)
            } else pipelines.set(key,device.createRenderPipeline(spec))
        }
        if (!pass) return
        pass.setPipeline(pipelines.get(key))
        plan(vs,fs).bind(pass,resources,face)
    }
    function surfacePass(pass,resources,face,kind,cull,blend,id,warm=false) {
        const shadow = face>=0
        const vs = shadow?["shadow","shadow_instanced","shadow_skinned"][kind]:["surface","instanced","skinned"][kind]
        use(pass,vs+".vert",shadow?null:variant("surface",id),[vertex,order,skin].slice(0,kind+1),
            formats,resources,face,shadow?0:cull,shadow?0:blend,warm)
    }
    function prepare(p,n) {
        if (!frame) return false
        const ways = words(p,n*4)
        for (let i=0;i<ways.length;i+=4) {
            const id=ways[i], kind=ways[i+1], cull=ways[i+2], blend=ways[i+3]
            if (kind>=3) {
                if (kind>4 || id>=8 || cull || blend) return false
            } else if (id>=128 || cull>1 || blend>1 || (kind && !meshes)) return false
        }
        for (let i=0;i<ways.length;i+=4) {
            const id=ways[i], kind=ways[i+1]
            if (kind>=3) {
                use(null,"post.vert",variant(kind===3?"post":"polish",id),[],
                    [kind===3?posted.texture.format:format],null,-1,0,0,true)
            } else {
                surfacePass(null,null,-1,kind,ways[i+2],ways[i+3],id,true)
                surfacePass(null,null,0,kind,0,0,0,true)
            }
        }
        preparation = [...building.keys()]
        return true
    }
    function geometry(pass,face=-1) {
        const shadow = face>=0, bit=1<<face
        const resources = [[resource(instances),resource(joints)],[resource(shadow?faces[face]:frame)]]
        if (!shadow) {
            resources.push(sampled([arrays[0],arrays[1],atlas,arrays[2],...extras.slice(0,7),comparison],tables,12),[resource(frame)])
        }
        function draw(kind,cull=0,blend=0,id=0) {
            surfacePass(pass,resources,face,kind,cull,blend,replacements.get(id) ?? id)
        }
        function ranges(begin,end) {
            pass?.setVertexBuffer(0,vertices)
            pass?.setIndexBuffer(indices,"uint32")
            const list = shadow?casters:spans
            for (let i=begin;i<end;i+=shadow?3:5) {
                if (shadow && !(list[i+2]&bit)) continue
                if (shadow) draw(0)
                else draw(0,list[i+2],list[i+3],list[i+4])
                pass?.drawIndexed(list[i+1],1,list[i])
            }
        }
        function placed(begin,end) {
            if (begin===end) return
            pass?.setVertexBuffer(0,models)
            pass?.setVertexBuffer(1,ids)
            pass?.setVertexBuffer(2,skins)
            pass?.setIndexBuffer(elements,"uint32")
            for (let i=begin;i<end;) {
                if (shadow && !(casting[i*2+1]&bit)) { i++; continue }
                const mesh = meshIDs[shadow?casting[i*2]:visible[i]]
                const m = mesh*8
                let next = i+1
                while (!shadow && next<end && meshIDs[visible[next]]===mesh) next++
                draw(meshes[m+4]?2:1,meshes[m+5],meshes[m+6],meshes[m+7])
                pass?.drawIndexed(meshes[m+1],next-i,meshes[m],meshes[m+2],shadow?visible.length+i:i)
                i=next
            }
        }
        if (shadow) {
            ranges(0,casters.length)
            placed(0,casting.length/2)
        } else {
            let i=0,j=0
            while (i<spans.length && !spans[i+3]) i+=5
            while (j<visible.length && !meshes[meshIDs[visible[j]]*8+6]) j++
            ranges(0,i)
            placed(0,j)
            ranges(i,spans.length)
            placed(j,visible.length)
        }
    }
    function render(withDepth,p,n) {
        if (!withDepth || n || !vertices || !arrays || !instances || !tables || !extras) return false
        // Warm every variant needed by this draw list off the GPU process's
        // main thread. Never present a frame with a substitute pipeline.
        geometry(null,0)
        if (casting.length || casters.length) {
            for (let face=1;face<6;face++) geometry(null,face)
        }
        geometry(null)
        use(null,"post.vert","prefilter.frag",[],["rgba16float"])
        use(null,"post.vert",variant("post",finish),[],[posted.texture.format])
        use(null,"post.vert",variant("polish",last),[],[format])
        if (hudCount) use(null,"overlay.vert","overlay.frag",[overlay],[format],null,-1,0,1)
        if (!pending.size) submit()
        return true
    }
    async function present(overlap=false) {
        if (pending.size) {
            await Promise.all(pending)
            pending.clear()
            submit()
        }
        // Allow the CPU to encode the next frame while this one runs, but
        // keep the queue bounded when rendering falls behind input.
        const done = queue.onSubmittedWorkDone()
        await (overlap && previous ? previous : done)
        previous = done
    }
    function submit() {
        const encoder = device.createCommandEncoder()
        if (visible.length) queue.writeBuffer(ids,0,visible)
        if (casting.length) queue.writeBuffer(ids,visible.length*4,casting.filter((_,i)=>!(i%2)))
        const shadows = encoder.beginRenderPass({colorAttachments:[],depthStencilAttachment:depth(atlas.view)})
        for (let i=0;i<6;i++) {
            const cell = [(i%3)*shadowSize,Math.floor(i/3)*shadowSize,shadowSize,shadowSize]
            shadows.setViewport(...cell,0,1)
            shadows.setScissorRect(...cell)
            geometry(shadows,i)
        }
        shadows.end()
        dispatch(encoder,0)
        const main = encoder.beginRenderPass({colorAttachments:scene,depthStencilAttachment:depth(z.view)})
        geometry(main)
        main.end()
        dispatch(encoder,1)
        function full(name,view,format,resources) {
            const pass = encoder.beginRenderPass({colorAttachments:[clear(view)]})
            use(pass,"post.vert",name,[],[format],[[],[],resources,[resource(frame),resource(polish)]])
            pass.draw(3)
            pass.end()
        }
        full("prefilter.frag",pyramid.texture.createView({mipLevelCount:1}),"rgba16float",sampled(resolved))
        image.mips(encoder,pyramid,0)
        full(variant("post",finish),posted.view,posted.texture.format,
            sampled([...resolved,pyramid,null,...extras.slice(0,8)],tables,12))
        const out = context.getCurrentTexture().createView()
        full(variant("polish",last),out,format,sampled([posted,resolved[1]]))
        if (hudCount) {
            const pass = encoder.beginRenderPass({colorAttachments:[{view:out,loadOp:"load",storeOp:"store"}]})
            use(pass,"overlay.vert","overlay.frag",[overlay],[format],[[],[resource(screen)],sampled([sheets])],-1,0,1)
            pass?.setVertexBuffer(0,hud)
            pass.draw(hudCount)
            pass.end()
        }
        queue.submit([encoder.finish()])
        return true
    }
    function update(first,p,n) {
        const data = words(p,n*18)
        for (let i=0;i<n;i++) meshIDs[first+i] = data[18*i+16]
        return upload(instances,first*72,p,n*72)
    }
    const table = (i,first,p,n)=>upload(tables[i],first*4,p,n*4)
    return {
        present,
        gpu_prepare:prepare,
        gpu_prepared() {
            if (!preparation.length) return 1
            let remaining = 0
            for (const key of preparation) if (building.has(key)) remaining++
            return 1-remaining/preparation.length
        },
        gpu_surface_layers:open,
        gpu_layer:(i,z,p,n)=>arrays[i].upload(z,bytes(p,n)),
        gpu_vertex_room(n) { vertexRoom=Number(n); return true },
        gpu_upload_shared(p,n,q,m) {
            vertices=buffer(vertexRoom*64,usage.VERTEX)
            indices=copy(q,m*4,usage.INDEX)
            corners=words(q,m).slice()
            return upload(vertices,0,p,n*4)
        },
        gpu_meshes(mp,mn,vp,vn,ip,count,sp,sn,capacity,bones) {
            meshes=words(mp,mn*8).slice()
            models=copy(vp,vn*4,usage.VERTEX)
            elements=copy(ip,count*4,usage.INDEX)
            skins=copy(sp,sn*12,usage.VERTEX)
            instances=buffer(capacity*72,usage.STORAGE)
            joints=buffer(bones*48,usage.STORAGE)
            ids=buffer(capacity*8,usage.VERTEX)
            meshIDs=new Uint32Array(capacity)
            return true
        },
        gpu_instances:(p,n)=>update(0,p,n),
        gpu_patch_instances:update,
        gpu_patch(first,p,n) {
            if (!corners || first%3 || !n || n%48 || first+n/16>corners.length) return false
            for (let i=1;i<n/16;i++) if (corners[first+i]!==corners[first]+i) return false
            return upload(vertices,corners[first]*64,p,n*4)
        },
        gpu_joints:(first,p,n)=>upload(joints,first*48,p,n*4),
        gpu_visible(p,n) { visible=words(p,n).slice(); return true },
        gpu_visible_casters(p,n) { casting=words(p,n*2).slice(); return true },
        gpu_spans(p,n) { spans=words(p,n*5).slice(); return true },
        gpu_casters(p,n) { casters=words(p,n*3).slice(); return true },
        gpu_params(p,n) {
            for (const block of [frame,...faces]) upload(block,0,p,n*4)
            return true
        },
        gpu_shade(id) { replacements.set(0,id); return true },
        gpu_stand_in(id,other) { replacements.set(id,other); return true },
        gpu_tables(p,n) { tables=Array.from(words(p,n),size=>buffer(size*4,usage.STORAGE)); return true },
        gpu_table:table,gpu_table_words:table,
        gpu_textures(p,n) { extras=Array.from({length:n},(_,i)=>image.load(words(p+i*40,10))); return true },
        gpu_texture_layer:(i,z,p,n)=>extras[i].upload(z,bytes(p,n)),
        gpu_pass:compute,
        gpu_pass_params:(i,p,n)=>upload(passes[i].own,0,p,n*4),
        gpu_run(i) { passes[i].run=true; return true },
        gpu_finish_with(id) { finish=id; return true },
        gpu_polish_with(id,p,n) { last=id; return upload(polish,0,p,n*4) },
        gpu_overlay_sheets(p,count,capacity) {
            sheets=image.load([...words(p,2),count,1,0,1,0,1,0])
            hud=buffer(Number(capacity)*36,usage.VERTEX)
            return true
        },
        gpu_overlay_sheet:(i,p,n)=>sheets.upload(i,bytes(p,n)),
        gpu_overlay(p,n) { hudCount=n; return !!sheets && upload(hud,0,p,n*36) },
        gpu_loading_frame:()=>true,
        gpu_frame:render
    }
}
