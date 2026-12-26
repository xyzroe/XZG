/* XZG dashboard v2 (/dash). All user-visible text goes through i18next (websrc/json/*.json); see docs/DASHBOARD.md */
"use strict";
const $=s=>document.querySelector(s);
const t=(k,o)=>i18next.t(k,o);
const THR={temp:[70,85],cpu:[70,90],ram:[75,90],fs:[80,90],nvs:[90,95]};          // warn, err thresholds
const num=v=>typeof v==="number"&&isFinite(v)?v:(typeof v==="string"&&v.trim()!==""&&isFinite(+v)?+v:undefined);
const lvl=(v,th)=>v>=th[1]?"err":v>=th[0]?"warn":"ok";
const HWS=["p.uart.rc.unk","p.db.hwa","p.db.hwc","p.db.hwm","p.db.hwu"];
const dur=ms=>{const s=Math.max(0,Math.floor(ms/1000)),u=k=>t("p.db.u"+k);
  return s>=86400?Math.floor(s/86400)+u("d")+" "+Math.floor(s%86400/3600)+u("h"):s>=3600?Math.floor(s/3600)+u("h")+" "+Math.floor(s%3600/60)+u("m"):Math.floor(s/60)+u("m")+" "+s%60+u("s")};

/* ---------- the ONLY place that knows device field names (keys: api-truth.md) ---------- */
function adapt(r,radioInfo,chip){
  r=r||{};chip=chip||{};const G=[],radios=[];
  const nz=v=>v==="noConn"?"—":v;                 // device sends "noConn" for absent addresses
  const yn=v=>t(v?"c.en":"c.dis");
  const yes=v=>t(v?"p.db.yes":"p.db.no");
  const row=(k,v,cls)=>v===undefined||v===null||v===""?null:[t(k)+":",String(v),cls];
  const rows=a=>a.filter(Boolean);
  const cli=n=>t("p.ne.apCli")+": "+n;
  const upMs=num(r.uptime);

  /* ethernet: whole block only when ethEnbl */
  if(r.ethEnbl){const on=!!r.ethConn;
    G.push({id:"eth",ic:"i-lan",title:t("p.st.te"),state:on?"ok":"err",
      summ:on?[r.ethSpd!==undefined?r.ethSpd+" Mb/s":"",nz(r.ethIp)].filter(Boolean):[t("c.nc")],
      rows:rows([row("c.cst",t(on?"c.conn":"c.disconn")),
        r.ethSpd!==undefined?row("c.csp",r.ethSpd+" Mb/s"):null,
        r.ethDhcp!==undefined?row("p.ne.dhcp",yn(r.ethDhcp)):null,
        r.ethIp!==undefined?row("p.ne.ip",nz(r.ethIp)):null,
        r.ethMask!==undefined?row("p.ne.mask",nz(r.ethMask)):null,
        r.ethGate!==undefined?row("p.ne.gw",nz(r.ethGate)):null,
        r.ethDns1!==undefined?row("p.ne.dns",r.ethDns2&&r.ethDns2!=="0.0.0.0"?r.ethDns1+" · "+r.ethDns2:r.ethDns1):null,
        r.ethIPv6!==undefined?row("p.ne.ipv6",nz(r.ethIPv6)):null,
        r.ethMac!==undefined?row("c.mac",r.ethMac):null])});}

  /* access point: block only when the AP is up */
  if(r.apState!==undefined){
    G.push({id:"ap",ic:"i-wifi",title:t("p.ne.ap"),state:"ok",
      summ:[r.apName||t("p.st.wc.map"),r.apCli!==undefined?cli(r.apCli):""],
      rows:rows([row("c.mode",r.apState===2?t("p.ne.apBr"):t("p.st.wc.map")),
        r.apName!==undefined?row("p.ne.wifi.ssid",r.apName):null,
        r.apChan!==undefined?row("p.ne.apCh",r.apChan):null,
        r.apAuth!==undefined?row("p.ne.wifi.sc",r.apAuth):null,
        r.apCli!==undefined?row("p.ne.apCli",r.apCli):null,
        r.apAddr!==undefined?row("p.ne.ip",r.apAddr):null])});}

  /* wifi: whole block only when wifiEnbl */
  if(r.wifiEnbl){const on=!!r.wifiConn,rssi=num(r.wifiRssi);
    const sig=!on||rssi===undefined?0:rssi>-55?4:rssi>-65?3:rssi>-75?2:rssi>-85?1:0;
    G.push({id:"wifi",ic:"i-wifi",title:t("p.st.tw"),state:!on?"warn":sig<=1?"warn":"ok",signal:sig,
      summ:on?[r.wifiSsid||"",rssi!==undefined?rssi+" dBm":""].filter(Boolean):[r.wifiSsid||t("c.connecting")+"…"],
      rows:rows([row("c.cst",t(on?"c.conn":"c.connecting")),
        r.wifiMode!==undefined?row("c.mode",r.wifiMode===1?t("p.st.wc.mcl"):String(r.wifiMode)):null,
        r.wifiSsid!==undefined?row("p.ne.wifi.ssid",r.wifiSsid):null,
        r.wifiDhcp!==undefined?row("p.ne.dhcp",yn(r.wifiDhcp)):null,
        r.wifiIp!==undefined?row("p.ne.ip",nz(r.wifiIp)):null,
        r.wifiMask!==undefined?row("p.ne.mask",nz(r.wifiMask)):null,
        r.wifiGate!==undefined?row("p.ne.gw",nz(r.wifiGate)):null,
        r.wifiDns1!==undefined?row("p.ne.dns",r.wifiDns1):null,
        r.wifiIPv6!==undefined?row("p.ne.ipv6",nz(r.wifiIPv6)):null,
        r.wifiRssi!==undefined?row("p.ne.wifi.rssi",on&&rssi!==undefined?rssi+" dBm":nz(r.wifiRssi)):null,
        r.wifiMac!==undefined?row("c.mac",r.wifiMac):null])});}

  /* wireguard: wgInit/wgConnect/... keys only when wgEnable */
  if(r.wgEn||r.wgInit!==undefined){const init=!!r.wgInit,cn=!!r.wgConnect;
    G.push({id:"wg",ic:"i-vpn",title:t("p.st.wgc.tt"),state:cn?"ok":init?"warn":"err",
      summ:[cn?(r.wgDeviceAddr||t("c.conn")):init?t("p.db.hs")+"…":t("c.disconn")],
      rows:rows([r.wgInit!==undefined?row("c.init",yes(init)):null,
        row("c.cst",t(cn?"c.conn":init?"p.db.hs":"c.disconn")),
        r.wgDeviceAddr!==undefined?row("p.st.wgc.lip",r.wgDeviceAddr):null,
        r.wgRemoteAddr!==undefined?row("p.st.wgc.ed",r.wgRemoteAddr):null])});}

  /* mqtt: broker "-" or empty == disabled (root has no mqttEnable flag) */
  if(typeof r.mqBroker==="string"&&r.mqBroker!=="-"&&r.mqBroker!==""){const on=!!r.mqConnect;
    const ct=num(r.mqConnectTime);
    G.push({id:"mqtt",ic:"i-mqtt",title:t("l.mq"),state:on?"ok":"err",
      summ:[r.mqBroker,"↑"+(num(r.mqPublished)||0)+" ↓"+(num(r.mqReceived)||0)],
      rows:rows([row("c.cst",t(on?"c.conn":"c.disconn")),
        row("p.mq.broker.n",r.mqBroker),
        on&&upMs!==undefined&&ct!==undefined&&ct>0?row("p.st.mq.since",dur(upMs-ct)):null,
        r.mqPublished!==undefined||r.mqReceived!==undefined?row("p.st.mq.traffic",(num(r.mqPublished)||0)+" / "+(num(r.mqReceived)||0)):null])});}

  /* ble: card only when enabled (bleOn=1), like the other optional cards */
  if(r.bleOn){
    G.push({id:"ble",ic:"i-ble",title:t("l.bl"),state:"ok",
      summ:[r.bleCln!==undefined?cli(r.bleCln):t("c.en")],
      rows:rows([row("c.cst",t("c.en")),
        r.bleCln!==undefined?row("p.ne.apCli",r.bleCln):null])});}

  /* radios: radioInfo[] entries with role "raw" are unconfigured uarts */
  for(const x of Array.isArray(radioInfo)?radioInfo:[]){
    if(!x||x.role==="raw")continue;
    const ty=String(x.type||"").toLowerCase();
    const fam=ty==="znp"?["Zigbee","Z-Stack"]:ty==="ezsp"?["Zigbee","EmberZNet"]:[String(x.role||"?").toUpperCase()];
    const st=x.busy?"warn":x.ok?"ok":"off",sv=t(x.busy?"p.db.busy":x.ok?"p.db.act":"p.db.inact");
    const unk=t("p.uart.rc.unk");
    radios.push({n:x.uart,mast:true,ic:"i-ant",title:t("p.db.mod",{n:x.uart}),state:st,
      summ:[x.model||unk,sv],
      rows:rows([row("p.uart.rc.model",x.model||unk),
        row("p.db.type",fam.join(" / ")),
        row("c.cst",sv,st),
        !x.ok&&x.reason?row("p.db.why",x.reason):null,
        x.valid!==undefined?row("p.db.valid",yes(x.valid)):null,
        x.fw!==undefined?row("p.uart.rc.fw",x.fw):null,
        x.proto!==undefined?row("p.uart.rc.proto",x.proto):null,
        x.ieee?row("p.uart.rc.ieee",x.ieee):null,
        num(x.rtt)!==undefined?row("p.db.rtt",x.rtt+" ms"):null,
        num(x.age)!==undefined?row("p.uart.rc.upd",t("p.uart.rc.ago",{s:x.age})):null,
        x.modelErr?row("p.db.merr",x.modelErr):null,
        ty==="znp"&&x.product!==undefined?row("p.db.prod",x.product):null,
        ty==="znp"&&x.transport!==undefined?row("p.db.trn",x.transport):null,
        ty==="znp"&&x.cap!==undefined?row("p.db.cap",x.cap):null,
        ty==="ezsp"&&x.stackType!==undefined?row("p.db.stk",x.stackType):null,
        ty==="ezsp"&&x.build!==undefined?row("p.db.bld",x.build):null,
        ty==="ezsp"&&x.board?row("p.hw.brd",x.board):null])});}

  /* uart bridge + radio flashing (root keys u1.../u2...) */
  let bridge=null;
  const uu=N=>{const c=r["u"+N+"cln"];return c===undefined?null:{cln:c,
    time:num(r["u"+N+"time"]),tx:r["u"+N+"tx"],rx:r["u"+N+"rx"],
    rst:r["u"+N+"rstLvl"],bsl:r["u"+N+"bslLvl"],busy:r["u"+N+"pinBusy"]}};
  const u1=uu(1),u2=uu(2);
  if(r.connectedSocketStatus!==undefined||r.flashMode!==undefined||u1||u2){
    const flash=!!r.flashMode,pinBusy=!!((u1&&u1.busy)||(u2&&u2.busy));
    const tot=num(r.connectedSocketStatus)||0;
    const ur=N=>{const x=N===1?u1:u2;if(!x)return[];
      const rw=(k,v)=>["U"+N+" \u00b7 "+t(k)+":",String(v)];
      return rows([rw("p.ne.apCli",x.cln),
        x.time!==undefined?rw("p.st.zbc.su",x.time>0?dur(x.time):"—"):null,
        x.tx!==undefined?rw("p.uart.traffic",x.tx+" / "+x.rx+" KiB"):null,
        x.rst!==undefined?rw("p.db.pins","RST "+x.rst+" · BSL "+x.bsl):null,
        x.busy?rw("p.db.busy",t("p.db.yes")):null])};
    bridge={id:"br",ic:"i-sys",title:t("p.db.br"),
      state:flash||pinBusy?"warn":tot>0?"ok":"off",
      summ:[flash?t("p.to.fm"):cli(tot)+(pinBusy?" · "+t("p.db.busy"):"")],
      rows:rows([r.connectedSocketStatus!==undefined?row("p.ne.apCli",tot):null,
        r.flashMode!==undefined?row("p.to.fm",yn(flash)):null,
        ...ur(1),...ur(2)])};}

  /* device info + gauges (sys card) */
  const tempC=num(r.deviceTemp),cpuPct=num(r.espCpu);
  const ramPct=num(r.espHeapSize)?num(r.espHeapUsed)/r.espHeapSize*100:undefined;
  const fsPct=num(r.espFsSize)?num(r.espFsUsed)/r.espFsSize*100:undefined;
  const nvsPct=num(r.espNvsSize)?num(r.espNvsUsed)/r.espNvsSize*100:undefined;
  const gauges=[],gl=k=>t(k)+":";
  if(tempC!==undefined)gauges.push({key:"temp",ic:"i-therm",l:gl("p.st.dic.et"),v:tempC.toFixed(1)+" °C",st:lvl(tempC,THR.temp),f:Math.min(1,Math.max(0,(tempC-20)/80))});
  if(cpuPct!==undefined)gauges.push({key:"cpu",ic:"i-cpu",l:gl("p.st.dic.cpu"),v:Math.round(cpuPct)+" %",st:lvl(cpuPct,THR.cpu),bar:cpuPct});
  if(ramPct!==undefined)gauges.push({key:"ram",ic:"i-batt",l:gl("p.st.dic.ehs"),v:Math.round(ramPct)+" %",st:lvl(ramPct,THR.ram),f:Math.min(1,ramPct/100)});
  if(fsPct!==undefined)gauges.push({key:"fs",ic:"i-fs",l:gl("p.st.dic.efss"),v:Math.round(fsPct)+" %",st:lvl(fsPct,THR.fs),bar:fsPct});
  if(nvsPct!==undefined)gauges.push({key:"nvs",ic:"i-fs",l:gl("p.st.dic.ens"),v:Math.round(nvsPct)+" %",st:lvl(nvsPct,THR.nvs),bar:nvsPct});
  if(upMs!==undefined)gauges.push({key:"up",ic:"i-clock",l:gl("p.st.dic.du"),v:dur(upMs),st:"info"});
  const oneW=num(r["1wTemp"]);
  const dl=/^downloading/.test(r.updState||"");
  let dst="ok";
  for(const g of gauges)if(g.st==="err")dst="err";else if(g.st==="warn"&&dst==="ok")dst="warn";
  if((r.updState==="error"||r.fsStale)&&dst==="ok")dst="warn";
  const updTxt=s=>{const k="p.to.fu.st."+s;return i18next.exists(k)?t(k):s};
  const dev={id:"dev",ic:"i-sys",title:t("p.ge.dev"),state:dst,gauges,
    summ:[r.hwRev||r.espModel||chip.model||"XZG",r.VERSION?t("p.st.c.fv")+" "+r.VERSION:""].filter(Boolean),
    rows:rows([r.hwRev?row("p.st.c.hv",r.hwRev):null,
      (r.espModel||chip.model)?row("p.st.dic.dm",r.espModel||chip.model):null,
      r.VERSION?row("p.st.c.fv",r.VERSION):null,
      r.idfVersion?row("p.st.dic.idf",r.idfVersion):null,
      r.gccVersion?row("p.st.dic.gcc",r.gccVersion):null,
      r.hwStatus!==undefined?row("p.db.hwd",HWS[r.hwStatus]?t(HWS[r.hwStatus]):r.hwStatus):null,
      r.deviceId?row("c.host",r.deviceId):null,
      r.espCores!==undefined||r.espFreq!==undefined?row("p.st.dic.ef",[r.espCores!==undefined?r.espCores+" "+t("p.st.dic.cs"):"",r.espFreq!==undefined?r.espFreq+" MHz":""].filter(Boolean).join(" · ")):null,
      r.espFlashSize!==undefined?row("p.db.flash",r.espFlashSize+" MB"+(r.espFlashType===1?" "+t("p.st.dic.efti"):r.espFlashType===2?" "+t("p.st.dic.efte"):"")):null,
      num(r.espHeapSize)!==undefined?row("p.st.dic.ehs",num(r.espHeapUsed)+" / "+num(r.espHeapSize)+" KiB"):null,
      num(r.espFsSize)?row("p.st.dic.efss",num(r.espFsUsed)+" / "+num(r.espFsSize)+" KiB"):null,
      num(r.espNvsSize)!==undefined?row("p.st.dic.ens",num(r.espNvsUsed)+" / "+num(r.espNvsSize)+" "+t("p.st.dic.ent")):null,
      oneW!==undefined?row("p.st.dic.et1",oneW.toFixed(1)+" °C"):null,
      r.ledPwrOn!==undefined?row("p.ge.led.pwr",yn(r.ledPwrOn)):null,
      r.ledModeOn!==undefined?row("p.ge.led.mode",yn(r.ledModeOn)):null,
      r.nightActive!==undefined?row("p.ge.led.night",yn(r.nightActive)):null,
      r.updState!==undefined?row("p.to.fu.h",updTxt(r.updState)+(dl?" "+(num(r.updProgress)||0)+" %":"")):null,
      r.updAvail?row("p.to.fu.lat",r.updLatest||"?"):null,
      r.fsStale?row("p.db.web",t("p.st.fu.fs")):null,
      r.logOn!==undefined||r.logBad!==undefined?row("p.db.sinks",t("p.db.sinkv",{on:num(r.logOn)||0,bad:num(r.logBad)||0})):null]),
    time:r.localTime};

  /* hub health */
  let hh="ok";
  const worse=s=>{if(s==="err")hh="err";else if(s==="warn"&&hh==="ok")hh="warn"};
  for(const g of G)worse(g.state);
  for(const x of radios)if(x.state!=="ok")worse("warn");
  if(bridge)worse(bridge.state);
  worse(dst);
  if(!radios.length&&hh==="ok")hh="warn";
  return{hub:{name:r.deviceId||"XZG",version:r.VERSION,health:hh},
    net:G,sys:dev,radios,bridge,logs:[]};
}

