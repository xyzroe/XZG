// Dashboard links + IR card (#399): mock device + isolated headless Chrome (Playwright from ~/.cache/xzg-shots, fresh profile).
// Run: node tools/test/dash_links_test.mjs  (OUT=<dir> for the screenshots)
import {createRequire} from "node:module";import {spawn} from "node:child_process";import fs from "node:fs";
const require=createRequire(process.env.HOME+"/.cache/xzg-shots/node_modules/");const {chromium}=require("playwright");
const WT=new URL("../..",import.meta.url).pathname,OUT=process.env.OUT||"/tmp/dash-links-shots",PORT=3111,B="http://localhost:"+PORT;
fs.mkdirSync(OUT,{recursive:true});const srv=spawn("node",[WT+"/tools/screenshots/mock_device.mjs",String(PORT)],{cwd:WT,stdio:"ignore"});await new Promise(r=>setTimeout(r,2500));
const br=await chromium.launch({executablePath:"/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",headless:true});
let fails=0;const ck=(n,c,x="")=>{console.log((c?"PASS ":"FAIL ")+n+" "+x);if(!c)fails++};
async function sc(prof,w=1280,scheme="light"){const ctx=await br.newContext({viewport:{width:w,height:900},colorScheme:scheme});const pg=await ctx.newPage();const errs=[];pg.on("pageerror",e=>errs.push(String(e)));
 await pg.goto(B+"/?mock="+prof);await pg.waitForSelector(".dz-card",{timeout:8000});await pg.waitForTimeout(1800);return{ctx,pg,errs}}
