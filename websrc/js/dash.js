// Dashboard (main page): gateway in the centre, one thin routed line per enabled connection, a clickable card per line.
// Opened cards carry page links: card.links=[[page,menuKey],...] (UART with a local coordinator: UARTs + Zigbee). IR card: /api/ir/status.
// Data: dataReplace() in functions.js feeds root values (dashFeed); radioInfo/ble are polled here. Styles: custom.css (.dz*).
(function(){"use strict";
const MAP={wsta:"sb.wifi",wap:"sb.ap",chan:"p.ne.apCh",auth:"p.ne.wifi.sc",ip:"p.ne.ip",mask:"p.ne.mask",gw:"p.ne.gw",dns:"p.ne.dns",mac:"c.mac",speed:"c.csp",ipv6:"p.ne.ipv6",ssid:"p.ne.wifi.ssid",signal:"p.ne.wifi.rssi",apcl:"p.ne.apCli",
 broker:"p.mq.desc",since:"p.st.mq.since",traffic:"p.st.mq.traffic",laddr:"p.st.wgc.lip",raddr:"p.st.wgc.ed",adv:"p.ble.st.advRate",clients:"p.ble.st.clients",bledev:"p.ble.online",conns:"p.ble.st.connUsed",socket:"p.st.zbc.scc",
 role:"p.uart.rc.role",radio:"p.uart.rc.model",fw:"p.uart.rc.fw",ieee:"p.uart.rc.ieee",up:"p.st.dic.du",cpu:"p.st.dic.cpu",heap:"p.st.dic.ehs",fs:"p.st.dic.efss",temp:"p.st.dic.et",ver:"p.st.c.fv",ldr:"p.st.c.lv",idf:"p.st.dic.idf",
 chip:"p.st.c.hv",time:"p.st.dic.lt",hw:"p.hw.brd",host:"c.host",nvs:"p.st.dic.ens",psram:"p.st.dic.psr",psheap:"p.st.dic.phs",temp1w:"p.st.dic.et1",gcc:"p.st.dic.gcc",dhcp:"p.ne.dhcp",disc:"c.disconn",linkdown:"c.nc",err:"p.uart.rc.nd",raw:"p.uart.rc.raw"},LIT={usb:"USB",tx:"TX",rx:"RX",rtt:"RTT",flash:"Flash"};
const t=k=>MAP[k]?i18next.t(MAP[k]):(LIT[k]||k);
const $=s=>document.querySelector(s);
// ---------- state ----------
let st={root:{},radio:[],chip:{},ble:null,ir:null,irErr:false,upAt:Date.now()};const open=new Set();
const esc=s=>String(s).replace(/[&<>"]/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]));
const num=v=>typeof v==="number"?v:parseFloat(v);
function dur(ms){if(!(ms>0))return"-";let s=Math.floor(ms/1000),d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return d?`${d}d ${h}h`:h?`${h}h ${m}m`:m?`${m}m ${s%60}s`:`${s}s`}
const ok=v=>v&&v!=="noConn"&&v!=="-";
// local Zigbee coordinator (zbOn, docs/DASHBOARD.md): sits on its UART line (that UART has no bridge then) or on its own TCP line
const ZB_S={up:"ok",starting:"warn",down:"warn",error:"err"},kb=b=>Math.round((b||0)/1024);
function zbCard(r,base){const T=(k,o)=>i18next.t("p.zb."+k,o),ad={zstack:"Z-Stack",ezsp:"EZSP"}[r.zbAdapter]||r.zbAdapter||"",up=r.zbState==="up",net=r.zbCh?T("st.ch",{c:r.zbCh,p:r.zbPan||"-"}):"";
 return Object.assign({col:"--c-zb",s:ZB_S[r.zbState]||"err",radio:ad,links:[["/zigbee","l.zb"]],
  sum:up?[ad,net].filter(Boolean).join(" · "):T("st.s."+(r.zbState||"error")),
  sum2:up?`${T("st.devs")} ${r.zbDev||0} · ↑${kb(r.zbTx)} ↓${kb(r.zbRx)} KB`:(r.zbHost||ad),
  rows:[[T("st.state"),T("st.s."+(r.zbState||"error"))],[T("st.adapter"),ad||null],[T("cf.url"),r.zbHost||null],[T("st.net"),net||null],[T("st.devs"),r.zbDev],
   [T("pj.n"),r.zbJoin>0?T("pj.left",{n:r.zbJoin}):T("pj.closed")],[T("st.trb"),`${kb(r.zbRx)} / ${kb(r.zbTx)} KB`]].map(x=>x[1]===undefined||x[1]===null?null:x)},base)}
// ---------- model ----------
function model(){
  const r=Object.assign({},st.root),c=[];if(typeof r.uptime==="number")r.uptime+=Date.now()-st.upAt;const U=r.uptime||0;
  const row=(k,v,nw)=>v===undefined||v===null||v===""||v==="noConn"?null:[nw?"IEEE":t(k),v,nw];
  // only what is enabled in the device config is shown; dashed line = enabled but broken / no link
  if(r.ethEnbl){const on=!!r.ethConn;c.push({id:"lan",name:"LAN",links:[["/network","l.ne"]],col:"--c-lan",s:on?"ok":"warn",
   sum:on?`${r.ethIp} · ${r.ethSpd} Mb/s`:t("linkdown"),sum2:on?`${t("gw")} ${r.ethGate||"-"}`:"",
   rows:[row("ip",r.ethIp),row("mask",r.ethMask),row("gw",r.ethGate),row("dns",ok(r.ethDns1)?r.ethDns1:null),row("mac",r.ethMac),row("speed",on?r.ethSpd+" Mb/s":null),row("ipv6",ok(r.ethIPv6)?compressIPv6(r.ethIPv6):null),[t("dhcp"),i18next.t(r.ethDhcp?"c.en":"c.dis")]]})}
  if(r.wifiEnbl){const on=!!r.wifiConn;c.push({id:"wlan",links:[["/network","l.ne"]],rad:true,name:t("wsta"),col:"--c-wlan",s:on?"ok":"warn",
   sum:on?`${r.wifiSsid} · ${r.wifiRssi} dBm`:t("disc"),sum2:on?r.wifiIp:(r.wifiSsid||""),
   rows:[row("ssid",r.wifiSsid),row("signal",on?r.wifiRssi+" dBm":null),row("ip",r.wifiIp),row("gw",r.wifiGate),row("dns",ok(r.wifiDns1)?r.wifiDns1:null),row("mac",r.wifiMac),row("ipv6",ok(r.wifiIPv6)?compressIPv6(r.wifiIPv6):null),[t("dhcp"),i18next.t(r.wifiDhcp?"c.en":"c.dis")]]})}
  if(r.apState){c.push({id:"ap",links:[["/network","l.ne"]],rad:true,name:t("wap"),col:"--c-ap",s:"ok",
   sum:`${r.apName} · ${i18next.t("p.st.zbc.sccy",{count:r.apCli||0})}`,sum2:"",
   rows:[row("ssid",r.apName),row("chan",r.apChan),row("auth",r.apAuth),row("apcl",r.apCli||0),row("ip",r.apAddr)]})}
  if(r.wgEn){const on=!!r.wgConnect;c.push({id:"vpn",links:[["/vpn","l.vp"]],name:"VPN",col:"--c-vpn",s:on?"ok":"warn",
   sum:on?r.wgDeviceAddr:t("disc"),sum2:r.wgRemoteAddr||"",rows:[row("laddr",r.wgDeviceAddr),row("raddr",r.wgRemoteAddr)]})}
  if(ok(r.mqBroker)){const on=!!r.mqConnect;c.push({id:"mqtt",links:[["/mqtt","l.mq"]],name:"MQTT",col:"--c-mqtt",s:on?"ok":"warn",
   sum:on?r.mqBroker:t("disc"),sum2:on?`↑${r.mqPublished||0}  ↓${r.mqReceived||0}`:r.mqBroker,rows:[row("broker",r.mqBroker),row("since",on&&r.mqConnectTime?dur(U-r.mqConnectTime):null),row("traffic",`${r.mqPublished||0} / ${r.mqReceived||0}`)]})}
  const roleN={zstack:"Z-Stack",ezsp:"EZSP",raw:"RAW",lora:"LoRa"};
  [1,2].forEach(n=>{if(r.zbOn&&r.zbLine==="uart"+n){c.push(zbCard(r,{id:"u"+n,name:"Zigbee · UART "+n,uart:n,links:[["/uarts","l.ua"],["/zigbee","l.zb"]]}));return}/* the coordinator replaces the UART bridge on its line (like USB mode) */const ri=(Array.isArray(st.radio)?st.radio:[]).find(x=>x.uart===n)||{};if(r["u"+n+"cln"]===undefined||ri.reason==="off")return;/* u{n}cln is only reported when that UART is enabled in the config */const role=ri.role||"raw",raw=role==="raw",cl=r["u"+n+"cln"]||0;const usb=r.workMode===n;/* this UART is bridged to the USB port (no TCP clients then) */
   const s=raw?(cl?"ok":"idle"):ri.busy?"warn":ri.ok?"ok":"err";
   c.push({id:"u"+n,name:"UART"+" "+n,links:[["/uarts","l.ua"]],col:"--c-u"+n,s,uart:n,radio:ri.model||"",
    sum:(usb?"USB · ":"")+(raw?t("raw")+(cl?` · ${cl}`:""):ri.ok?`${roleN[role]||role} · ${ri.model||""}`:t("err")),
    sum2:ri.ok&&!raw?`${ri.rtt!==undefined?ri.rtt+" ms · ":""}↑${r["u"+n+"tx"]||0} ↓${r["u"+n+"rx"]||0} KB`:(raw&&cl?`↑${r["u"+n+"tx"]||0} ↓${r["u"+n+"rx"]||0} KB`:""),
    rows:[row("usb",usb?"✓":null),row("role",roleN[role]||role),row("radio",ri.model),row("fw",ri.fw&&(ri.fw+(ri.proto?" / "+ri.proto:""))),row("ieee",ri.ieee,1),row("rtt",ri.rtt!==undefined&&ri.ok?ri.rtt+" ms":null),row("socket",cl),row("since",r["u"+n+"time"]?dur(U-r["u"+n+"time"]):null),row("tx",r["u"+n+"tx"]!==undefined?r["u"+n+"tx"]+" KB":null),row("rx",r["u"+n+"rx"]!==undefined?r["u"+n+"rx"]+" KB":null)]})});
  if(r.zbOn&&r.zbLine==="tcp")c.push(zbCard(r,{id:"zb",name:"Zigbee · TCP"}));
  if(r.bleOn&&r.bleRole===2)c.push({id:"ble",name:"BT",links:[["/ble","l.bl"]],col:"--c-ble",s:r.bleDev?"ok":"idle",sum:i18next.t("sb.on",{n:r.bleDev||0}),sum2:"",rows:[row("bledev",r.bleDev||0)]});
  else if(r.bleOn){const b=st.ble;c.push({id:"ble",name:"BT",links:[["/ble","l.bl"]],col:"--c-ble",s:"ok",
   sum:i18next.t("p.st.zbc.sccy",{count:r.bleCln||0}),sum2:b?`${b.connUsed}/${b.connMax} · ${b.advRate}/s`:"",
   rows:[row("clients",r.bleCln||0),b?row("conns",`${b.connUsed}/${b.connMax}`):null,b?row("adv",b.advRate+"/s"):null]})}
  if(r.irHw){const i=st.ir,T=k=>i18next.t("p.ir."+k),yn=v=>T(v?"yes":"no");c.push({id:"ir",name:"IR",links:[["/ir","l.ir"]],col:"--c-ir",s:st.irErr?"err":i?(i.tx||i.rx?"ok":"idle"):"idle",
   sum:i?[i.tx&&LIT.tx,i.rx&&LIT.rx].filter(Boolean).join(" · "):"",sum2:i?`↑${i.sent||0} ↓${i.received||0}`:"",
   rows:i?[[T("st.tx"),yn(i.tx)],[T("st.rx"),yn(i.rx)],[T("st.cnt"),`${i.sent||0} / ${i.received||0} / ${i.errors||0}`]]:[]})}
  c.forEach(x=>x.rows=x.rows.filter(Boolean));
  const sys={id:"sys",name:r.deviceId||"XZG",s:r.espCpu>90||num(r.deviceTemp)>80||r.espHeapUsed/r.espHeapSize>.9?"warn":"ok",
   sum:`${t("up")} ${dur(U)}`+(r.deviceTemp?` · ${r.deviceTemp}°C`:""),
   bars:[[t("cpu"),r.espCpu,100,r.espCpu+"%"],[t("heap"),r.espHeapUsed,r.espHeapSize,`${r.espHeapUsed}/${r.espHeapSize} KB`],[t("psheap"),r.espPsramHeapUsed,r.espPsramHeapSize,`${r.espPsramHeapUsed}/${r.espPsramHeapSize} KB`],[t("fs"),r.espFsUsed,r.espFsSize,`${r.espFsUsed}/${r.espFsSize} KB`],[t("nvs"),r.espNvsUsed,r.espNvsSize,`${r.espNvsUsed}/${r.espNvsSize}`]].filter(b=>b[1]!==undefined&&b[2]>0),
   rows:[row("host",r.deviceId),row("hw",r.hwRev),row("chip",r.espModel&&`${r.espModel} · ${r.espCores}× ${r.espFreq} MHz`),row("flash",r.espFlashSize&&`${r.espFlashSize} MB`+(r.espFlashType===1?" (int.)":"")),r.espPsram?row("psram",r.espPsram+" MB"):null,row("temp",r.deviceTemp&&r.deviceTemp+" °C"),row("temp1w",r["1wTemp"]&&r["1wTemp"]+" °C"),row("up",dur(U)),row("ver",r.VERSION),row("ldr",r.ldrVersion),row("idf",r.idfVersion),row("gcc",r.gccVersion),row("time",r.localTime),r.updAvail?[i18next.t("p.st.fu.a",{v:r.updLatest}),""]:null].filter(Boolean)};
  return{c,sys,hw:r.hwRev||"",uarts:c.filter(x=>x.uart),rad:c.filter(x=>x.rad)}}
// ---------- layout ----------
function rp(p,r=9){let d=`M${p[0][0]} ${p[0][1]}`;for(let i=1;i<p.length-1;i++){const[x0,y0]=p[i-1],[x1,y1]=p[i],[x2,y2]=p[i+1],l1=Math.hypot(x1-x0,y1-y0),l2=Math.hypot(x2-x1,y2-y1),k=Math.min(r,l1/2,l2/2);
 d+=`L${x1+(x0-x1)/l1*k} ${y1+(y0-y1)/l1*k}Q${x1} ${y1} ${x1+(x2-x1)/l2*k} ${y1+(y2-y1)/l2*k}`}return d+`L${p.at(-1)[0]} ${p.at(-1)[1]}`}
function antPos(L,m){const n=m.uarts.length+1,items=n===3?[m.uarts[0],{rad:true},m.uarts[1]]:[{rad:true},...m.uarts],sp=n===2?(L.mobile?84:130):(L.mobile?56:78);return items.map((it,i)=>({it,x:L.cx+(i-(n-1)/2)*sp}))}
function addRad(L,m,out,W){const rx=antPos(L,m).find(a=>a.it.rad).x,n=m.rad.length,cw=Math.min(190,(W-28)/Math.max(1,n)),tot=n*cw+(n-1)*8,gc=Math.max(tot/2+8,Math.min(W-tot/2-8,rx));
  m.rad.forEach((c,i)=>{out.push({c,noline:true,s:0,sp:1,pts:[[rx,L.top-104],[rx,6]],ex:rx,py:L.top,rw:cw,card:{x:gc-tot/2+cw/2+i*(cw+8),y:L.top-104,s:0,rad:true}})})}
// One layout for every width: the gateway box with the status inside, lines leave through the bottom edge (a staircase, no crossings)
// and run out to the left/right edge of the screen; every second line gets an extra jog for variety.
// Routes: every line leaves the gateway through the bottom edge (a staircase, no crossings) and ends at the screen edge. With enough width some
// lines turn up (the shallowest one) or down (the deepest one) instead, others get one jog; the pattern differs per side. Narrow screens: plain L.
const PAT={L:["up","jog","flat"],R:["jog","flat","down"]};
function layout(W,H,m){
  const mob=W<760,wide=W>=900,bw=Math.min(260,Math.max(150,W*.68)),bh=104,cx=W/2,top=196,bot=top+bh,cy=top+bh/2,bx0=cx-bw/2,bx1=cx+bw/2,by={};m.c.forEach(x=>by[x.id]=x);
  const left=["zb","vpn","mqtt","lan"].filter(i=>by[i]),right=["ble","ir","u2","u1"].filter(i=>by[i]),out=[],gap=mob?58:88,cw=mob?190:215,cl=(v,s)=>s<0?Math.max(24,v):Math.min(W-24,v);
  const grp=(ids,s,y0)=>ids.forEach((id,i)=>{const k=ids.length,d=Math.min(36,(bw/2-30)/Math.max(1,k-1)),x=s<0?cx-14-(k-1-i)*d:cx+14+(k-1-i)*d,y=bot+56+y0+i*gap,
    edge=s<0?-12:W+12,pts=[[x,bot],[x,y]];let kind=mob?"flat":(s<0?PAT.L[i]:PAT.R[3-k+i])||"flat";if(!wide&&(kind==="up"||kind==="down"))kind="jog";
    const xm=cl(x+s*(cw+34+(i*47+k*13)%70),s);
    if(kind==="up")pts.push([cl(x+s*(cw+80+(i*31)%60),s),y],[cl(x+s*(cw+80+(i*31)%60),s),-12]);
    else if(kind==="down")pts.push([xm,y],[xm,H+12]);
    else if(kind==="jog"){const y2=y+(s<0?1:-1)*gap*(s<0?.56:.44)+(i%2?6:0);pts.push([xm,y],[xm,y2],[edge,y2])}
    else pts.push([edge,y]);
    out.push({c:by[id],sp:1.2+i*.5+(s>0?.3:0),pts,s,ex:x,py:bot,card:{x:x+s*6,y:y-4,s}})});
  grp(left,-1,mob?18:26);grp(right,1,mob?26:30);
  const Lm={ir:!!by.ir,bw,bh,cx,cy,top,bot,bx0,bx1,cw,out,mobile:mob};addRad(Lm,m,out,W);return Lm}
// ---------- render ----------
function setMode(e,m,W){e.classList.toggle("dz-wide",m===1);e.classList.toggle("dz-cmp",m===2);e.style.setProperty("--w",(m===1?Math.min(440,W-24):m===2?Math.min(226,W-16):Math.min(260,W-16))+"px")}
let lastScene="",cardEls={},colH={},drawT0=performance.now(),lineBorn={};const RM=matchMedia("(prefers-reduced-motion: reduce)").matches;
function paint(force){requestAnimationFrame(()=>render(force))}
function render(force){
  const sg=$("#dzStage");if(!sg)return;const m=model(),W=Math.max(sg.parentElement.clientWidth,340),nl=m.c.filter(x=>!x.rad).length,Hb=Math.max(innerHeight-Math.round(sg.getBoundingClientRect().top+scrollY)-6,W<760?196+104+80+Math.ceil(nl/2)*58+130:660),H=Hb;sg.classList.toggle("dz-m",W<760);sg.style.width=W+"px";sg.style.height=H+"px";const L=layout(W,Hb,m),mk=["svg"];let svg="";
  // lines (on load every line is drawn like a snake: a mask grows along the path, a bright head runs in front)
  let defs="",heads="",ln=0;
  for(const o of L.out.filter(q=>!q.noline)){const d=rp(o.pts),n=ln++;let g=`<g class="dz-${o.c.s}${open.has(o.c.id)?" dz-sel":""}" style="color:var(${o.c.col})"`;
   if(lineBorn[o.c.id]===undefined)lineBorn[o.c.id]=performance.now(); // a line snakes in whenever it appears, not only on page load
   const el=(performance.now()-lineBorn[o.c.id])/1000,anim=el<3&&!RM;
   if(anim){let len=0;for(let i=1;i<o.pts.length;i++)len+=Math.hypot(o.pts[i][0]-o.pts[i-1][0],o.pts[i][1]-o.pts[i-1][1]);const du=(1.2+len/650).toFixed(2),dl=(n*.3-el).toFixed(2),sv=`--du:${du}s;--dl:${dl}s`;
    defs+=`<mask id="dzm${n}" maskUnits="userSpaceOnUse" x="-30" y="-30" width="${W+60}" height="${H+60}"><path class="dz-mk" pathLength="1" style="${sv}" d="${d}"/></mask>`;
    heads+=`<path class="dz-hn" pathLength="1" style="color:var(${o.c.col});${sv}" d="${d}"/>`;g+=` mask="url(#dzm${n})"`}
   svg+=g+`><path class="dz-base" stroke="currentColor" d="${d}"/>${o.c.s==="ok"?`<path class="dz-flow" style="animation-duration:${o.sp||1.6}s" stroke="currentColor" d="${d}"/>`:""}<circle cx="${o.ex}" cy="${o.py}" r="3.5" fill="currentColor"/></g>`}
  if(defs)svg=`<defs>${defs}</defs>`+svg+heads;
  // gateway + antennas
  const wl=m.rad.find(x=>x.id==="wlan"),ap=m.rad.find(x=>x.id==="ap"),bl=m.c.find(x=>x.id==="ble"),y1=L.top-52;
  antPos(L,m).forEach(({it,x})=>{
   if(it.rad){const arcs=(c,k,st)=>c?`<g class="${st==="ok"?"dz-live":""}" style="color:var(${c.col})"><path class="dz-wave${st==="ok"?"":" dz-st"}" stroke="currentColor" d="M${x-7*k} ${y1-5*k}Q${x} ${y1-12*k} ${x+7*k} ${y1-5*k}"/><path class="dz-wave${st==="ok"?"":" dz-st"}" stroke="currentColor" d="M${x-12*k} ${y1-8*k}Q${x} ${y1-20*k} ${x+12*k} ${y1-8*k}"/></g>`:"";
    svg+=`<g style="color:var(--dz-dim)"><line class="dz-ant" stroke="currentColor" x1="${x}" y1="${L.top}" x2="${x}" y2="${y1}"/><circle cx="${x}" cy="${y1}" r="4" fill="currentColor"/></g>${arcs(bl,.9,bl&&bl.s)}${arcs(ap,1.5,ap&&ap.s)}${arcs(wl,2.1,wl&&wl.s)}`;return}
   const u=it;svg+=`<g class="${u.s==="ok"?"dz-live":""}" style="color:var(${u.col})"><line class="dz-ant" stroke="currentColor" x1="${x}" y1="${L.top}" x2="${x}" y2="${y1}"/><circle cx="${x}" cy="${y1}" r="4" fill="currentColor"/>
   <path class="dz-wave" stroke="currentColor" d="M${x-9} ${y1-6}Q${x} ${y1-15} ${x+9} ${y1-6}"/><path class="dz-wave" stroke="currentColor" d="M${x-15} ${y1-9}Q${x} ${y1-24} ${x+15} ${y1-9}"/>
   <text class="dz-antl" x="${x}" y="${y1-30}">${L.mobile?"":esc(u.radio)}</text></g>`});
  // IR parts mounted in the enclosure, only the lens peeks out of the side wall (drawn before the box, the box hides the rest).
  // LED (TX, left): water-clear lens with the emitter inside; receiver (RX, right): black epoxy with a dome. Each send / receive
  // (ir_status SSE, see dashIr) flashes a pale-violet glow and waves (what a phone camera sees); n in data-n restarts the animation.
  let irB="";if(L.ir&&st.ir&&!st.irErr){const y=L.cy-10,now=Date.now(),lv=u=>u>now?" dz-live":"",lb=(x,t)=>L.mobile?"":`<text class="dz-antl" x="${x}" y="${y+28}">${t}</text>`;
   if(st.ir.tx){const x=L.bx0;svg+=`<g id="dzIrTx" class="dz-irp${lv(st.irTx)}" data-n="${st.irTxN||0}"><g transform="translate(${x} ${y}) scale(1.4) translate(${-x} ${-y})"><circle class="dz-irg" cx="${x-6}" cy="${y}" r="15"/><path class="dz-irw dz-wave" d="M${x-19} ${y-6}Q${x-25} ${y} ${x-19} ${y+6}"/><path class="dz-irw dz-wave" d="M${x-25} ${y-11}Q${x-34} ${y} ${x-25} ${y+11}"/><path class="dz-ledl" d="M${x+6} ${y-5}H${x-4}a5 5 0 0 0 0 10H${x+6}z"/><rect class="dz-ledd" x="${x-3}" y="${y-1.6}" width="3" height="3.2" rx=".6"/><path class="dz-glint" d="M${x-7.4} ${y-1.5}a3.4 3.4 0 0 1 2.6 -2.4"/></g>${lb(x-24,"IR TX")}</g>`;irB+=`<rect class="dz-irb" x="${x-2}" y="${y-10}" width="4" height="20" rx="1.2"/>`}
   if(st.ir.rx){const x=L.bx1;svg+=`<g id="dzIrRx" class="dz-irp${lv(st.irRx)}" data-n="${st.irRxN||0}"><g transform="translate(${x} ${y}) scale(1.4) translate(${-x} ${-y})"><circle class="dz-irg dz-irg2" cx="${x+6}" cy="${y}" r="11"/><path class="dz-irw dz-wave dz-in" d="M${x+19} ${y-6}Q${x+25} ${y} ${x+19} ${y+6}"/><path class="dz-irw dz-wave dz-in" d="M${x+25} ${y-11}Q${x+34} ${y} ${x+25} ${y+11}"/><path class="dz-tsop" d="M${x-6} ${y-8}H${x+3}V${y-5}a5 5 0 0 1 0 10V${y+8}H${x-6}z"/><path class="dz-glint" d="M${x+4.6} ${y-3.6}a3.6 3.6 0 0 1 2.4 2.2"/></g>${lb(x+24,"IR RX")}</g>`;irB+=`<rect class="dz-irb" x="${x-2}" y="${y-12.5}" width="4" height="25" rx="1.2"/>`}}
  svg+=`<rect class="dz-gw" x="${L.bx0}" y="${L.top}" width="${L.bw}" height="${L.bh}" rx="16"/><text class="dz-gwt" x="${L.cx}" y="${L.top+38}">XZG</text>${irB}`;
  if(svg!==lastScene){$("#dzScene").innerHTML=svg;lastScene=svg}
  // cards
  const cont=$("#dzCards"),seen=new Set();
  const put=(id,cls,col,style,html)=>{let e=cardEls[id];if(!e){e=cardEls[id]=document.createElement("div");e.onclick=ev=>{ev.stopPropagation();if(open.has(id)&&!ev.target.closest(".dz-hd")){open.delete(id);open.add(id)}else open.has(id)?open.delete(id):open.add(id);render()};cont.appendChild(e)}
   seen.add(id);e.className="dz-card "+cls.split(" ").map(x=>"dz-"+x).join(" ")+(open.has(id)?" dz-open":"");e.style.cssText=style+`;--c:var(${col})`;if(e._h!==html){e.innerHTML=html;e._h=html}if(!open.has(id))colH[id]=e.offsetHeight};
  const body=(c,extra="")=>`<div class="dz-hd"><i class="dz-dot"></i><span class="dz-nm">${esc(c.name)}</span><span class="dz-chev">▲</span></div><div class="dz-sm">${esc(c.sum)}</div>${c.sum2?`<div class="dz-sm2">${esc(c.sum2)}</div>`:""}<div class="dz-rows">${extra}${c.rows.map(r=>`<div class="dz-r"><span>${esc(r[0])}</span><span${r[2]?' class="dz-nw"':""}>${esc(r[1])}</span></div>`).join("")||`<div class="dz-r"><span>${esc(c.sum)}</span></div>`}${c.links?`<div class="dz-r">${c.links.map(l=>`<a href="${l[0]}" onclick="event.stopPropagation();loadPage('${l[0]}');return false">${esc(i18next.t(l[1]))} →</a>`).join(" · ")}</div>`:""}</div></div>`;
  for(const o of L.out){const c=o.c,op=open.has(c.id),w=op?Math.min(270,o.s<0?o.card.x-8:W-o.card.x-8):(o.noline?o.rw:Math.min(L.cw,o.s<0?o.card.x-8:W-o.card.x-8));
   put(c.id,c.s+(o.noline?" rad":""),c.col,`left:${o.card.x}px;top:${o.card.y}px;--w:${w}px;--tx:${o.s<0?"-100%":o.noline?"-50%":"0"}`,body(c))}
  const sy=m.sys;put("sys",sy.s+" sys","--dz-fg",`left:${L.cx}px;top:${L.top+50}px;--w:${L.bw-12}px;--tx:-50%`,body(sy,sy.bars.map(b=>`<div class="dz-r"><span>${esc(b[0])}</span><span>${esc(b[3])}</span></div><div class="dz-bar"><i style="width:${Math.min(100,b[1]/b[2]*100)}%"></i></div>`).join("")));
  cardEls.sys.classList.add("dz-below");
  // opened cards float above everything: fixed anchor (their line), may cover each other and other elements, the last opened is on top,
  // but they never leave the stage
  {let z=10;const so=sg.getBoundingClientRect(),oo={};L.out.forEach(q=>oo[q.c.id]=q);for(const id of open){const e=cardEls[id];if(!e)continue;setMode(e,W<560?2:0,W);const q=oo[id];if(q){/* always grows downward from the top edge of its collapsed card */e.style.transform=`translate(${q.s<0?"-100%":q.noline?"-50%":"0"},0)`;e.style.top=(q.card.y-(colH[id]||48))+"px"}if(id==="sys")e.style.setProperty("--w",Math.min(340,W-16)+"px");e.style.zIndex=z++;
    const r=e.getBoundingClientRect(),x=r.left-so.left,y=r.top-so.top;let dx=0,dy=0;
    if(x<6)dx=6-x;else if(x+r.width>W-6)dx=W-6-(x+r.width);
    if(y<6)dy=6-y;else if(y+r.height>H-6)dy=H-6-(y+r.height);
    if(dx||dy){e.style.left=(parseFloat(e.style.left)+dx)+"px";e.style.top=(parseFloat(e.style.top)+dy)+"px"}}}
  for(const k in cardEls)if(!seen.has(k)){cardEls[k].remove();delete cardEls[k]}
}


// ---------- lifecycle (called from functions.js) ----------
let timers=[];
const onRes=()=>paint(),onLang=()=>paint();
function poll(){if(!$("#dzStage"))return;
  fetch(apiParamUrl+"radioInfo").then(r=>r.json()).then(j=>{st.radio=Array.isArray(j)?j:[];paint()}).catch(()=>{});
  if(st.root.irHw)fetch("/api/ir/status").then(r=>r.ok?r.json():Promise.reject()).then(j=>{st.irErr=false;irTake(j)}).catch(()=>{st.irErr=true;paint()}).finally(()=>{st.irReq=0});
  if(st.root.bleOn&&st.root.bleRole!==2)fetch(apiParamUrl+"ble").then(r=>r.json()).then(j=>{st.ble=j;paint()}).catch(()=>{})}
window.dashStop=function(){timers.forEach(clearInterval);timers=[];removeEventListener("resize",onRes);if(window.i18next&&i18next.off)i18next.off("languageChanged",onLang)};
window.dashInit=function(){window.dashStop();lineBorn={};open.clear();cardEls={};lastScene="";const stg=$("#dzStage");if(!stg)return;const mg=$("#dzMsg");if(mg){mg.setAttribute("data-i18n","p.st.dash.nodata");mg.textContent=i18next.t("p.st.dash.nodata");mg.hidden=Object.keys(st.root).length>0}
  stg.onclick=e=>{if(e.target===stg||e.target.id==="dzScene"||e.target.id==="dzCards"){open.clear();render()}};
  fetch(apiParamUrl+"chip").then(r=>r.json()).then(j=>{st.chip=j}).catch(()=>{});
  poll();timers.push(setInterval(poll,10000),setInterval(()=>paint(),1000));addEventListener("resize",onRes);i18next.on("languageChanged",onLang);paint()};
// st.ir from a poll or the ir_status SSE event (pushed by the firmware after every send and receive): a grown counter flashes
// that part for 2.5 s; the first value only sets the baseline (no flash on load).
function irTake(j){const o=st.ir,t=Date.now()+2500;st.ir=j;if(o){if(j.sent>o.sent){st.irTx=t;st.irTxN=(st.irTxN||0)+1;setTimeout(paint,2600)}if(j.received>o.received){st.irRx=t;st.irRxN=(st.irRxN||0)+1;setTimeout(paint,2600)}}paint()}
window.dashIr=function(j){if(st.root.irHw&&j&&"sent"in j)irTake(j)};
window.dashFeed=function(v){const mg=$("#dzMsg");if(mg&&!mg.hidden)mg.hidden=true;Object.assign(st.root,v);if("uptime"in v)st.upAt=Date.now();if(v.irHw&&!st.ir&&!st.irReq){st.irReq=1;poll()}/* the first poll ran before the root status (irHw) was known */if($("#dzStage"))paint()};
})();