/* ---------- tiny DOM helpers: patch, never rebuild ---------- */
const NS="http://www.w3.org/2000/svg";
function h(tag,cls,txt){const e=document.createElement(tag);if(cls)e.className=cls;if(txt!==undefined&&txt!==null)e.textContent=txt;return e}
function ico(id){const s=document.createElementNS(NS,"svg");s.setAttribute("class","ic ic-"+id);s.setAttribute("viewBox","0 0 24 24");
  const u=document.createElementNS(NS,"use");u.setAttribute("href","#"+id);s.appendChild(u);return s}
const T=(e,v)=>{v=v==null?"":String(v);if(e.textContent!==v)e.textContent=v};
const S=(e,s)=>{if(e.dataset.s!==s)e.dataset.s=s};
const V=(e,k,v)=>{if(e.style.getPropertyValue(k)!==v)e.style.setProperty(k,v)};
// keyed list: items[{key,...}] -> existing nodes reused, order kept
function list(box,items,make,upd){const have=new Map([...box.children].map(c=>[c.dataset.k,c]));
  const keep=new Set();items.forEach((it,i)=>{keep.add(String(it.key));let el=have.get(String(it.key));
    if(!el){el=make(it);el.dataset.k=it.key}upd(el,it);if(box.children[i]!==el)box.insertBefore(el,box.children[i]||null)});
  for(const[k,el]of have)if(!keep.has(k)&&!el.classList.contains("empty"))el.remove()}
