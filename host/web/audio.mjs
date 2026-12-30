// The simulation delivers bursts of 48 kHz stereo PCM. Let the audio device
// pull a continuous stream, independent of page callbacks and frame times.
const rate=48000
const lead=rate/10
const fade=128

if (typeof AudioWorkletProcessor!=="undefined") {
    registerProcessor("blood-pcm",class extends AudioWorkletProcessor {
        constructor() {
            super()
            this.queue=[]
            this.frames=0
            this.offset=0
            this.wait=0
            this.playing=false
            this.gain=0
            this.port.onmessage=({data})=>{
                for (const block of data) {
                    if (!block.byteLength || block.byteLength%4) continue
                    const samples=new Int16Array(block)
                    this.queue.push(samples)
                    this.frames+=samples.length/2
                    // Bound latency if the device stalls while the simulation runs.
                    while (this.frames>rate/2 && this.queue.length>1) {
                        this.frames-=(this.queue.shift().length-this.offset)/2
                        this.offset=this.gain=0
                    }
                }
            }
        }

        process(inputs,outputs) {
            const [left,right]=outputs[0]
            if (!this.frames) return true
            if (!this.playing) {
                // Even a single short sound must eventually play.
                this.wait+=left.length
                if (this.frames<lead && this.wait<lead) return true
                this.playing=true
                this.wait=0
            }
            for (let i=0;i<left.length && this.frames;i++) {
                const block=this.queue[0]
                this.gain=Math.min(1,this.gain+1/fade,(this.frames-1)/fade)
                left[i]=block[this.offset++]*this.gain/32768
                right[i]=block[this.offset++]*this.gain/32768
                if (this.offset===block.length) {
                    this.queue.shift()
                    this.offset=0
                }
                this.frames--
            }
            if (!this.frames) this.playing=false
            return true
        }
    })
}

export function output(signal) {
    let context,node
    const pending=[]
    function enable() {
        if (!context) {
            context=new AudioContext({sampleRate:rate})
            context.audioWorklet.addModule(import.meta.url).then(()=>{
                if (signal.aborted) return
                node=new AudioWorkletNode(context,"blood-pcm",{numberOfInputs:0,outputChannelCount:[2]})
                node.connect(context.destination)
                if (pending.length) node.port.postMessage(pending.splice(0))
            }).catch(error=>console.error("Audio output failed",error))
        }
        if (context.state==="suspended") context.resume()
    }
    for (const event of ["keydown","pointerdown"]) window.addEventListener(event,enable,{signal})
    signal.addEventListener("abort",()=>context?.close(),{once:true})
    return blocks=>{
        if (!context || !blocks.length) return
        if (!node) {
            pending.push(...blocks)
            if (pending.length>6) pending.splice(0,pending.length-6)
        } else if (context.state==="running") node.port.postMessage(blocks)
    }
}