const cards=pg=>pg.$$eval(".dz-card",e=>e.map(x=>x.querySelector(".dz-nm")?.textContent));
const card=(pg,n)=>pg.locator(".dz-card",{has:pg.locator(".dz-nm",{hasText:new RegExp("^"+n+"$")})}).first();
const links=async(pg,n)=>{const c=card(pg,n);await c.locator(".dz-hd").dispatchEvent("click");await pg.waitForTimeout(300);return c.locator(".dz-rows a").allTextContents()};
let S;
// T1
S=await sc("dash-ir-none");let n=await cards(S.pg);ck("T1 no IR card",!n.includes("IR"),n.join(","));await S.pg.screenshot({path:OUT+"/t1-no-ir-1280.png"});await S.ctx.close();
// T2
S=await sc("dash-ir");n=await cards(S.pg);ck("T2 IR card",n.includes("IR"));
const sum=await card(S.pg,"IR").locator(".dz-sm").textContent(),s2=await card(S.pg,"IR").locator(".dz-sm2").textContent();ck("T2 sum",sum==="TX · RX"&&s2==="↑12 ↓34",sum+"|"+s2);
let l=await links(S.pg,"IR");ck("T2 link",l.length===1&&/IR/.test(l[0]),l.join());await S.pg.screenshot({path:OUT+"/t2-ir-open-1280.png"});
await S.pg.evaluate(()=>window.__m=1);await card(S.pg,"IR").locator(".dz-rows a").dispatchEvent("click");await S.pg.waitForTimeout(1200);ck("T2 spa nav /ir no reload",new URL(S.pg.url()).pathname==="/ir"&&await S.pg.evaluate(()=>window.__m===1),S.pg.url());
ck("T2 no js errors",S.errs.length===0,S.errs.join());await S.ctx.close();
// T3
for(const[p,e]of[["dash-ir-tx","TX"],["dash-ir-rx","RX"]]){S=await sc(p);const t=await card(S.pg,"IR").locator(".dz-sm").textContent();ck("T3 "+p,t===e,t);await links(S.pg,"IR");const rows=await card(S.pg,"IR").locator(".dz-rows .dz-r").allTextContents();console.log("  rows",rows.join(" | "));await S.pg.screenshot({path:OUT+"/t3-"+p+".png"});await S.ctx.close()}
// T4
S=await sc("dash-ir-err");n=await cards(S.pg);ck("T4 err card",n.includes("IR")&&(await card(S.pg,"IR").getAttribute("class")).includes("dz-err"),"");await S.pg.screenshot({path:OUT+"/t4-ir-404.png"});ck("T4 no js errors",S.errs.length===0,S.errs.join());await S.ctx.close();
// T5-T9 default profile (zbLine uart1, ble role1)
S=await sc("dash-ir");n=await cards(S.pg);console.log("  cards",n.join(","));
l=await links(S.pg,"Zigbee · UART 1");ck("T6 UART1 coordinator two links",l.length===2&&/UART/.test(l[0])&&/Zigbee|Z/i.test(l[1]),l.join());
await card(S.pg,"Zigbee · UART 1").locator(".dz-rows a").nth(1).dispatchEvent("click");await S.pg.waitForTimeout(900);ck("T6 nav zigbee",new URL(S.pg.url()).pathname==="/zigbee");
await S.pg.goto(B+"/");await S.pg.waitForSelector(".dz-card");await S.pg.waitForTimeout(1500);
l=await links(S.pg,"Zigbee · UART 1");await card(S.pg,"Zigbee · UART 1").locator(".dz-rows a").nth(0).dispatchEvent("click");await S.pg.waitForTimeout(900);ck("T6 nav uarts",new URL(S.pg.url()).pathname==="/uarts");
await S.pg.goto(B+"/");await S.pg.waitForSelector(".dz-card");await S.pg.waitForTimeout(1500);
l=await links(S.pg,"BT");ck("T8 BLE link",l.length===1,l.join());
// T9: a link click navigates but never toggles its card; a click on the header still toggles
S=await sc("dash-ir");const bt=card(S.pg,"BT");await bt.locator(".dz-hd").dispatchEvent("click");await S.pg.waitForTimeout(300);ck("T9 open",(await bt.getAttribute("class")).includes("dz-open"));
await S.pg.evaluate(()=>{window.__nav=[];window.loadPage=p=>window.__nav.push(p)});
await bt.locator(".dz-rows a").first().click();await S.pg.waitForTimeout(400);
ck("T9 link click keeps card open",(await bt.getAttribute("class")).includes("dz-open"));ck("T9 link click navigates",(await S.pg.evaluate(()=>window.__nav.join())).includes("/ble"));
await bt.locator(".dz-rows .dz-r").first().click();await S.pg.waitForTimeout(300);ck("T9 row click keeps card open",(await bt.getAttribute("class")).includes("dz-open"));
await bt.locator(".dz-hd").click();await S.pg.waitForTimeout(300);ck("T9 header click closes",!(await bt.getAttribute("class")).includes("dz-open"));
await S.ctx.close();
// T12 real dark theme (app uses localStorage selected-theme + body.dark-theme, not prefers-color-scheme): WCAG contrast of card text/links
for(const w of[1280,390]){const ctx=await br.newContext({viewport:{width:w,height:900}});await ctx.addInitScript(()=>localStorage.setItem("selected-theme","dark"));const pg=await ctx.newPage();
 await pg.goto(B+"/?mock=dash-ir");await pg.waitForSelector(".dz-card",{timeout:8000});await pg.waitForTimeout(1800);
 ck("T12 body.dark-theme "+w,await pg.evaluate(()=>document.body.classList.contains("dark-theme")));
 for(const n of["BT","IR","Zigbee · UART 1"]){await card(pg,n).locator(".dz-hd").dispatchEvent("click");await pg.waitForTimeout(250)}
 const bad=await pg.evaluate(()=>{const rgb=s=>{const m=s.match(/[\d.]+/g).map(Number);return m};const L=c=>{const f=v=>{v/=255;return v<=0.03928?v/12.92:((v+0.055)/1.055)**2.4};return .2126*f(c[0])+.7152*f(c[1])+.0722*f(c[2])};
  const bg=el=>{for(let e=el;e;e=e.parentElement){const c=rgb(getComputedStyle(e).backgroundColor);if(c.length<4||c[3]>0.5)if(!(c.length>3&&c[3]===0))return c}return[255,255,255]};
  const out=[];document.querySelectorAll(".dz-card .dz-nm,.dz-card .dz-sm,.dz-card .dz-sm2,.dz-open .dz-r span,.dz-open .dz-r a").forEach(e=>{if(!e.offsetParent)return;const f=rgb(getComputedStyle(e).color),b=bg(e);const a=L(f),c=L(b);const r=(Math.max(a,c)+.05)/(Math.min(a,c)+.05);if(r<4.5)out.push(e.className+"/"+e.tagName+":"+e.textContent.slice(0,14)+"="+r.toFixed(2))});return out});
 ck("T12 dark contrast >=4.5 "+w,bad.length===0,bad.slice(0,6).join(" | "));await pg.screenshot({path:OUT+"/real-dark-mock-"+w+".png"});await ctx.close()}
for(const[w,sch]of[[1280,"light"],[1280,"dark"],[390,"light"],[390,"dark"]]){S=await sc("dash-max",w,sch);await S.pg.screenshot({path:`${OUT}/t10-max-${w}-${sch}.png`});
 const ov=await S.pg.$$eval(".dz-card:not(.dz-open)",e=>{const r=e.map(x=>x.getBoundingClientRect());let o=0;for(let i=0;i<r.length;i++)for(let j=i+1;j<r.length;j++){const a=r[i],b=r[j];if(a.left<b.right-1&&b.left<a.right-1&&a.top<b.bottom-1&&b.top<a.bottom-1)o++}return o});ck(`T10 ${w} ${sch} overlapping card pairs`,ov===0,String(ov));ck("T10 no js errors",S.errs.length===0,S.errs.join());await S.ctx.close()}
await br.close();srv.kill();console.log("fails",fails);process.exit(fails?1:0)