function empty(box,txt){let e=box.querySelector(".empty");if(!txt){if(e)e.remove();return}
  if(!e){e=h("div","empty");box.prepend(e)}T(e,txt)}

/* ---------- groups: compact header, full rows on click; hover tooltip ---------- */
const OPEN=new Set();
document.addEventListener("click",e=>{const b=e.target.closest(".gh");if(!b)return;
  const g=b.closest(".grp"),open=g.classList.toggle("open");
  b.setAttribute("aria-expanded",String(open));
  const k=g.dataset.k;if(k)open?OPEN.add(k):OPEN.delete(k)});
function makeGrp(it){const mod=!!it.mast,g=mod?h("div","mod grp"):h("div","grp");
  const b=h("button","gh");b.type="button";b.setAttribute("aria-expanded","false");
  b.append(h("i","dot"));
  if(it.ic)b.append(ico(it.ic));
  b.append(h("b","gt"),h("span","gs"));
  if(it.id==="wifi"){const s=ico("i-bars");s.classList.add("sig");b.append(s)}
  b.append(h("i","chev"));
  const gr=h("div","gr");
  if(mod){const mi=h("div","mi");mi.append(b,gr);
    const mv=h("div","mv");mv.append(document.importNode($("#mast").content.firstElementChild,true));
    g.append(mi,mv)}
  else g.append(b,gr);
  if(OPEN.has(String(it.key))){g.classList.add("open");b.setAttribute("aria-expanded","true")}
  return g}
