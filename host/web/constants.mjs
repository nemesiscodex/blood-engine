// Some SPIR-V front ends copy a whole literal table into function memory
// before each dynamic subscript. Store immutable tables once per pipeline.
// Restrict this to Naga's single-function, literal-only array temporaries.
function shape(code,type) {
    if (/^[fiu]32$/.test(type)) return [1]
    const vector = type.match(/^vec([234])<[fiu]32>$/)
    if (vector) return [+vector[1]]
    if (!/^type_\d+$/.test(type)) return
    const body = code.split("struct "+type+" {")[1]?.split("}")[0]
    if (!body) return
    const fields = body.trim().split("\n").map(line=>line.match(/^\s*\w+: (?:vec([234])<[fiu]32>|[fiu]32),$/))
    if (fields.every(Boolean)) return fields.map(field=>+(field[1] || 1))
}

function pack(code,type,length,expression) {
    const fields=shape(code,type)
    if (!fields) return
    const numbers = expression.replace(/(?:type_\d+|vec[234]<[fiu]32>)\(/g,"").replaceAll(")","").split(", ")
    if (numbers.length!==length*fields.reduce((a,b)=>a+b,0)) return
    let size=0,align=1
    const offsets=fields.map(width=>{
        const boundary=width===3?4:width
        align=Math.max(align,boundary)
        const start=Math.ceil(size/boundary)*boundary
        size=start+width
        return start
    })
    size=Math.ceil(size/align)*align
    const values=new Uint32Array(length*size)
    const floats=new Float32Array(values.buffer)
    let i=0
    for (let row=0;row<length;row++) for (const [index,width] of fields.entries()) {
        let offset=size*row+offsets[index]
        for (let col=0;col<width;col++) {
            const token=numbers[i++]
            if (!/^-?[\d.]+(?:e[+-]?\d+)?[fiu]$/.test(token)) return
            const value=Number(token.slice(0,-1))
            if (!Number.isFinite(value)) return
            if (token.endsWith("f")) floats[offset]=value
            else values[offset]=value
            offset++
        }
    }
    return values
}

export function constants(code,group) {
    const stores = new Map()
    const assignment = /^ +(\w+) = (array<([\w<>]+), (\d+)>)\((.+)\);$/gm
    for (const match of code.matchAll(assignment)) {
        const [,name,,type,count,args]=match
        if (+count<16) continue
        const entry=stores.get(name)
        if (entry && entry[5]!==args) stores.set(name,[])
        else stores.set(name,match)
    }
    const fields=[],chunks=[],used=new Map()
    let size=0
    for (const [name,match] of stores) {
        if (!match.length) continue
        const [, ,array,type,count,args]=match
        const declaration="var "+name+": "+array+";"
        if (code.split(declaration).length!==2) continue
        const without=code.replace(declaration,"").replaceAll(match[0].trim(),"")
        const references=Array.from(without.matchAll(new RegExp("\\b"+name+"\\b([^;\\n]*)","g")))
        if (!references.length || !references.every(r=>/^\[[^\]]+\]/.test(r[1]) && !/^\[[^\]]+\]\s*=([^=]|$)/.test(r[1]))) continue
        const key=array+args
        let field=used.get(key)
        if (!field) {
            const data=pack(code,type,+count,args)
            if (!data) continue
            field="table"+fields.length
            used.set(key,field)
            fields.push("    @align(16) "+field+": "+array+",")
            chunks.push([size,data])
            size+=Math.ceil(data.length/4)*4
        }
        code=without.replace(new RegExp("\\b"+name+"\\b","g"),"hostTables."+field)
    }
    if (!size) return {code}
    const data=new Uint32Array(size)
    for (const [offset,values] of chunks) data.set(values,offset)
    const tables = "\nstruct HostTables {\n"+fields.join("\n")+"\n}\n@group("+group+") @binding(31)\nvar<storage, read> hostTables: HostTables;\n"
    return {code:code+tables,data}
}
