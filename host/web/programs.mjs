import { constants } from "./constants.mjs"

// Naga's WGSL declarations retain the host's set and binding numbers.
// Use explicit layouts because a sampler can survive translation unused.
export function programs(device, source) {
    const modules = new Map()
    const layouts = new Map()
    function module(name,depthSlot) {
        const key = name+":"+depthSlot
        if (modules.has(key)) return modules.get(key)
        let code = source(name)
        if (!code) throw Error("Missing shader " + name)
        if (name.endsWith(".frag")) code = "diagnostic(off, derivative_uniformity);\n"+code
        // A native D16 atlas is read both as a raw gather and with comparison.
        const surface = /^surface(_\d+)?\.frag$/.test(name)
        if (surface || depthSlot >= 0) {
            const [g,b] = surface ? [2,2] : [0,depthSlot]
            const mask = code.match(new RegExp("@group\\("+g+"\\) @binding\\("+b+"\\)\\s+var (\\w+): texture_2d<f32>;"))
            if (mask) {
                code = code.replace(mask[0], mask[0].replace("texture_2d<f32>", "texture_depth_2d"))
                    .replaceAll("textureGather(0, " + mask[1] + ",", "textureGather(" + mask[1] + ",")
            }
        }
        const packed = constants(code,name.endsWith(".frag")?2:0)
        code = packed.code
        let table
        if (packed.data) {
            const buffer = device.createBuffer({size:packed.data.byteLength,usage:GPUBufferUsage.STORAGE|GPUBufferUsage.COPY_DST})
            device.queue.writeBuffer(buffer,0,packed.data)
            table = {buffer}
        }
        const bindings = []
        const decl = /@group\((\d+)\) @binding\((\d+)\)\s+var(?:<([^>]+)>)? \w+: (.+);/g
        for (const [,g,b,space,type] of code.matchAll(decl)) {
            let resource
            if (space) resource = { buffer:{type:space === "uniform" ? "uniform" : "read-only-storage"} }
            else if (type.startsWith("sampler")) {
                const raw = surface ? +g===2 && +b===34 : depthSlot>=0 && +g===0 && +b===depthSlot+32
                resource = {sampler:{type:raw?"non-filtering":type==="sampler"?"filtering":"comparison"}}
            }
            else {
                const viewDimension = type.split("<")[0].replace(/^texture_(depth_|storage_)?/,"").replace("_","-")
                if (type.startsWith("texture_storage_")) {
                    resource = { storageTexture:{viewDimension, format:type.split("<")[1].split(",")[0],access:"write-only"} }
                } else resource = { texture:{viewDimension, sampleType:type.startsWith("texture_depth")?"depth":"float"} }
            }
            bindings.push({group:+g,binding:+b, ...resource})
        }
        const shader = device.createShaderModule({label:name,code})
        const result = {shader, bindings, table}
        modules.set(key,result)
        return result
    }

    function plan(vertex,fragment,compute,depthSlot=-1) {
        const key = [vertex,fragment,compute,depthSlot].join(":")
        if (layouts.has(key)) return layouts.get(key)
        const groups = [], tables=[]
        for (const [name,visibility] of [[vertex,1],[fragment,2],[compute,4]]) {
            if (!name) continue
            const stage = module(name,depthSlot)
            for (const {group,...entry} of stage.bindings) {
                if (stage.table && entry.binding===31) tables[group]=stage.table
                while (groups.length <= group) groups.push([])
                groups[group].push({visibility,...entry})
            }
        }
        const bindGroupLayouts = groups.map(entries => device.createBindGroupLayout({entries}))
        const layout = device.createPipelineLayout({bindGroupLayouts})
        const cache = new Map()
        function bind(pass,resources,index=0) {
            let sets = cache.get(index)
            if (!sets) {
                sets = groups.map((entries,i) => device.createBindGroup({
                    label:key+" group "+i, layout:bindGroupLayouts[i],
                    entries:entries.map(({binding}) => {
                        const resource = binding===31 && tables[i] ? tables[i] : resources[i]?.[binding]
                        if (!resource) throw Error(key+" missing group "+i+" binding "+binding)
                        return {binding,resource}
                    })
                }))
                cache.set(index,sets)
            }
            sets.forEach((set,i) => pass.setBindGroup(i,set))
        }
        const stages = {layout}
        for (const [stage,name] of Object.entries({vertex,fragment,compute})) {
            if (name) stages[stage] = {module:module(name,depthSlot).shader,entryPoint:"main"}
        }
        const result = {stages,bind}
        layouts.set(key,result)
        return result
    }
    return plan
}