function updHead(el,it){S(el,it.state);T(el.querySelector(".gt"),it.title);
  T(el.querySelector(".gs"),(it.summ||[]).filter(Boolean).join(" \u00b7 "));
  const gh=el.querySelector(".gh"),tip=(it.rows||[]).map(r=>r[0]+" "+r[1]).join("\n");
  if(gh.title!==tip)gh.title=tip;
  if(it.id==="wifi"){const s=el.querySelector(".sig");if(s)for(let i=1;i<=4;i++)V(s,"--o"+i,i<=(it.signal||0)?"1":".2")}}
const kvMake=()=>{const d=h("div","kv");d.append(h("span"),h("span"));return d};
const kvUpd=(e,x)=>{T(e.firstChild,x.k);const v=e.lastChild;T(v,x.v);v.className=x.cls||""};
function updGrp(el,it){updHead(el,it);
  list(el.querySelector(".gr"),(it.rows||[]).map(r=>({key:r[0],k:r[0],v:String(r[1]),cls:r[2]})),kvMake,kvUpd)}
const gmake=it=>{const r=h("div","m");r.append(ico(it.ic),h("b"),h("span","v"));
  if(it.bar!==undefined){const b=h("div","bar");b.append(h("i"));r.append(b)}return r};
const gupd=(el,it)=>{S(el,it.st);T(el.querySelector("b"),it.l);T(el.querySelector(".v"),it.v);
  if(it.f!==undefined)V(el.querySelector("svg"),"--f",it.f.toFixed(2));
  if(it.bar!==undefined)V(el.querySelector(".bar i"),"--w",Math.min(100,it.bar).toFixed(0)+"%")};

