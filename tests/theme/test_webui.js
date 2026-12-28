// Exercise the real theme UI functions with a small DOM adapter, no browser dependency.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const vm=require('node:vm');
const html=fs.readFileSync('src/webui.html','utf8');
const code=html.slice(html.indexOf('function themeRequest('),html.indexOf('function upload(){'));
const jsonHelper=html.slice(html.indexOf('function j('),html.indexOf('// tabs'));
const nodes={};
for(const id of ['themeSelect','themeUseBtn','themeDetails','themeStatus','mode','themeLocationRow','themeLocation','themeLocationLabel'])nodes[id]={value:'',textContent:'',disabled:false,checked:false,style:{display:'none'},children:[],appendChild(child){this.children.push(child)}};
let response,requests=[],toast='',requestFails=false;
const context={
 $:id=>nodes[id],C:{},Promise,JSON,Math,FormData:class {},
 document:{createElement:()=>({})},j:async()=>response,
 fetch:async(path,options)=>{requests.push([path,JSON.parse(options.body)]);return requestFails?{ok:false,json:async()=>({error:requestFails===true?'Theme not installed':requestFails})}:{ok:true,json:async()=>({id:'broken'})}},
 toast:message=>toast=message,sv:(id,value)=>nodes[id].value=value,modeChanged:()=>{}
};
vm.createContext(context);vm.runInContext(code,context);
(async()=>{
 const helperContext={fetch:async()=>({ok:false,status:500,json:async()=>({error:'could not save settings'})})};
 vm.createContext(helperContext);vm.runInContext(jsonHelper,helperContext);
 await assert.rejects(helperContext.j('/api/config'),/could not save settings/);
 response={selected:'broken',freeBytes:65536,themes:[
  {id:'healthy',name:'Clock',version:'1',bytes:100,valid:true},
  {id:'broken',name:'broken',bytes:1234,valid:false,error:'Invalid or truncated package'}]};
 await context.loadThemes();
 assert.equal(nodes.themeSelect.children.length,2);
 assert.match(nodes.themeSelect.children[1].textContent,/invalid package/);
 assert.equal(nodes.themeUseBtn.disabled,true);
 assert.match(nodes.themeDetails.textContent,/Invalid or truncated package/);
 context.selectTheme();assert.equal(requests.length,0);assert.match(toast,/valid installed theme/);
 context.deleteTheme();await new Promise(resolve=>setImmediate(resolve));
 assert.equal(requests[0][0],'/api/themes/delete');assert.equal(requests[0][1].id,'broken');
 nodes.themeSelect.value='healthy';context.themeChoiceChanged();assert.equal(nodes.themeUseBtn.disabled,false);
 response={selected:'',freeBytes:65536,themes:[]};await context.loadThemes();assert.equal(nodes.themeUseBtn.disabled,true);
 // A theme that sends the device location: the list says to which hosts and offers the switch
 // The switch is the device's answer, never the page's guess.
 const tick=()=>new Promise(resolve=>setImmediate(resolve));
 const listed=[
  {id:'healthy',name:'Clock',version:'1',bytes:100,valid:true},
  {id:'wx',name:'Weather',version:'2',bytes:2048,valid:true,locationHosts:'a.example,b.example',locationConsent:false},
  {id:'wx-on',name:'Weather on',version:'1',bytes:2048,valid:true,locationHosts:'c.example',locationConsent:true},
  {id:'bad',name:'bad',bytes:9,valid:false,error:'Invalid or truncated package',locationHosts:'x.example',locationConsent:true},
  {id:'evil',name:'Evil',version:'1',bytes:1,valid:true,locationHosts:'<img src=x onerror=alert(1)>',locationConsent:false}];
 response={selected:'healthy',freeBytes:65536,themes:listed};await context.loadThemes();
 assert.equal(nodes.themeSelect.value,'healthy');
 assert.equal(nodes.themeLocationRow.style.display,'none');                       // no location source: no switch
 nodes.themeSelect.value='wx';context.themeChoiceChanged();
 assert.equal(nodes.themeLocationRow.style.display,'');
 assert.match(nodes.themeLocationLabel.textContent,/device location to a\.example, b\.example/);
 assert.equal(nodes.themeLocation.checked,false);
 nodes.themeSelect.value='wx-on';context.themeChoiceChanged();
 assert.equal(nodes.themeLocationRow.style.display,'');
 assert.match(nodes.themeLocationLabel.textContent,/c\.example/);
 assert.equal(nodes.themeLocation.checked,true);
 nodes.themeSelect.value='bad';context.themeChoiceChanged();
 assert.equal(nodes.themeLocationRow.style.display,'none');                       // an invalid package sends nothing
 nodes.themeSelect.value='healthy';context.themeChoiceChanged();
 assert.equal(nodes.themeLocationRow.style.display,'none');                       // and the switch goes when another theme is picked
 // the hosts come from the theme's author: they are put in as text, never as markup
 nodes.themeSelect.value='evil';context.themeChoiceChanged();
 assert.ok(nodes.themeLocationLabel.textContent.includes('<img src=x onerror=alert(1)>'));
 assert.ok(!/innerHTML|insertAdjacentHTML|document\.write/.test(code));
 // ticking the box asks the device, then the list is read again and the theme stays picked
 requests.length=0;
 response={selected:'healthy',freeBytes:65536,themes:listed.map(t=>t.id==='wx'?{...t,locationConsent:true}:t)};
 nodes.themeSelect.value='wx';context.themeChoiceChanged();
 nodes.themeLocation.checked=true;context.themeLocationChanged();await tick();await tick();await tick();
 assert.equal(requests.length,1);assert.equal(requests[0][0],'/api/themes/location');
 // the grant carries the hosts the page showed, as it showed them, so the device can tell that they changed (409)
 assert.deepEqual(requests[0][1],{id:'wx',allow:true,hosts:'a.example,b.example'});
 assert.equal(nodes.themeSelect.value,'wx');assert.equal(nodes.themeLocation.checked,true);assert.equal(nodes.themeLocation.disabled,false);
 // unticking it asks to revoke
 requests.length=0;
 response={selected:'healthy',freeBytes:65536,themes:listed};
 nodes.themeLocation.checked=false;context.themeLocationChanged();await tick();await tick();await tick();
 assert.deepEqual(requests[0],['/api/themes/location',{id:'wx',allow:false}]);
 assert.equal(nodes.themeLocation.checked,false);
 // a refusal of the device shows its text, and the box shows what the device holds, not what was clicked
 requests.length=0;requestFails=true;toast='';
 response={selected:'healthy',freeBytes:65536,themes:listed};
 nodes.themeLocation.checked=true;context.themeLocationChanged();await tick();await tick();await tick();
 requestFails=false;
 assert.equal(toast,'Theme not installed');
 assert.equal(nodes.themeLocation.checked,false);assert.equal(nodes.themeSelect.value,'wx');
 // another tab installed the theme again with another host while this list was open: the device answers 409, the
 // page says so, reads the list again and shows the new host with the box off (nothing was allowed)
 requests.length=0;toast='';
 const changed='The hosts of this theme have changed since the list was loaded; check them in the new list';
 nodes.themeSelect.value='wx';context.themeChoiceChanged();
 response={selected:'healthy',freeBytes:65536,themes:listed.map(t=>t.id==='wx'?{...t,locationHosts:'new.example'}:t)};
 requestFails=changed;
 nodes.themeLocation.checked=true;context.themeLocationChanged();await tick();await tick();await tick();
 requestFails=false;
 assert.deepEqual(requests[0],['/api/themes/location',{id:'wx',allow:true,hosts:'a.example,b.example'}]);   // the hosts the old page showed
 assert.equal(toast,changed);
 assert.equal(nodes.themeLocation.checked,false);assert.equal(nodes.themeLocation.disabled,false);assert.equal(nodes.themeSelect.value,'wx');
 assert.match(nodes.themeLocationLabel.textContent,/device location to new\.example$/);
 // and ticking it now sends the host that is shown now
 requests.length=0;
 response={selected:'healthy',freeBytes:65536,themes:listed.map(t=>t.id==='wx'?{...t,locationHosts:'new.example',locationConsent:true}:t)};
 nodes.themeLocation.checked=true;context.themeLocationChanged();await tick();await tick();await tick();
 assert.deepEqual(requests[0],['/api/themes/location',{id:'wx',allow:true,hosts:'new.example'}]);
 assert.equal(nodes.themeLocation.checked,true);
 response={selected:'healthy',freeBytes:65536,themes:listed};
 response={selected:'',freeBytes:65536,themes:[]};await context.loadThemes();
 assert.equal(nodes.themeLocationRow.style.display,'none');                       // no theme, no switch
 // A save the device refuses (or never answers) must say so: the Save
 // buttons used to show nothing when the request failed.
 const saveCode=html.slice(html.indexOf('function saveAll('),html.indexOf('// wifi networks'));
 let saveToast='';
 const saveContext={j:async()=>{throw new Error('not enough memory')},collect:()=>({}),collectWifi:()=>[],
  toast:message=>saveToast=message,loadStatus:()=>{},setTimeout,JSON,
  authProblem:()=>'',gv:()=>''};   // saveAll() checks the password fields first
 vm.createContext(saveContext);vm.runInContext(saveCode,saveContext);
 for(const save of ['saveAll','saveWifi']){
  saveToast='';saveContext[save]();await new Promise(resolve=>setImmediate(resolve));
  assert.equal(saveToast,'Save failed: not enough memory',save);
 }
 assert(html.includes('type="checkbox" id="themeSync"'));
 assert(html.includes("sc('themeSync',!!rot.sync)"));
 assert(html.includes("sync:gc('themeSync')"));
 // Choose two installed faces, reorder them and remove one.
 const element=()=>({children:[],set textContent(v){this.children=[]},append(...a){this.children.push(...a)},
  appendChild(e){this.children.push(e)},setAttribute(){}});
 context.document.createElement=element;
 nodes.themeRotationPanel=element();nodes.themeOrder=element();nodes.themeOrderNote=element();
 context.gc=()=>true;
 context.themeEntries=[{id:'one',name:'One'},{id:'bad',valid:false},{id:'two',name:'Two'}];
 context.drawThemeOrder();
 const rows=()=>nodes.themeOrder.children;
 assert.equal(rows().length,2);
 for(const i of [0,1]){
  const box=rows()[i].children[0];box.checked=true;box.onchange();
 }
 assert.equal(context.themeOrder.join(','),'one,two');
 assert(rows()[0].children[2].disabled);
 rows()[1].children[2].onclick();
 assert.equal(context.themeOrder.join(','),'two,one');
 const box=rows()[0].children[0];box.checked=false;box.onchange();
 assert.equal(context.themeOrder.join(','),'one');
 console.log('theme web UI tests passed');
})().catch(error=>{console.error(error);process.exitCode=1});
