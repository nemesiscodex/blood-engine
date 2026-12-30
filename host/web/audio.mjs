// Schedule 48 kHz interleaved signed PCM from the simulation in tick order.
// Browsers only permit opening the device from a user gesture.
export function output(signal) {
    let context, next=0
    function enable() {
        context ??= new AudioContext()
        if (context.state==="suspended") context.resume()
    }
    for (const event of ["keydown","pointerdown"]) window.addEventListener(event,enable,{signal})
    signal.addEventListener("abort",()=>context?.close(),{once:true})
    return blocks=>{
        if (context?.state!=="running" || !blocks.length) return
        const length=blocks.reduce((n,b)=>n+b.byteLength/4,0)
        const audio=context.createBuffer(2,length,48000)
        const left=audio.getChannelData(0),right=audio.getChannelData(1)
        let frame=0
        for (const block of blocks) {
            const samples=new Int16Array(block)
            for (let i=0;i<samples.length;i+=2) {
                left[frame]=samples[i]/32768
                right[frame++]=samples[i+1]/32768
            }
        }
        const source=context.createBufferSource()
        source.buffer=audio
        source.connect(context.destination)
        if (next<context.currentTime) next=context.currentTime+.06
        source.start(next)
        next+=audio.duration
    }
}