function renderNet(box,gs){list(box,gs.map(x=>Object.assign({},x,{key:x.id})),makeGrp,updGrp);
  $("#c-net").hidden=!gs.length}
function renderSys(box,s){list(box,[Object.assign({},s,{key:"dev"})],it=>{
    const g=makeGrp(it),gr=g.querySelector(".gr");
    gr.append(h("div","ms2"),h("div","kvs"),h("div","clock"));return g},
  (el,it)=>{updHead(el,it);
    list(el.querySelector(".ms2"),it.gauges||[],gmake,gupd);
    list(el.querySelector(".kvs"),(it.rows||[]).map(r=>({key:r[0],k:r[0],v:String(r[1]),cls:r[2]})),kvMake,kvUpd);
    T(el.querySelector(".clock"),it.time||"")})}
function renderRadios(box,rs,bridge){
  const items=rs.map(x=>Object.assign({},x,{key:"r"+x.n}));
  if(bridge)items.push(Object.assign({},bridge,{key:"br"}));
  empty(box,items.length?"":t("p.uart.rc.nd"));
  list(box,items,makeGrp,updGrp)}
const LV={info:"p.lg.l3",warn:"p.lg.l2",err:"p.lg.l1"};
function renderLogs(box,logs){empty(box,logs.length?"":t(st.logOff?"p.db.logoff":"p.db.nolog"));
  list(box,logs.slice(0,5).map((x,i)=>({...x,key:x.id!==undefined?x.id:x.t+x.msg+i})),it=>{const r=h("div","log");
    r.append(h("span","lv"),h("span","ms"),h("time"));return r},
  (el,it)=>{S(el,it.lvl);T(el.querySelector("time"),it.t);T(el.querySelector(".lv"),LV[it.lvl]?t(LV[it.lvl])+":":it.lvl);const m=el.querySelector(".ms");T(m,it.msg);m.title=it.msg})}
