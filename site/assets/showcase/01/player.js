'use strict'
function mountSounds(view,tracks,previous={}){
const host=view.host
const en=document.documentElement.lang==='en'
const events=new AbortController()
const options={signal:events.signal}
const localize=(zh,eng)=>en?eng:zh
const assets='/assets/showcase/01/'
const english={
 skywire:['Vibrato and stereo echoes','Make a 123 BPM lead from scratch in ErraSynth. Glide between notes and introduce vibrato late in held notes. Use Macro 1 for brightness and alternating echoes.','Keep the glide but soften the lead. Bring out the vibrato at the end of long notes and let echoes alternate left and right in the gaps.'],
 afterglow:['The rhythm of the chords','Make a wide Future Bass chord preset in ErraSynth at 144 BPM. Pulse once per beat, doubling the rate with Macro 1.','Keep the width. Pulse twice per beat when I hold a chord, with a cleaner gap between pulses to leave room for a kick.'],
 'low-tide':['The attack as chords change','Build an 84 BPM pad from scratch in ErraSynth. Fade in slowly and let the high notes drift from side to side. Use Macro 1 to brighten the sound and widen the reverb.','Bring in each new chord sooner. Keep the low end clear and let the high notes emerge slowly and drift across the stereo field.'],
 porcelain:['Soft vs hard keystrokes','Make a glassy keys patch in ErraSynth for 104 BPM. Give it a crisp attack with alternating echoes. Use Macro 1 to extend the decay and bring out the echoes.','Keep the glassy attack. I want a round sound when I play softly, a bright strike when I hit hard and less echo.'],
 rift:['The pulse of a held note','Design a Neuro Bass patch from scratch in ErraSynth for 146 BPM. Keep the sub steady while the upper harmonics pulse. Use Macro 1 to add grit and distortion.','Keep the sub intact. Give each beat a short growl followed by a softer reply on the offbeat.'],
 ferrite:['The strike and metallic ring','Create a Metal Bass patch from scratch in ErraSynth for 136 BPM. Make each short note hit like metal and decay quickly. Use Macro 1 to extend the ringing tail.','Give the attack a harder steel-plate impact. Let the ring linger a little longer while keeping fast notes distinct.']
}
const terms={'合唱':'Chorus','失真':'Distortion','移相':'Phaser','镶边':'Flanger','均衡':'EQ','延迟':'Delay','混响':'Reverb','滤波器 1':'Filter 1','直接输出':'Direct','FM 调制源':'FM source'}
for(const t of tracks){
 const stem=assets+t.id
 t.mid=stem+'.mid'
 if(en){
  t.focus=english[t.id][0]
  t.conditions=t.conditions.replace('个音符','notes').replace('音高','notes').replace('力度','velocity').replace('留尾','tail').replace('秒','s')
 }
 t.ab.forEach((v,i)=>{
  const key=stem+(i?'-b':'-a')
  v.pre=key+'.errasynth'
  v.audio=key+'.wav'
  v.preview=key+'.ogg'
  const raw=Uint8Array.from(atob(v.ridges),c=>c.charCodeAt(0))
  v.ridges=Array.from({length:64},(_,k)=>raw.subarray(k*160,k*160+160))
  if(en){
   v.brief=english[t.id][i+1]
   v.fx.forEach(f=>f[0]=terms[f[0]]||f[0])
   v.osc.forEach(o=>o.dest=terms[o.dest]||o.dest)
  }
 })
}

const $=id=>view.getElementById(id), dl='<svg viewBox="0 0 24 24"><path d="M12 3v12m-5-5 5 5 5-5M4 16v4h16v-4"/></svg>';
const sym=p=>'<svg viewBox="0 0 24 24"><path d="'+(p?'M5 4h5v16H5zM14 4h5v16h-5z':'M6 3L21 12 6 21Z')+'"/></svg>'
const set=(id,v)=>$(id).textContent=v
let {cur=0,side=0,offset=0,advance=false}=previous
let run=false,start=0,ctx,voice
const time=t=>'0:'+String(Math.floor(t)).padStart(2,'0');
function link(a,data,file,label){a.href=data;a.download=file;a.innerHTML=dl+(label||'');a.setAttribute('aria-label',localize('下载 ','Download ')+file)}
$('all').innerHTML=dl
tracks.forEach((t,i)=>{
 const row=document.createElement('div');row.className='tr';row.style.setProperty('--tint',t.color)
 row.innerHTML='<button class="ch"><span class="icon"></span><strong>'+t.n+'</strong><span class="category">'+t.c+'</span><canvas></canvas><span class="bpm">'+t.bpm+' BPM</span><span class="len">'+time(t.dur)+'</span></button><a class="icon"></a>'

 row.firstChild.onclick=()=>i===cur?toggle():choose(i,true)
 $('list').appendChild(row)
})
function draw(el){let d=Math.min(devicePixelRatio,2),w=el.clientWidth,h=el.clientHeight;if(!w||!h)return null
 if(el.width!==Math.round(w*d)||el.height!==Math.round(h*d)){el.width=Math.round(w*d);el.height=Math.round(h*d)}
 let g=el.getContext('2d');g.setTransform(d,0,0,d,0,0);g.clearRect(0,0,w,h);return {g,w,h}}
function waveform(el,values,color,ratio){
 const obj=draw(el);if(!obj)return;const {g,w,h}=obj;let n=Math.min(values.length,Math.floor(w/3)),dx=w/n;
 for(let i=0;i<n;i++){let peak=values[Math.floor(i*values.length/n)],y=Math.max(2,peak*h*.0094);g.fillStyle=i/n<ratio?color:color+'65';g.fillRect(i*dx,(h-y)/2,Math.max(1,dx*.67),y)}
}
function ridge(){
 const surface=draw($('terrain'))
 if(!surface)return
 const {g,w,h}=surface,t=tracks[cur],s=t.ab[side].ridges;
 for(let r=0;r<64;r++){
 let p=r/63,base=h*(.51+p*.34),data=s[r],x0=w*(.23-.16*p);
 const trace=new Path2D()
 for(let j=0;j<data.length;j++){
 let u=j/(data.length-1),x=x0+u*w*.78;
 let y=base-h*(.055*u+Math.sin(u*Math.PI)*.045+data[j]/240*.47*Math.pow(Math.sin(Math.PI*u),.35));
 if(!j)trace.moveTo(x,y);else trace.lineTo(x,y)}


 // Stroke just the spectral trace, leaving the underside open.
 const bed=new Path2D(trace);bed.lineTo(x0+w*.78,base+h*.06);bed.lineTo(x0,base+h*.06);bed.closePath()
 g.save();g.globalAlpha=.90;g.fillStyle='#151b23';g.fill(bed);g.restore()
 g.globalAlpha=.25+Math.sin((p*.84+.04)*Math.PI)*.72
 g.strokeStyle=t.color;g.lineWidth=1;g.stroke(trace);g.globalAlpha=1
 }
}
function rows(){
 const t=tracks[cur]
 view.querySelectorAll('.tr').forEach((el,i)=>{
 const active=cur===i,playing=active&&run
 el.classList.toggle('on',active)
 el.querySelector('.icon').innerHTML=sym(playing)
 el.firstChild.setAttribute('aria-label',(playing?localize('暂停 ','Pause '):localize('播放 ','Play '))+tracks[i].n+' · '+tracks[i].bpm+' BPM')
 const version=tracks[i].ab[active?side:0]
 if(el.lastChild.download!==version.filename)link(el.lastChild,version.pre,version.filename)
 waveform(el.querySelector('canvas'),version.peaks,tracks[i].color,active?1:0)
 })
 $('toggle').innerHTML=sym(run);$('toggle').setAttribute('aria-label',(run?localize('暂停 ','Pause '):localize('播放 ','Play '))+t.n)
}
function explain(t){
 $('osc').innerHTML=t.osc.map(o=>{
  const lines=o.paths.map((wave,i)=>'<path opacity="'+(.22+.78*(i+1)/o.paths.length)+'" d="M'+wave.map((y,x)=>x+','+y).join(' L')+'"/>').join('')
  return '<div class="osc"><span>OSC '+o.i+'<small>'+o.paths.length+localize(' 帧 · ',' frames · ')+o.voices+localize(' 声部',' voices')+'</small></span><svg viewBox="0 0 256 52" role="img" aria-label="OSC '+o.i+'">'+lines+'</svg><span>'+(o.semi>0?'+':'')+o.semi+localize(' 半音',' st')+'<small>'+o.dest+'</small></span></div>'
 }).join('')
 $('fx').innerHTML=t.fx.map(([name,mix])=>'<span>'+name+' <b>'+mix+'%</b></span>').join('')
 $('matrix').innerHTML=t.matrix.map(([src,dst,amt])=>'<div class="mod"><b>'+src+'</b><span>'+dst+'</span><em>'+(amt>0?'+':'')+amt+'</em></div>').join('')

}
$('inspect').onclick=()=>{const panel=$('detail');panel.hidden=!panel.hidden;$('inspect').setAttribute('aria-expanded',String(!panel.hidden));if(!panel.hidden)explain(tracks[cur].ab[side])}
for(const [btn,field,label] of [['copyBrief','briefText','copyStatus'],['copyCase','casePrompt','copyCase']]){
 $(btn).onclick=async()=>{
  const text=$(field).textContent
  try{await navigator.clipboard.writeText(text);if($(field).textContent===text)set(label,localize('已复制','Copied'))}
  catch{const r=document.createRange();r.selectNodeContents($(field));const s=getSelection();s.removeAllRanges();s.addRange(r);set(label,localize('请手动复制','Copy manually'))}
 }
}
function refresh(){
 const t=tracks[cur]
 const theme=host||document.documentElement
 theme.style.setProperty('--ink',t.color)
 set('name',t.n); set('tag','0'+(cur+1)+'　/　'+t.c+'　·　'+t.bpm+' BPM')
 const current=t.ab[side]
 set('focus',t.focus)
 set('promptKind',side?localize('二轮迭代反馈','Revision request'):localize('初始生成提示词','First prompt'))
 set('briefReserve',t.ab[1-side].brief)
 set('briefText',current.brief);set('conditions',t.conditions)
 set('gain',localize('试听响度均调至约 −19 LUFS，A 和 B 的试听增益分别为 ','Both previews are matched to about −19 LUFS. Gain applied to A and B is ')+t.ab.map(x=>(x.gain>0?'+':'')+x.gain.toFixed(2)+' dB').join(localize(' 和 ',' and '))+localize('。','.'))
 set('copyStatus',localize('复制','Copy'))
 for (let i=0;i<2;i++)$(i?'b':'a').setAttribute('aria-pressed',String(i===side))
 link($('preset'),current.pre,current.filename,side?localize('预设 B','Preset B'):localize('预设 A','Preset A'));link($('midi'),t.mid,t.n+'.mid','MIDI')
 link($('wav'),current.audio,current.filename.replace('.errasynth','.wav'),localize('下载 WAV','Download WAV')+' · '+(side?'B':'A'))
 if(!$('detail').hidden)explain(current)
 ridge();rows();progress()
}
function position(){return run?Math.min(tracks[cur].dur,offset+ctx.currentTime-start):offset}
function progress(){
 const t=tracks[cur],sec=position(),part=sec/t.dur
 $('scrub').value=Math.round(part*1000);set('time',time(sec)+' / '+time(t.dur));waveform($('wave'),t.ab[side].peaks,t.color,part)
}
function stop(){
 if(!voice)return
 let {src,g}=voice,now=ctx.currentTime
 src.onended=null;g.gain.cancelScheduledValues(now);g.gain.setValueAtTime(g.gain.value,now);g.gain.linearRampToValueAtTime(0,now+.018);src.stop(now+.022);voice=null
}
let intent=0,waiting=false
const supportsOpus=Boolean(new Audio().canPlayType('audio/ogg; codecs="opus"'))
async function decode(url){
 const response=await fetch(url)
 if(!response.ok)throw Error(response.status)
 return ctx.decodeAudioData(await response.arrayBuffer())
}
function loadClip(v){
 if(!v.task){
  const request=supportsOpus?decode(v.preview).catch(()=>decode(v.audio)):decode(v.audio)
  v.task=request.then(buffer=>v.pcm=buffer).catch(e=>{v.task=null;throw e})
 }
 return v.task
}
function loading(on){
 $('toggle').setAttribute('aria-busy',String(on))
 if(on&&!run)$('toggle').innerHTML='<svg viewBox="0 0 24 24"><circle cx="5" cy="12" r="2"/><circle cx="12" cy="12" r="2"/><circle cx="19" cy="12" r="2"/></svg>'
 else rows()
}
function cancelPlayback(){
 intent++
 if(run)offset=position()
 stop();run=false;waiting=false
 $('toggle').removeAttribute('aria-busy')
 rows();progress()
}
// On the homepage only, a new play request also cancels pending playback in the other panel.
function takePlayback(){
 if(host)document.dispatchEvent(new CustomEvent('erra:preview',{detail:'showcase'}))
}
async function play(){
 takePlayback()
 const ticket=++intent
 const t=tracks[cur],clip=t.ab[side]
 if(run&&!clip.pcm){offset=position();stop();run=false}
 waiting=true;set('err','')
 loading(true)
 try{
  ctx??=new AudioContext()
  const ready=ctx.resume()
  const [buffer]=await Promise.all([loadClip(clip),ready])
  if(ticket!==intent)return
  loadClip(t.ab[1-side]).catch(()=>{})
  const src=ctx.createBufferSource(),g=ctx.createGain()
  src.buffer=buffer
  if(run)offset=position()
  if(offset>=t.dur-.01)offset=0
  stop();start=ctx.currentTime;run=true
  g.gain.setValueAtTime(0,start);g.gain.linearRampToValueAtTime(.9,start+.014)
  src.connect(g);g.connect(ctx.destination);voice={src,g}
  src.onended=()=>{if(voice?.src!==src)return;voice=null;run=false;offset=0
   if(advance&&cur+1<tracks.length)choose(cur+1,true);else{rows();progress()}}
  src.start(start,offset);rows()
 }catch(e){
  if(ticket===intent){cancelPlayback();set('err',localize('音频加载失败，请点击播放重试。','Audio unavailable. Press play to retry.'))}
 }finally{
  if(ticket===intent){waiting=false;loading(false)}
 }
}
function toggle(){if(run||waiting)cancelPlayback();else play()}
function choose(i,go){cancelPlayback();offset=0;cur=i;side=0;refresh();if(go)play()}
function mode(i){if(side===i)return;side=i;if(run||waiting)play();refresh()}
$('a').onclick=()=>mode(0);$('b').onclick=()=>mode(1)
$('toggle').onclick=toggle
$('auto').onclick=()=>{$('auto').setAttribute('aria-pressed',String(advance=!advance))}
$('scrub').oninput=e=>{
 const target=e.target.value/1000*tracks[cur].dur, resume=run||waiting
 cancelPlayback();offset=target;if(resume)play();progress()
}

const cases=[
 ['Faded',4.8,15.8,26.8,'帮我做鼓点进来后那条主奏。','听鼓点进来后的高音。两层高音叠在一起，下方补一层锯齿波。'],
 ['Earth Glow',26.8,30.8,34.8,'还原这段低音，开头要有金属敲击感。','听低音开头的敲击感。用力度控制这一瞬间的金属声，重音更突出。'],
 ['Edge',34.8,44.8,54.8,'我想要反拍上那个金属感的低音。','听鼓点之间的反拍。环形调制让低音带上一小段金属回响。'],
 ['Hypernova Disco',54.8,61.8,68.8,'帮我还原开头这七秒的主奏。','听上滑的速度，再听长音接近结尾时，颤音从哪里开始。'],
 ['Everyday',68.8,82.16,95.52,'做一个像这样的和弦，按住就能跟着节奏动。','听和弦按住之后的起伏。一个 LFO 同时带动音量和亮度。'],
 ['Biggest Phil',95.52,104.12,112.72,'做这段重型 Bass，保留句尾的连打。','听起音的刮擦感、紧接着的低音下滑，以及句尾几下短促的连打。']
]
const englishCases=[
 ['Make the lead that comes in with the drums.','Listen for the high lead as the drums enter. Two high layers sit over a saw wave.'],
 ['Recreate this bass with a metallic strike at the start.','Listen to the first instant of each note. Harder notes bring out the metallic impact.'],
 ['I want that metallic bass on the offbeat.','Listen between the drum hits for the short metallic ring created with ring modulation.'],
 ['Recreate the lead from the first seven seconds.','Compare the upward slide and the onset of vibrato at the end of sustained notes.'],
 ['Make a chord like this that pulses when I hold it.','Listen for changes in level and brightness driven by a shared LFO.'],
 ['Make this heavy bass with the quick hits at the end.','Compare the initial scrape, the drop in pitch and the burst of short hits at the end.']
]
const film=$('film')
if(host)document.addEventListener('erra:preview',event=>{
 if(event.detail!=='solo')return
 if(run||waiting)cancelPlayback()
 film.pause()
},options)
let example=0,variant=0
function clipURL(i,v){return assets+'case-0'+(i+1)+(v?'b':'a')+'.mp4'}
cases.forEach(([title],i)=>{
 const btn=document.createElement('button')
 btn.innerHTML='<span class="micro">0'+(i+1)+'</span>'+title
 btn.onclick=()=>selectCase(i)
 $('cases').appendChild(btn)
})
function selectCase(i){
 example=i
 const [title,a,b]=cases[i]
 Array.from($('cases').children).forEach((x,k)=>x.setAttribute('aria-pressed',String(i===k)))
 set('caseHeader','0'+(i+1)+' · '+Number((b-a).toFixed(2))+localize(' 秒 / 段',' s each'))
 set('caseName',title)
 set('casePrompt',en?englishCases[i][0]:cases[i][4])
 set('caseAbout',en?englishCases[i][1]:cases[i][5])
 set('copyCase',localize('复制提示词','Copy prompt'))
 cue(0,false)
}
function cue(which,playNow=true){
 variant=which;film.pause();set('filmError','')
 $('ref').setAttribute('aria-pressed',String(!which));$('synth').setAttribute('aria-pressed',String(!!which))
 if(film.getAttribute('src')!==clipURL(example,which)||film.error){
  film.src=clipURL(example,which)
  film.load()
 }else film.currentTime=0
 if(playNow)playFilm()
 updateClock()
}
function playFilm(){
 takePlayback()
 film.play().catch(e=>{if(e.name!=='AbortError')film.onerror()})
}
function updateClock(){
 const length=cases[example][2]-cases[example][1]
 set('clock',film.currentTime.toFixed(1)+' / '+length.toFixed(1)+' s')
 set('pauseFilm',film.paused?(film.ended?localize('重播','Replay'):localize('播放','Play')):localize('暂停','Pause'))
}
for(const event of ['timeupdate','play','pause','ended','loadedmetadata'])film.addEventListener(event,updateClock)
film.onerror=()=>set('filmError',localize('视频加载失败，请重新选择片段。','Video unavailable. Select the clip again to retry.'))
$('ref').onclick=()=>cue(0);$('synth').onclick=()=>cue(1)
film.onclick=$('pauseFilm').onclick=()=>{if(film.paused)playFilm();else film.pause()}
function showArchive(show){
 if(show)cancelPlayback()
 film.pause()
 $('original').hidden=show;$('archive').hidden=!show;view.querySelector('footer').hidden=show
 view.querySelector('.pill').hidden=show
 $('originalTab').setAttribute('aria-pressed',String(!show));$('archiveTab').setAttribute('aria-pressed',String(show))
 if(show&&!film.src)selectCase(0)
 if(!show)refresh()
}

$('originalTab').onclick=()=>showArchive(false);$('archiveTab').onclick=()=>showArchive(true)
document.addEventListener('visibilitychange',()=>{if(document.hidden)film.pause()},options)
// The homepage keeps its native Space-to-scroll behavior.
if(!host)document.addEventListener('keydown',e=>{
 if(e.code==='Space'&&!e.repeat&&e.target===document.body){
  e.preventDefault()
  if($('archive').hidden)toggle()
  else $('pauseFilm').click()
 }
},options)
const observer=new ResizeObserver(refresh)
observer.observe($('hero'))
observer.observe($('list'))
const timer=setInterval(()=>{if(run)progress()},50)
$('auto').setAttribute('aria-pressed',String(advance))
refresh()
if(previous.details)$('inspect').click()
if(previous.archive){
 selectCase(previous.example)
 showArchive(true)
 if(previous.variant)cue(previous.variant,false)
}
return ()=>{
 const saved={cur,side,offset:position(),advance,details:!$('detail').hidden,
              archive:!$('archive').hidden,example,variant}
 events.abort()
 observer.disconnect()
 clearInterval(timer)
 cancelPlayback()
 film.pause()
 film.onerror=null
 film.removeAttribute('src')
 film.load()
 if(ctx)ctx.close()
 return saved
}
}

function mountHomeSounds(host){
 const shadow=host.attachShadow({mode:'open'})
 const css=document.createElement('link')
 css.rel='stylesheet'
 css.href='/assets/showcase/01/showcase.css?v=home1'
 const panel=document.createElement('div')
 panel.className='embedded'
 panel.hidden=true
 let dispose,language
 function render(){
  const lang=document.documentElement.lang==='en'?'en':'zh'
  if(lang===language)return
  const saved=dispose?.()
  const template=document.getElementById('sounds-'+lang)
  panel.replaceChildren(template.content.cloneNode(true))
  language=lang
  // The player localizes track labels and caches decoded audio in place.
  dispose=mountSounds(shadow,structuredClone(tracks),saved)
 }
 css.onload=()=>{panel.hidden=false;render()}
 css.onerror=()=>{host.style.minHeight='0'}
 shadow.append(css,panel)
 new MutationObserver(()=>{if(!panel.hidden)render()}).observe(document.documentElement,{attributes:true,attributeFilter:['lang']})
}

const soundHost=document.getElementById('sound-player')
if(soundHost)mountHomeSounds(soundHost)
else mountSounds(document,tracks)
