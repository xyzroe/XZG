// Dashboard (main page): gateway in the centre, one thin routed line per enabled connection, a clickable card per line.
// Data: dataReplace() in functions.js feeds root values (dashFeed); radioInfo/ble are polled here. Styles: custom.css (.dz*).
(function(){"use strict";
const MAP={wsta:"sb.wifi",wap:"sb.ap",chan:"p.ne.apCh",auth:"p.ne.wifi.sc",ip:"p.ne.ip",mask:"p.ne.mask",gw:"p.ne.gw",dns:"p.ne.dns",mac:"c.mac",speed:"c.csp",ipv6:"p.ne.ipv6",ssid:"p.ne.wifi.ssid",signal:"p.ne.wifi.rssi",apcl:"p.ne.apCli",
 broker:"p.mq.desc",since:"p.st.mq.since",traffic:"p.st.mq.traffic",laddr:"p.st.wgc.lip",raddr:"p.st.wgc.ed",adv:"p.bl.st.advRate",clients:"p.bl.st.clients",conns:"p.bl.st.connUsed",socket:"p.st.zbc.scc",
 role:"p.uart.rc.role",radio:"p.uart.rc.model",fw:"p.uart.rc.fw",ieee:"p.uart.rc.ieee",up:"p.st.dic.du",cpu:"p.st.dic.cpu",heap:"p.st.dic.ehs",fs:"p.st.dic.efss",temp:"p.st.dic.et",ver:"p.st.c.fv",idf:"p.st.dic.idf",
 chip:"p.st.c.hv",time:"p.st.dic.lt",hw:"p.hw.brd",host:"c.host",nvs:"p.st.dic.ens",psram:"p.st.dic.psr",temp1w:"p.st.dic.et1",gcc:"p.st.dic.gcc",dhcp:"p.ne.dhcp",disc:"c.disconn",linkdown:"c.nc",err:"p.uart.rc.nd",raw:"p.uart.rc.raw"},LIT={tx:"TX",rx:"RX",rtt:"RTT",flash:"Flash"};
const t=k=>MAP[k]?i18next.t(MAP[k]):(LIT[k]||k);
const $=s=>document.querySelector(s);
// ---------- state ----------
let st={root:{},radio:[],chip:{},ble:null,upAt:Date.now()};const open=new Set();
const esc=s=>String(s).replace(/[&<>"]/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]));
const num=v=>typeof v==="number"?v:parseFloat(v);
function dur(ms){if(!(ms>0))return"-";let s=Math.floor(ms/1000),d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return d?`${d}d ${h}h`:h?`${h}h ${m}m`:m?`${m}m ${s%60}s`:`${s}s`}
const ok=v=>v&&v!=="noConn"&&v!=="-";
// ---------- model ----------
function model(){
  const r=Object.assign({},st.root),c=[];if(typeof r.uptime==="number")r.uptime+=Date.now()-st.upAt;const U=r.uptime||0;
  const row=(k,v)=>v===undefined||v===null||v===""||v==="noConn"?null:[t(k),v];
  // only what is enabled in the device config is shown; dashed line = enabled but broken / no link
  if(r.ethEnbl){const on=!!r.ethConn;c.push({id:"lan",name:"LAN",col:"--c-lan",s:on?"ok":"warn",
   sum:on?`${r.ethIp} · ${r.ethSpd} Mb/s`:t("linkdown"),sum2:on?`${t("gw")} ${r.ethGate||"-"}`:"",
   rows:[row("ip",r.ethIp),row("mask",r.ethMask),row("gw",r.ethGate),row("dns",ok(r.ethDns1)?r.ethDns1:null),row("mac",r.ethMac),row("speed",on?r.ethSpd+" Mb/s":null),row("ipv6",ok(r.ethIPv6)?r.ethIPv6:null),[t("dhcp"),i18next.t(r.ethDhcp?"c.en":"c.dis")]]})}
  if(r.wifiEnbl){const on=!!r.wifiConn;c.push({id:"wlan",rad:true,name:t("wsta"),col:"--c-wlan",s:on?"ok":"warn",
   sum:on?`${r.wifiSsid} · ${r.wifiRssi} dBm`:t("disc"),sum2:on?r.wifiIp:(r.wifiSsid||""),
   rows:[row("ssid",r.wifiSsid),row("signal",on?r.wifiRssi+" dBm":null),row("ip",r.wifiIp),row("gw",r.wifiGate),row("dns",ok(r.wifiDns1)?r.wifiDns1:null),row("mac",r.wifiMac),[t("dhcp"),i18next.t(r.wifiDhcp?"c.en":"c.dis")]]})}
  if(r.apState){c.push({id:"ap",rad:true,name:t("wap"),col:"--c-ap",s:"ok",
   sum:`${r.apName} · ${i18next.t("p.st.zbc.sccy",{count:r.apCli||0})}`,sum2:"",
   rows:[row("ssid",r.apName),row("chan",r.apChan),row("auth",r.apAuth),row("apcl",r.apCli||0),row("ip",r.apAddr)]})}
  if(r.wgEn){const on=!!r.wgConnect;c.push({id:"vpn",name:"VPN",col:"--c-vpn",s:on?"ok":"warn",
   sum:on?r.wgDeviceAddr:t("disc"),sum2:r.wgRemoteAddr||"",rows:[row("laddr",r.wgDeviceAddr),row("raddr",r.wgRemoteAddr)]})}
  if(ok(r.mqBroker)){const on=!!r.mqConnect;c.push({id:"mqtt",name:"MQTT",col:"--c-mqtt",s:on?"ok":"warn",
   sum:on?r.mqBroker:t("disc"),sum2:on?`↑${r.mqPublished||0}  ↓${r.mqReceived||0}`:r.mqBroker,rows:[row("broker",r.mqBroker),row("since",on&&r.mqConnectTime?dur(U-r.mqConnectTime):null),row("traffic",`${r.mqPublished||0} / ${r.mqReceived||0}`)]})}
  const roleN={zstack:"Z-Stack",ezsp:"EZSP",raw:"RAW",lora:"LoRa"};
  [1,2].forEach(n=>{const ri=st.radio.find(x=>x.uart===n)||{};if(r["u"+n+"cln"]===undefined||ri.reason==="off")return;/* u{n}cln is only reported when that UART is enabled in the config */const role=ri.role||"raw",raw=role==="raw",cl=r["u"+n+"cln"]||0;
   const s=raw?(cl?"ok":"idle"):ri.busy?"warn":ri.ok?"ok":"err";
   c.push({id:"u"+n,name:"UART"+" "+n,col:"--c-u"+n,s,uart:n,radio:ri.model||"",
    sum:raw?t("raw")+(cl?` · ${cl}`:""):ri.ok?`${roleN[role]||role} · ${ri.model||""}`:t("err"),
    sum2:ri.ok&&!raw?`${ri.rtt!==undefined?ri.rtt+" ms · ":""}↑${r["u"+n+"tx"]||0} ↓${r["u"+n+"rx"]||0} KB`:(raw&&cl?`↑${r["u"+n+"tx"]||0} ↓${r["u"+n+"rx"]||0} KB`:""),
    rows:[row("role",roleN[role]||role),row("radio",ri.model),row("fw",ri.fw&&(ri.fw+(ri.proto?" / "+ri.proto:""))),row("ieee",ri.ieee),row("rtt",ri.rtt!==undefined&&ri.ok?ri.rtt+" ms":null),row("socket",cl),row("since",r["u"+n+"time"]?dur(U-r["u"+n+"time"]):null),row("tx",r["u"+n+"tx"]!==undefined?r["u"+n+"tx"]+" KB":null),row("rx",r["u"+n+"rx"]!==undefined?r["u"+n+"rx"]+" KB":null)]})});
  if(r.bleOn){const b=st.ble;c.push({id:"ble",name:"BLE",col:"--c-ble",s:"ok",
   sum:i18next.t("p.st.zbc.sccy",{count:r.bleCln||0}),sum2:b?`${b.connUsed}/${b.connMax} · ${b.advRate}/s`:"",
   rows:[row("clients",r.bleCln||0),b?row("conns",`${b.connUsed}/${b.connMax}`):null,b?row("adv",b.advRate+"/s"):null]})}
  c.forEach(x=>x.rows=x.rows.filter(Boolean));
  const sys={id:"sys",name:r.deviceId||"XZG",s:r.espCpu>90||num(r.deviceTemp)>80||r.espHeapUsed/r.espHeapSize>.9?"warn":"ok",
   sum:`${t("up")} ${dur(U)}`+(r.deviceTemp?` · ${r.deviceTemp}°C`:""),
   bars:[[t("cpu"),r.espCpu,100,r.espCpu+"%"],[t("heap"),r.espHeapUsed,r.espHeapSize,`${r.espHeapUsed}/${r.espHeapSize} KB`],[t("fs"),r.espFsUsed,r.espFsSize,`${r.espFsUsed}/${r.espFsSize} KB`],[t("nvs"),r.espNvsUsed,r.espNvsSize,`${r.espNvsUsed}/${r.espNvsSize}`]].filter(b=>b[1]!==undefined&&b[2]>0),
   rows:[row("host",r.deviceId),row("hw",r.hwRev),row("chip",r.espModel&&`${r.espModel} · ${r.espCores}× ${r.espFreq} MHz`),row("flash",r.espFlashSize&&`${r.espFlashSize} MB`+(r.espFlashType===1?" (int.)":"")),r.espPsram?row("psram",r.espPsram+" MB"):null,row("temp",r.deviceTemp&&r.deviceTemp+" °C"),row("temp1w",r["1wTemp"]&&r["1wTemp"]+" °C"),row("up",dur(U)),row("ver",r.VERSION),row("idf",r.idfVersion),row("gcc",r.gccVersion),row("time",r.localTime),r.updAvail?[i18next.t("p.st.fu.a",{v:r.updLatest}),""]:null].filter(Boolean)};
  return{c,sys,hw:r.hwRev||"",uarts:c.filter(x=>x.uart),rad:c.filter(x=>x.rad)}}
// ---------- layout ----------
function rp(p,r=9){let d=`M${p[0][0]} ${p[0][1]}`;for(let i=1;i<p.length-1;i++){const[x0,y0]=p[i-1],[x1,y1]=p[i],[x2,y2]=p[i+1],l1=Math.hypot(x1-x0,y1-y0),l2=Math.hypot(x2-x1,y2-y1),k=Math.min(r,l1/2,l2/2);
 d+=`L${x1+(x0-x1)/l1*k} ${y1+(y0-y1)/l1*k}Q${x1} ${y1} ${x1+(x2-x1)/l2*k} ${y1+(y2-y1)/l2*k}`}return d+`L${p.at(-1)[0]} ${p.at(-1)[1]}`}
function antPos(L,m){const items=[{rad:true},...m.uarts],n=items.length,sp=n===2?(L.mobile?58:104):(L.mobile?40:70);return items.map((it,i)=>({it,x:L.cx+(i-(n-1)/2)*sp}))}
function addRad(L,m,out,W){const rx=antPos(L,m)[0].x,cw=Math.min(190,W-16),cxr=Math.max(cw/2+8,Math.min(W-cw/2-8,rx));m.rad.forEach((c,i)=>{out.push({c,noline:true,s:0,sp:1,pts:[[rx,L.top-104],[rx,6]],ex:rx,py:L.top,card:{x:cxr,y:L.top-104-i*46,s:0,rad:true}})})}
function layoutMobile(W,H,m){
  const bw=Math.min(260,Math.max(150,W*.68)),bh=104,cx=W/2,top=196,bot=top+bh,cy=top+bh/2,bx0=cx-bw/2,bx1=cx+bw/2,by={};m.c.forEach(x=>by[x.id]=x);
  const left=["vpn","mqtt","lan"].filter(i=>by[i]),right=["ble","u2","u1"].filter(i=>by[i]),out=[],gap=50,cw=190;
  // ports spread along the bottom edge (never in the corners); every group is a staircase: the outermost port gets the shallowest lane
  const grp=(ids,s,y0)=>ids.forEach((id,i)=>{const k=ids.length,d=Math.min(36,(bw/2-30)/Math.max(1,k-1)),x=s<0?cx-14-(k-1-i)*d:cx+14+(k-1-i)*d,y=bot+36+y0+i*gap,
    edge=s<0?-12:W+12;out.push({c:by[id],sp:1.2+i*.5+(s>0?.3:0),pts:[[x,bot],[x,y],[edge,y]],s,ex:x,py:bot,card:{x:x+s*6,y:y-4,s}})});
  grp(left,-1,0);grp(right,1,26);
  const Lm={bw,bh,cx,cy,top,bot,bx0,bx1,cw,out,mobile:true};addRad(Lm,m,out,W);return Lm}
// per-line route style: g = which way the lane goes (up/down), exit = v (3 corners, leaves through top/bottom) or h (2 corners, leaves sideways),
// xv = extra length of the horizontal run before a vertical exit. Within a group the 'v' line must come first (staircase = no crossings).
const STY={lan:{side:"L",g:"up",exit:"v",xv:10,fy:.14,sp:1.9},vpn:{side:"L",g:"dn",exit:"h",fy:.62,sp:2.3},mqtt:{side:"L",g:"dn",exit:"v",xv:240,fy:.92,sp:1.7},
 u1:{side:"R",g:"up",exit:"v",xv:150,fy:.18,sp:1.4},u2:{side:"R",g:"up",exit:"h",fy:.62,sp:2.1},ble:{side:"R",g:"dn",exit:"v",xv:40,fy:.9,sp:2.6}};
const ORDER=["lan","vpn","mqtt","u1","u2","ble"],XOFF=[26,118,190],GJ=[1,.72,1.2];
function layout(W,H,m){
  if(W<760)return layoutMobile(W,H,m);
  const bw=230,bh=130,cx=W/2,top0=Math.max(H*.5-bh/2,240),top=Math.min(top0,H-bh-170),bot=top+bh,cy=top+bh/2,bx0=cx-bw/2,bx1=cx+bw/2,cw=Math.min(220,Math.max(160,W/5)),by={};
  m.c.forEach(x=>by[x.id]=x);const out=[],G=Math.min(84,Math.max(66,(top-80)/2));
  for(const side of["L","R"]){const s=side==="L"?-1:1,ex=side==="L"?bx0:bx1,ids=ORDER.filter(i=>by[i]&&STY[i].side===side),
    up=ids.filter(i=>STY[i].g==="up"),dn=ids.filter(i=>STY[i].g==="dn"),all=[...up,...dn],n=all.length;
   all.forEach((id,i)=>{const sty=STY[id],isUp=sty.g==="up",grp=isUp?up:dn,j=isUp?up.indexOf(id):dn.length-1-dn.indexOf(id),k=grp.length-1-j,
     py=top+16+sty.fy*(bh-32)+(n>1?0:0),xa=ex+s*(XOFF[j]),lane=40+k*G*GJ[j%3]+(sty.exit==="h"?(j?10:0):0),
     ya=isUp?top-lane:bot+lane,edge=s<0?-12:W+12,pts=[[ex,py],[xa,py],[xa,ya]];
     if(sty.exit==="v"){let xv=xa+s*(cw+34+Math.max(0,sty.xv||0));xv=s<0?Math.max(26,xv):Math.min(W-26,xv);pts.push([xv,ya],[xv,isUp?-12:H+12])}else pts.push([edge,ya]);
     out.push({c:by[id],sp:sty.sp,pts,s,ex,py,card:{x:xa+s*14,y:ya-5,s}})})}
  const Ld={bw,bh,cx,cy,top,bot,bx0,bx1,cw,out};addRad(Ld,m,out,W);return Ld}
// ---------- render ----------
function setMode(e,m,W){e.classList.toggle("dz-wide",m===1);e.classList.toggle("dz-cmp",m===2);e.style.setProperty("--w",(m===1?Math.min(440,W-24):m===2?Math.min(226,W-16):Math.min(260,W-16))+"px")}
let lastScene="",cardEls={};
function paint(force){requestAnimationFrame(()=>render(force))}
function render(force){
  const sg=$("#dzStage");if(!sg)return;const m=model(),W=Math.max(sg.parentElement.clientWidth,340),nl=m.c.filter(x=>!x.rad).length,Hb=Math.max(innerHeight-Math.round(sg.getBoundingClientRect().top+scrollY)-6,W<760?196+104+60+Math.ceil(nl/2)*58+130:560),H=Hb+(W<760?Math.min(open.size,3)*240:Math.max(0,open.size-3)*140);sg.classList.toggle("dz-m",W<760);sg.style.width=W+"px";sg.style.height=H+"px";const L=layout(W,Hb,m),mk=["svg"];let svg="";
  // lines
  for(const o of L.out.filter(q=>!q.noline))svg+=`<g class="dz-${o.c.s}${open.has(o.c.id)?" dz-sel":""}" style="color:var(${o.c.col})"><path class="dz-base" stroke="currentColor" d="${rp(o.pts)}"/>${o.c.s==="ok"?`<path class="dz-flow" style="animation-duration:${o.sp||1.6}s" stroke="currentColor" d="${rp(o.pts)}"/>`:""}<circle cx="${o.ex}" cy="${o.py}" r="3.5" fill="currentColor"/></g>`;
  // gateway + antennas
  const wl=m.rad.find(x=>x.id==="wlan"),ap=m.rad.find(x=>x.id==="ap"),bl=m.c.find(x=>x.id==="ble"),y1=L.top-52;
  antPos(L,m).forEach(({it,x})=>{
   if(it.rad){const arcs=(c,k,st)=>c?`<g class="${st==="ok"?"dz-live":""}" style="color:var(${c.col})"><path class="dz-wave${st==="ok"?"":" dz-st"}" stroke="currentColor" d="M${x-7*k} ${y1-5*k}Q${x} ${y1-12*k} ${x+7*k} ${y1-5*k}"/><path class="dz-wave${st==="ok"?"":" dz-st"}" stroke="currentColor" d="M${x-12*k} ${y1-8*k}Q${x} ${y1-20*k} ${x+12*k} ${y1-8*k}"/></g>`:"";
    svg+=`<g style="color:var(--dz-dim)"><line class="dz-ant" stroke="currentColor" x1="${x}" y1="${L.top}" x2="${x}" y2="${y1}"/><circle cx="${x}" cy="${y1}" r="4" fill="currentColor"/></g>${arcs(bl,.9,bl&&bl.s)}${arcs(ap,1.5,ap&&ap.s)}${arcs(wl,2.1,wl&&wl.s)}`;return}
   const u=it;svg+=`<g class="${u.s==="ok"?"dz-live":""}" style="color:var(${u.col})"><line class="dz-ant" stroke="currentColor" x1="${x}" y1="${L.top}" x2="${x}" y2="${y1}"/><circle cx="${x}" cy="${y1}" r="4" fill="currentColor"/>
   <path class="dz-wave" stroke="currentColor" d="M${x-9} ${y1-6}Q${x} ${y1-15} ${x+9} ${y1-6}"/><path class="dz-wave" stroke="currentColor" d="M${x-15} ${y1-9}Q${x} ${y1-24} ${x+15} ${y1-9}"/>
   <text class="dz-antl" x="${x}" y="${y1-30}">${L.mobile?"":esc(u.radio)}</text></g>`});
  svg+=`<rect class="dz-gw" x="${L.bx0}" y="${L.top}" width="${L.bw}" height="${L.bh}" rx="16"/><text class="dz-gwt" x="${L.cx}" y="${L.mobile?L.top+38:L.cy+8}">XZG</text>${L.mobile?"":`<text class="dz-gws" x="${L.cx}" y="${L.cy+32}">${esc(m.hw)}</text>`}`;
  if(svg!==lastScene){$("#dzScene").innerHTML=svg;lastScene=svg}
  // cards
  const cont=$("#dzCards"),seen=new Set();
  const put=(id,cls,col,style,html)=>{let e=cardEls[id];if(!e){e=cardEls[id]=document.createElement("div");e.onclick=ev=>{ev.stopPropagation();open.has(id)?open.delete(id):open.add(id);render()};cont.appendChild(e)}
   seen.add(id);e.className="dz-card "+cls.split(" ").map(x=>"dz-"+x).join(" ")+(open.has(id)?" dz-open":"");e.style.cssText=style+`;--c:var(${col})`;if(e._h!==html){e.innerHTML=html;e._h=html}};
  const body=(c,extra="")=>`<div class="dz-hd"><i class="dz-dot"></i><span class="dz-nm">${esc(c.name)}</span><span class="dz-chev">▲</span></div><div class="dz-sm">${esc(c.sum)}</div>${c.sum2?`<div class="dz-sm2">${esc(c.sum2)}</div>`:""}<div class="dz-rows">${extra}${c.rows.map(r=>`<div class="dz-r"><span>${esc(r[0])}</span><span>${esc(r[1])}</span></div>`).join("")||`<div class="dz-r"><span>${esc(c.sum)}</span></div>`}</div>`;
  for(const o of L.out){const c=o.c,op=open.has(c.id),w=op?Math.min(270,o.s<0?o.card.x-8:W-o.card.x-8):(o.noline?Math.min(190,W-24):Math.min(L.cw,o.s<0?o.card.x-8:W-o.card.x-8));
   put(c.id,c.s+(o.noline?" rad":""),c.col,`left:${o.card.x}px;top:${o.card.y}px;--w:${w}px;--tx:${o.s<0?"-100%":o.noline?"-50%":"0"}`,body(c))}
  const sy=m.sys;put("sys",sy.s+" sys","--dz-fg",L.mobile?`left:${L.cx}px;top:${L.top+50}px;--w:${L.bw-12}px;--tx:-50%`:`left:${L.cx}px;top:${L.bot+16}px;--w:300px;--tx:-50%`,body(sy,sy.bars.map(b=>`<div class="dz-r"><span>${esc(b[0])}</span><span>${esc(b[3])}</span></div><div class="dz-bar"><i style="width:${Math.min(100,b[1]/b[2]*100)}%"></i></div>`).join("")));
  cardEls.sys.classList.add("dz-below");
  // opened cards (any number): each one is placed touching its own line (sliding along the route) at the nearest spot that
  // does not cover a collapsed card, another open card, the gateway, the toolbar or leave the screen
  if(open.size){const so=sg.getBoundingClientRect(),R=x=>{const r=x.getBoundingClientRect();return{x:r.left-so.left,y:r.top-so.top,w:r.width,h:r.height}},hit=(a,b)=>a.x<b.x+b.w+6&&b.x-6<a.x+a.w&&a.y<b.y+b.h+6&&b.y-6<a.y+a.h,
   inb=r=>r.x>=6&&r.y>=8&&r.x+r.w<=W-6&&r.y+r.h<=H-6,ob=[{x:L.bx0-10,y:L.top-110,w:L.bw+20,h:L.bh+112}];
   for(const k in cardEls)if(!open.has(k))ob.push(R(cardEls[k]));
   const put2=(e,x,y)=>{e.style.left=x+"px";e.style.top=y+"px";e.style.transform="none"};
   if(open.has("sys")){const e=cardEls.sys,me=R(e);let r={x:L.cx-me.w/2,y:L.bot+16,w:me.w,h:me.h};
    if(!inb(r)||ob.some(q=>hit(r,q))){let bd=1e12;for(let x=8;x<=W-8-me.w;x+=12)for(let y=8;y<=H-8-me.h;y+=12){const c={x,y,w:me.w,h:me.h};if(!inb(c)||ob.some(q=>hit(c,q)))continue;const d=Math.hypot(x-r.x,y-r.y);if(d<bd){bd=d;r=c}}}
    put2(e,r.x,r.y);ob.push(r)}
   for(const o of L.out){if(!open.has(o.c.id))continue;const e=cardEls[o.c.id],pts=o.pts;let pref=14;for(let i=0;i<Math.min(2,pts.length-1);i++)pref+=Math.hypot(pts[i+1][0]-pts[i][0],pts[i+1][1]-pts[i][1]);
    let best=null,bs=1e12,bm=0;
    for(const mode of(o.c.rows.length>4&&W>=560?[0,2,1]:[0,2])){setMode(e,mode,W);const me=R(e),w=me.w,h=me.h;let acc=0;
     for(let i=0;i<pts.length-1;i++){const a=pts[i],b=pts[i+1],len=Math.hypot(b[0]-a[0],b[1]-a[1]);
      for(let t=0;t<=len;t+=14){const x=a[0]+(b[0]-a[0])*t/len,y=a[1]+(b[1]-a[1])*t/len,d=Math.abs(acc+t-pref),cs=[];
       if(a[1]===b[1]){for(const lx of[x,x-w])for(const ty of[y-6-h,y+6])cs.push([lx,ty])}else for(const ty of[y,y-h])for(const lx of[x+8,x-8-w])cs.push([lx,ty]);
       for(const[lx,ty]of cs)for(let k=0;k<=9;k++)for(const sg of(k?[-1,1]:[0])){const r={x:lx,y:ty+sg*k*22,w,h};if(!inb(r))continue;const sc=d/14+mode*3+k*2.5+ob.filter(q=>hit(r,q)).length*400;if(sc<bs){bs=sc;best=r;bm=mode}}}
      acc+=len}}
    if(bs>=400){/* nothing free next to the line: nearest free spot anywhere */let gd=1e12;for(const mode of(W>=560?[0,2,1]:[0,2])){setMode(e,mode,W);const me=R(e);
      for(let x=6;x<=W-6-me.w;x+=12)for(let y=8;y<=H-6-me.h;y+=12){const r={x,y,w:me.w,h:me.h};if(ob.some(q=>hit(r,q)))continue;const d=Math.hypot(x-o.card.x,y-o.card.y)+mode*40;if(d<gd){gd=d;best=r;bm=mode}}}}
    setMode(e,bm,W);
    if(best){put2(e,best.x,best.y);ob.push(best)}}}
  for(const k in cardEls)if(!seen.has(k)){cardEls[k].remove();delete cardEls[k]}
}


// ---------- lifecycle (called from functions.js) ----------
let timers=[];
const onRes=()=>paint(),onLang=()=>paint();
function poll(){if(!$("#dzStage"))return;
  fetch(apiParamUrl+"radioInfo").then(r=>r.json()).then(j=>{st.radio=j;paint()}).catch(()=>{});
  if(st.root.bleOn)fetch(apiParamUrl+"ble").then(r=>r.json()).then(j=>{st.ble=j;paint()}).catch(()=>{})}
window.dashStop=function(){timers.forEach(clearInterval);timers=[];removeEventListener("resize",onRes);if(window.i18next&&i18next.off)i18next.off("languageChanged",onLang)};
window.dashInit=function(){window.dashStop();open.clear();cardEls={};lastScene="";const stg=$("#dzStage");if(!stg)return;
  stg.onclick=e=>{if(e.target===stg||e.target.id==="dzScene"||e.target.id==="dzCards"){open.clear();render()}};
  fetch(apiParamUrl+"chip").then(r=>r.json()).then(j=>{st.chip=j}).catch(()=>{});
  poll();timers.push(setInterval(poll,10000),setInterval(()=>paint(),1000));addEventListener("resize",onRes);i18next.on("languageChanged",onLang);paint()};
window.dashFeed=function(v){Object.assign(st.root,v);if("uptime"in v)st.upAt=Date.now();if($("#dzStage"))paint()};
})();