/* scene antennas: 1 + active UART bridges (radioInfo[] entries with role!=="raw"); clamp 1..3 */
window.sceneSetAntennas=n=>{const g=document.getElementById("rt");if(g)g.dataset.ant=String(Math.max(1,Math.min(3,n|0||1)))};
function render(m){const hub=$("#hub");S(hub,m.hub.health);window.sceneSetAntennas(1+m.radios.length);
  const rt=$("#rt");if(rt)S(rt,m.hub.health);
  window.sceneSetHealth&&sceneSetHealth(m.hub.health);      // scene worker hook (isometric room)
  T($("#h-name"),m.hub.name);
  T($("#h-sub"),t("p.db.ug")+(m.hub.version?" v"+m.hub.version:""));document.title=m.hub.name+" – XZG";
  renderNet($("#net"),m.net);renderSys($("#sys"),m.sys);
  renderRadios($("#radios"),m.radios,m.bridge);renderLogs($("#logs"),m.logs)}

/* ---------- data layer ---------- */
const st={root:{},radio:[],chip:{},logs:[],upAt:Date.now(),logOff:false,ready:false};
function view(){const r=Object.assign({},st.root);if(typeof r.uptime==="number")r.uptime+=Date.now()-st.upAt;
  const m=adapt(r,st.radio,st.chip);m.logs=st.logs;return m}
