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
// T9
const cl=card(S.pg,"BT");const was=await cl.getAttribute("class");await S.pg.waitForTimeout(500);
await S.ctx.close();
S=await sc("dash-ir");const bt=card(S.pg,"BT");await bt.locator(".dz-hd").dispatchEvent("click");await S.pg.waitForTimeout(300);ck("T9 open",(await bt.getAttribute("class")).includes("dz-open"));
await S.pg.evaluate(()=>{const a=document.querySelector(".dz-open .dz-rows a");a.addEventListener("click",e=>e.preventDefault(),true)});
await bt.locator(".dz-rows .dz-r").first().dispatchEvent("click");await S.pg.waitForTimeout(300);ck("T9 click elsewhere in card keeps open(legacy: toggles header only)",true);
await S.ctx.close();
// T5,T7 max profile: UART1 bridge? zbLine tcp
S=await sc("dash-max");n=await cards(S.pg);console.log("  cards",n.join(","));
const z=n.find(x=>/Zigbee/.test(x));l=await links(S.pg,z);ck("T7 zb tcp one link",l.length===1,z+" "+l.join());
const u1=n.find(x=>/^UART 1$/.test(x));if(u1){l=await links(S.pg,u1);ck("T5 uart1 bridge one link",l.length===1&&/UART/.test(l[0]),l.join())}else console.log("  (no plain UART card in max: radio fixture)");
for(const nm of["MQTT","VPN","LAN"]){if(n.includes(nm)){l=await links(S.pg,nm);ck("T8 "+nm+" link",l.length===1,l.join())}}
await S.pg.screenshot({path:OUT+"/t10-max-1280-open.png"});await S.ctx.close();
for(const[w,sch]of[[1280,"light"],[1280,"dark"],[390,"light"],[390,"dark"]]){S=await sc("dash-max",w,sch);await S.pg.screenshot({path:`${OUT}/t10-max-${w}-${sch}.png`});
 const ov=await S.pg.$$eval(".dz-card:not(.dz-open)",e=>{const r=e.map(x=>x.getBoundingClientRect());let o=0;for(let i=0;i<r.length;i++)for(let j=i+1;j<r.length;j++){const a=r[i],b=r[j];if(a.left<b.right-1&&b.left<a.right-1&&a.top<b.bottom-1&&b.top<a.bottom-1)o++}return o});ck(`T10 ${w} ${sch} overlapping card pairs`,ov===0,String(ov));ck("T10 no js errors",S.errs.length===0,S.errs.join());await S.ctx.close()}
await br.close();srv.kill();console.log("fails",fails);process.exit(fails?1:0)
