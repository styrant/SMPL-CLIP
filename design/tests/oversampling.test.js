// Offline tests for SMPL-CLIP oversampling. Run: node design/tests/oversampling.test.js
// Pulls the exact oversampling code out of views.html so the page and the test never drift.
const fs=require('fs'),path=require('path');
const html=fs.readFileSync(path.join(__dirname,'..','views.html'),'utf8');
const osSrc=html.slice(html.indexOf('/*OS-BEGIN*/'),html.indexOf('/*OS-END*/'));
const clipSrc=html.match(/function clipS\(x,c,k\)\{[^\n]*\}/)[0];
const {osStages,upsample,downsample,osLatencyMs,clipS}=new Function(osSrc+clipSrc+';return {osStages,upsample,downsample,osLatencyMs,clipS};')();

const SR=44100,N=65536,db=x=>20*Math.log10(Math.max(x,1e-30));
function fft(re,im){const n=re.length;for(let i=1,j=0;i<n;i++){let b=n>>1;for(;j&b;b>>=1)j^=b;j^=b;if(i<j){[re[i],re[j]]=[re[j],re[i]];[im[i],im[j]]=[im[j],im[i]];}}
  for(let len=2;len<=n;len<<=1){const a=-2*Math.PI/len,wr=Math.cos(a),wi=Math.sin(a);for(let i=0;i<n;i+=len){let cr=1,ci=0;for(let j=0;j<len/2;j++){const p=i+j,q=p+len/2,vr=re[q]*cr-im[q]*ci,vi=re[q]*ci+im[q]*cr;re[q]=re[p]-vr;im[q]=im[p]-vi;re[p]+=vr;im[p]+=vi;const t=cr*wr-ci*wi;ci=cr*wi+ci*wr;cr=t;}}}}
function spectrum(x){const re=Float64Array.from(x),im=new Float64Array(x.length);fft(re,im);const p=new Float64Array(x.length/2);for(let i=0;i<p.length;i++)p[i]=(re[i]**2+im[i]**2);return p;}
const sine=(bin,amp)=>Float32Array.from({length:N},(_,i)=>amp*Math.sin(2*Math.PI*bin*i/N));
const run=(x,L,fn)=>{if(L===1)return x.map(fn);const st=osStages(L,SR);return downsample(upsample(x,st).map(fn),st);};
let fail=0;const check=(ok,msg)=>{console.log((ok?'  PASS ':'  FAIL ')+msg);if(!ok)fail++;};

console.log('\n1. Filter design (44.1 kHz session)');
for(const L of [2,4,8,16]){const st=osStages(L,SR);console.log(`  ${String(L).padStart(2)}x: ${st.map(h=>h.N+' taps').join(' + ')}  · latency ${osLatencyMs(st).toFixed(2)} ms`);}

console.log('\n2. Passband: up + down with no clipping should return the input');
for(const L of [2,4,8,16]){let worst=-Infinity;
  for(const f of [100,1000,5000,10000,15000,18000,20000]){const bin=Math.round(f*N/SR)|1,x=sine(bin,0.5),y=run(x,L,v=>v);let e=0,r=0;for(let i=0;i<N;i++){e+=(y[i]-x[i])**2;r+=x[i]**2;}worst=Math.max(worst,db(Math.sqrt(e/r)));}
  check(worst<-60,`${L}x: worst error up to 20 kHz = ${worst.toFixed(1)} dB (target < −60 dB)`);}

console.log('\n3. Image rejection after upsampling a 15 kHz tone');
for(const L of [2,4,8,16]){const st=osStages(L,SR),bin=Math.round(15000*N/SR)|1,u=upsample(sine(bin,0.5),st),p=spectrum(u),fund=p[bin];let img=0;
  for(let i=Math.round(22050*N/SR);i<p.length;i++)img=Math.max(img,p[i]);check(db(Math.sqrt(img/fund))<-85,`${L}x: strongest image = ${db(Math.sqrt(img/fund)).toFixed(1)} dB re tone (target < −85 dB)`);}

console.log('\n4. Aliasing from clipping (sine driven +6 dB into the ceiling)');
function aliasReport(fHz,L,knee){const bin=(Math.round(fHz*N/SR)|1),x=sine(bin,1.0),y=run(x,L,v=>clipS(v,0.5,knee)),p=spectrum(y),fund=p[bin];
  const legit=new Set();for(let h=1;h*bin<N/2;h++)for(let d=-1;d<=1;d++)legit.add(h*bin+d);
  let tot=0,tot20=0,worst=0;const b20=Math.round(20000*N/SR);for(let i=2;i<p.length;i++){if(legit.has(i))continue;tot+=p[i];if(i<=b20)tot20+=p[i];worst=Math.max(worst,p[i]);}
  return {all:db(Math.sqrt(tot/fund)),aud:db(Math.sqrt(tot20/fund)),worst:db(Math.sqrt(worst/fund))};}
const rows=[];
for(const [label,knee] of [['hard',0],['soft 50%',0.5]])for(const f of [1000,5000,10000]){
  const r={};for(const L of [1,2,4,8,16])r[L]=aliasReport(f,L,knee);rows.push({label,f,r});
  console.log(`  ${label.padEnd(8)} ${String(f/1000).padStart(2)} kHz | alias energy 0–20 kHz (dB re fundamental): `+[1,2,4,8,16].map(L=>`${L===1?'OFF':L+'x'} ${r[L].aud.toFixed(1)}`).join('  ·  '));}
for(const {label,f,r} of rows){
  check(r[2].aud<r[1].aud&&r[4].aud<r[2].aud&&r[8].aud<r[4].aud,`${label} ${f/1000} kHz: aliasing falls at each step 1x→2x→4x→8x`);
  check(r[1].aud-r[8].aud>15,`${label} ${f/1000} kHz: 8x removes ${(r[1].aud-r[8].aud).toFixed(1)} dB of in-band aliasing vs OFF (target > 15 dB)`);}

console.log('\n5. Inter-sample overshoot after downsampling (hard clip at −6 dBFS, 10 kHz)');
for(const L of [1,4,8,16]){const bin=Math.round(10000*N/SR)|1,y=run(sine(bin,1),L,v=>clipS(v,0.5,0));let pk=0;for(const v of y)pk=Math.max(pk,Math.abs(v));console.log(`  ${L===1?'OFF':L+'x'}: output sample peak ${db(pk).toFixed(2)} dBFS (ceiling −6.02)`);}
console.log(fail?`\n${fail} check(s) FAILED`:'\nAll checks passed');process.exit(fail?1:0);
