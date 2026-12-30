import assert from "node:assert/strict"
import { execFileSync } from "node:child_process"
import { readFileSync, mkdirSync } from "node:fs"
import { translate } from "./translate.mjs"
import { constants } from "./constants.mjs"
import { programs } from "./programs.mjs"

const out="target/web-test"
mkdirSync(out,{recursive:true})
function compile(code) {
    const file=out+"/test.frag.spv"
    execFileSync("glslc",["-O","-fshader-stage=frag","-","-o",file],{input:"#version 450\n"+code})
    translate(file,out)
    return readFileSync(out+"/test.frag.wgsl","utf8")
}
const code=compile(`
    layout(set=2,binding=2) uniform sampler2D raw;
    layout(location=0) out vec4 color;
    void main() {
        color=textureGather(raw,gl_FragCoord.xy);
        gl_SampleMask[0]=findLSB(floatBitsToUint(color.x));
    }`)
assert.match(code,/@builtin\(sample_mask\)/)
assert.match(code,/firstTrailingBit/)
assert.match(code,/@binding\(34\)/)
let groups
const device={
    createShaderModule({code}) {
        assert.match(code,/texture_depth_2d/)
        assert.doesNotMatch(code,/textureGather\(0,/)
    },
    createBindGroupLayout:({entries})=>entries,
    createPipelineLayout({bindGroupLayouts}) { groups=bindGroupLayouts },
    createBindGroup:({entries})=>entries
}
const program=programs(device,()=>code)(null,"surface.frag")
assert.equal(groups[2].find(x=>x.binding===34).sampler.type,"non-filtering")
assert.equal(groups[2].find(x=>x.binding===2).texture.sampleType,"depth")
assert.throws(()=>program.bind({},[]),/missing group 2/)
const valid=[]
valid[2]={2:{},34:{}}
let count=0
program.bind({setBindGroup(){count++}},valid)
assert.equal(count,3)
assert.throws(()=>compile(`
    layout(set=0,binding=32) uniform sampler2D picture;
    layout(location=0) out vec4 color;
    void main() { color=texture(picture,gl_FragCoord.xy); }`),/outside the GPU host range/)
const values = Array.from({length:16},(_,i)=>"vec3<f32>("+i+"f, -1f, 2f)").join(", ")
const source = `fn read(i:u32)->vec3<f32> {
    var local: array<vec3<f32>, 16>;
    local = array<vec3<f32>, 16>(${values});
    return local[i];
}`
const packed = constants(source,2)
assert.match(packed.code,/hostTables.table0\[i\]/)
assert.equal(packed.data.length,64)
assert.deepEqual([...new Float32Array(packed.data.buffer).slice(4,8)],[1,-1,2,0])
// A short table of padded structs can be hundreds of bytes per invocation.
const rows=Array.from({length:14},(_,i)=>"type_0(vec3<f32>("+i+"f, 1f, 2f), 3f, 4f)").join(", ")
const records=constants(`struct type_0 {
    a: vec3<f32>,
    b: f32,
    c: f32,
}
fn lookup(i:u32)->f32 {
    var local: array<type_0, 14>;
    local = array<type_0, 14>(${rows});
    return local[i].c;
}`,0)
assert.match(records.code,/hostTables.table0\[i\]\.c/)
assert.deepEqual([...new Float32Array(records.data.buffer).slice(-8)],[13,1,2,3,4,0,0,0])
const mutable = source.replace("return local","local[i] = vec3<f32>(); return local")
assert.equal(constants(mutable,2).code,mutable)
console.log("Web shader translation and binding checks passed")