let raf=0;const paint=()=>{if(st.ready&&!raf)raf=requestAnimationFrame(()=>{raf=0;render(view())})};
let bk="c.connecting",bs="off";
function badge(k,s){bk=k;bs=s;if(st.ready)T($("#badge"),t(k));S($("#badge"),s)}
function pad(n){return String(n).padStart(2,"0")}
function addLog(line){
  line=String(line).replace(/\x1b\[[0-9;]*m/g,"").trim();if(!line)return;
  const m=/(?:^|\s)([IWEDV]) \(\d+\) ([^:\s]+): ?(.*)$/.exec(line);let l="info",msg=line;
  if(m){if(m[1]==="D"||m[1]==="V")return;l=m[1]==="E"?"err":m[1]==="W"?"warn":"info";msg=m[2]+": "+m[3]}
  const d=new Date();st.logs.unshift({id:++addLog.n,t:pad(d.getHours())+":"+pad(d.getMinutes())+":"+pad(d.getSeconds()),lvl:l,msg});
  st.logs.length=Math.min(st.logs.length,5);paint()}
addLog.n=0;
/* SSE with backoff; closed while the tab is hidden or the page unloads (the device allows only a few clients) */
function sse(url,o){let es=null,timer=0,back=o.min||1000,opened=false;
  const stop=()=>{clearTimeout(timer);timer=0;if(es){es.close();es=null}};
  const go=()=>{stop();opened=false;es=new EventSource(url);
    es.onopen=()=>{opened=true;back=o.min||1000;o.open&&o.open()};o.bind(es);
    es.onerror=()=>{const was=opened;stop();o.bad&&o.bad(was);
      timer=setTimeout(go,back);back=Math.min(back*2,o.max||15000)}};
  return{start:()=>{if(!es&&!timer)go()},stop}}
async function get(p){const r=await fetch("/api?action=1&param="+p,{cache:"no-store"});
  if(r.status===401){location.href="/login";throw new Error("401")}if(!r.ok)throw new Error(r.status);return r.json()}
const refresh=()=>get("root").then(j=>{Object.assign(st.root,j);st.upAt=Date.now();paint()}).catch(()=>badge("p.db.recon","warn"));
const pollRadio=()=>get("radioInfo").then(j=>{st.radio=j;paint()}).catch(()=>{});
const evs=sse("/events",{open:()=>badge("p.lg.live","ok"),bad:()=>badge("p.db.recon","warn"),
  bind:es=>es.addEventListener("root_update",e=>{
    if(e.data==="finish")return;try{const j=JSON.parse(e.data);Object.assign(st.root,j);if("uptime"in j)st.upAt=Date.now();paint()}catch(_){}})});
/* the log sink may be disabled: the stream never opens -> hint in the card, slow retry (5 s .. 60 s) */
const logs=sse("/log-stream",{min:5000,max:60000,open:()=>{if(st.logOff){st.logOff=false;paint()}},
  bad:was=>{if(!was&&!st.logOff){st.logOff=true;paint()}},bind:es=>{es.onmessage=e=>addLog(e.data)}});
let rtimer=0;
function startLive(){refresh();pollRadio();clearInterval(rtimer);rtimer=setInterval(pollRadio,10000);evs.start();logs.start()}
function stopLive(){clearInterval(rtimer);rtimer=0;evs.stop();logs.stop()}
document.addEventListener("visibilitychange",()=>document.hidden?stopLive():startLive());
addEventListener("pagehide",stopLive);
addEventListener("pageshow",e=>{if(e.persisted)startLive()});

/* ---------- i18n: same json files and stored language as the main UI (functions.js) ---------- */
function localize(){document.querySelectorAll("[data-i18n]").forEach(el=>{
  for(const k of el.getAttribute("data-i18n").split(";")){if(!k.trim())continue;
    const m=/^(.+)\[(.+)\]$/.exec(k);if(m)el.setAttribute(m[2],t(m[1]));else el.textContent=t(k)}});
  document.documentElement.lang=i18next.language||"en";badge(bk,bs)}
const lang=()=>localStorage.getItem("selected-lang")||(navigator.language||"en").substring(0,2);
addEventListener("storage",e=>{if(e.key==="selected-lang")i18next.changeLanguage(lang(),()=>{localize();paint()})});
i18next.use(i18nextHttpBackend).init({lng:lang(),fallbackLng:"en",backend:{loadPath:"/json/{{lng}}.json"}},()=>{
  st.ready=true;localize();paint()});
get("chip").then(j=>{st.chip=j;paint()}).catch(()=>{});
startLive();
setInterval(paint,1000);
