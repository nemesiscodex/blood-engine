import assert from "node:assert/strict"

globalThis.AudioWorkletProcessor=class { port={} }
let Player
globalThis.registerProcessor=(name,processor)=>{
    assert.equal(name,"blood-pcm")
    Player=processor
}
await import("./audio.mjs")
const player=new Player()
function send(count,frames=800) {
    const data=Array.from({length:count},()=>{
        const block=new Int16Array(frames*2)
        for (let i=0;i<frames;i++) {
            block[2*i]=16384
            block[2*i+1]=-8192
        }
        return block.buffer
    })
    player.port.onmessage({data})
}
function pull() {
    const left=new Float32Array(128), right=new Float32Array(128)
    assert(player.process([],[[left,right]]))
    for (let i=0;i<128;i++) assert(right[i]===-left[i]/2)
    return left
}
function silence() { assert(pull().every(x=>x===0)) }
silence()
send(1)
silence()
send(5)
const start=pull()
assert(start[0]>0 && start[0]<.01)
assert.equal(start[127],.5)
// Alternate short and long frame intervals. Device callbacks straddle blocks.
for (let i=0;i<16;i++) {
    if (i%2===0) send(4)
    for (let j=0;j<(i%2===0?19:6);j++) assert(pull().every(x=>x===.5))
}
for (let i=0;i<35;i++) pull()
const tail=pull()
assert(tail[0]>tail[127] && tail[127]>0)
assert.equal(pull()[0],.5*63/128)
silence()
// A short, isolated clip plays after the bounded wait and ends at zero.
send(1,256)
for (let i=0;i<37;i++) silence()
assert.equal(pull()[127],.5)
assert.equal(pull()[127],0)
silence()
console.log("Web PCM continuity and recovery checks passed")
