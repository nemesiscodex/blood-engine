// Offline conversion of the same SPIR-V modules used by the native host.
import { execFileSync } from "node:child_process"
import { readFileSync, writeFileSync, mkdirSync, rmSync, mkdtempSync, renameSync } from "node:fs"
import { join, basename } from "node:path"
import { pathToFileURL } from "node:url"

// spirv-opt gives a new sampler the texture's original binding. Reserve a
// second range so a shader optimized down to one texture keeps its slot.
export const samplerBase = 32

function separateBindings(bytes) {
    const words = new Uint32Array(bytes.buffer, bytes.byteOffset, bytes.byteLength / 4)
    const samplerTypes = new Set(), samplers = new Set(), bindings = []
    let glsl
    const chunks = []
    let start = 0
    for (let i = 5; i < words.length;) {
        const op = words[i] & 65535, length = words[i] >>> 16
        if (!length || i + length > words.length) throw Error("Invalid SPIR-V instruction")
        if (op === 11 && bytes.toString("ascii", (i+2)*4, (i+length)*4).startsWith("GLSL.std.450\0")) glsl = words[i+1]
        if (op === 26) samplerTypes.add(words[i+1]) // OpTypeSampler
        if (op === 32 && samplerTypes.has(words[i+3])) samplerTypes.add(words[i+1]) // OpTypePointer
        if (op === 59 && samplerTypes.has(words[i+1])) samplers.add(words[i+2]) // OpVariable
        if (op === 71 && words[i+2] === 33) bindings.push(i) // OpDecorate Binding
        // GLSL FindILsb always returns a signed value. WGSL firstTrailingBit
        // inherits the argument's signedness. Reinterpret the same bits first.
        if (op === 12 && words[i+3] === glsl && words[i+4] === 73) {
            const id = words[3]++
            const cast = new Uint32Array([(4 << 16) | 124, words[i+1], id, words[i+5]])
            chunks.push(bytes.subarray(start, i*4), Buffer.from(cast.buffer))
            words[i+5] = id
            start = i*4
        }
        i += length
    }
    for (const i of bindings) {
        if (words[i+3] >= samplerBase-1) throw Error("Binding outside the GPU host range")
        if (samplers.has(words[i+1])) words[i+3] += samplerBase
    }
    return Buffer.concat([...chunks, bytes.subarray(start)])
}

// SPIR-V declares a one-word SampleMask array. Naga 31 initializes that
// array with a scalar. Lower the constant index and restore the WGSL builtin
// at the entry point, preserving signed arithmetic inside the shader.
function lowerMask(file) {
    const bytes = readFileSync(file)
    const words = new Uint32Array(bytes.buffer,bytes.byteOffset,bytes.length/4)
    let mask = false
    for (let i=5;i<words.length;i+=words[i]>>>16) {
        if ((words[i]&65535)===71 && words[i+2]===11 && words[i+3]===20) mask = true
    }
    if (!mask) return false
    let asm = execFileSync("spirv-dis",[file],{encoding:"utf8",maxBuffer:64<<20})
    if (!asm.includes("OpDecorate %gl_SampleMask BuiltIn SampleMask") || asm.includes("Location 30\n")) {
        throw Error("Unsupported sample mask layout")
    }
    asm = asm.replace("BuiltIn SampleMask","Location 30")
        .replace(/%gl_SampleMask = OpVariable .* Output\n/,"")
        .replace("%_ptr_Output_int = OpTypePointer Output %int","$&\n%gl_SampleMask = OpVariable %_ptr_Output_int Output")
    for (const [line,id] of asm.matchAll(/(%\w+) = OpAccessChain %_ptr_Output_int %gl_SampleMask %int_0\n/g)) {
        asm = asm.replace(line,"").replaceAll("OpStore "+id+" ","OpStore %gl_SampleMask ")
    }
    execFileSync("spirv-as",["--target-env","spv1.0","-o",file],{input:asm})
    return true
}

function restoreMask(code) {
    const field = code.match(/@location\(30\) member_(\d+): i32,/)
    if (!field) throw Error("Missing output coverage mask")
    return code.replace(field[0],"@builtin(sample_mask) member_"+field[1]+": u32,")
        .replace(/return FragmentOutput\(([^()]+)\);/,(_,values)=>{
            const args = values.split(", ")
            args[field[1]] = "bitcast<u32>("+args[field[1]]+")"
            return "return FragmentOutput("+args.join(", ")+");"
        })
}

export function translate(input, out) {
    mkdirSync(out, {recursive:true})
    const work = mkdtempSync(join(out, ".shader-"))
    const split = join(work, "split.spv")
    const result = join(work, "shader.wgsl")
    try {
        execFileSync("spirv-opt", ["--split-combined-image-sampler", input, "-o", split])
        writeFileSync(split, separateBindings(readFileSync(split)))
        const mask = lowerMask(split)
        execFileSync("spirv-val", [split])
        execFileSync(process.env.NAGA || "naga", ["--keep-coordinate-space", split, result])
        if (!readFileSync(result, "utf8").includes("fn main(")) throw Error("Missing main in " + input)
        if (mask) writeFileSync(result,restoreMask(readFileSync(result,"utf8")))
        renameSync(result, join(out, basename(input, ".spv") + ".wgsl"))
    } finally {
        rmSync(work, {recursive:true, force:true})
    }
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
    const [out, ...shaders] = process.argv.slice(2)
    if (!shaders.length) throw Error("usage: node translate.mjs OUT SHADER.spv ...")
    for (const shader of shaders) translate(shader, out)
}
