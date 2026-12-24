/* Each ring follows a known cue in the bundled recording. No Web Audio API
   or synthesized audio. The player, not the timer, supplies the clock. */
const canvas = document.querySelector("#scope");
const ctx = canvas.getContext("2d");
const track = document.getElementById("track");
const toggle = document.getElementById("toggle");
const state = document.getElementById("state");
let night = true, scheduled = 0, playing = false;

function circle(x,y,r,ink,solid) {
    ctx.beginPath();
    ctx.arc(x,y,r,0,Math.PI*2);
    if(solid) {ctx.fillStyle=ink;ctx.fill();}
    else {ctx.strokeStyle=ink;ctx.stroke();}
}
function draw() {
    const time=track.currentTime, t=Math.min(1,time/6);
    const bg=night?"#102f3b":"#fae7dd",fg=night?"#e7f9fa":"#45243a";
    const accent=night?"#68efd0":"#d64264",dim=night?"#335363":"#debcb4";
    const warm=night?"#f8c884":"#835489";
    ctx.fillStyle=bg;ctx.fillRect(0,0,448,254);
    ctx.font="bold 14px sans-serif";ctx.textAlign="left";ctx.fillStyle=fg;
    ctx.fillText("STEREO",21,35);
    ctx.textAlign="right";ctx.fillText(time.toFixed(2)+" s",427,35);
    ctx.lineWidth=1.5;ctx.strokeStyle=dim;
    ctx.beginPath();ctx.moveTo(84,122);ctx.lineTo(364,122);ctx.stroke();
    for(const [label,x,start,color] of [["L",84,.66,accent],["C",224,4.46,warm],["R",364,2.62,accent]]) {
        const dt=time-start, pulse=dt<0?0:Math.max(0,1-dt);
        ctx.save();ctx.translate(x,122);
        circle(0,0,54,dim,false);
        circle(0,0,36+pulse*10,dt>=0?color:dim,false);
        circle(0,0,25+pulse*5,dt>=0?color:bg,true);
        ctx.fillStyle=dt>=0?bg:fg;ctx.font="bold 19px sans-serif";ctx.textAlign="center";
        ctx.fillText(label,0,9);ctx.restore();
    }
    ctx.fillStyle=dim;ctx.fillRect(23,212,402,4);
    ctx.fillStyle=accent;ctx.fillRect(23,212,402*t,4);
    for(const start of [.66,2.62,4.46])
        circle(23+67*start,214,5,start<=time?accent:warm,true);
    circle(23+402*t,214,6,fg,true);
}
function frame() {
    scheduled=0;
    draw();
    if(playing) scheduled=requestAnimationFrame(frame);
}
toggle.onclick=()=>track.paused?track.play():track.pause();
document.getElementById("theme").onclick=()=>{night=!night;draw();};
track.onplay=()=>{
    playing=true;
    toggle.textContent="Pause";
    if(!scheduled) frame();
};
track.ontimeupdate=()=>{
    const t=track.currentTime;
    state.textContent=t<.66?"Get ready":t<2.62?"01   Left":t<4.46?"02   Right":"03   Center";
};
track.onpause=()=>{playing=false;toggle.textContent="Resume";state.textContent="Paused";draw();};
track.onended=()=>{playing=false;toggle.textContent="Replay";state.textContent="Finished";draw();};
draw();
