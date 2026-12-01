// The Rain tab's map builder (src/rainmap.js, which the device serves at
// /rainmap.js) and its controls in webui.html ("rainmap begin" .. "rainmap
// end"): the box, the clip, the simplification and the RMP2 file it uploads,
// which src/features/rain/RainMapPack.h reads. Runs the page's own code.
// With RAIN_MAP_DATA set to a folder holding the three Natural Earth geojson
// files, it also builds a real map (tools: not needed in CI).
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const vm=require('node:vm');
const html=fs.readFileSync(process.env.WEBUI_HTML||'src/webui.html','utf8');
const between=(a,b)=>{const i=html.indexOf(a),k=html.indexOf(b,i);assert.ok(i>=0&&k>i,'page text not found: '+a);return html.slice(i,k)};
const ctx={Math,Uint8Array,ArrayBuffer,DataView,Date};
vm.createContext(ctx);
const builder=fs.readFileSync(process.env.RAINMAP_JS||'src/rainmap.js','utf8');
vm.runInContext(builder,ctx);
vm.runInContext(between('// rainmap begin','// rainmap end'),ctx);

const HLAT=48.39,HLON=-4.49;   // Brest, the docs' example

// Decode an RMP2 file as RainMapPack.h does, checking every rule it checks.
function decode(buf){
 const v=new DataView(buf);
 assert.equal(v.getUint32(0,true),0x32504D52,'magic');
 const box=[0,1,2,3].map(i=>v.getInt32(4+4*i,true));
 const np=v.getUint16(20,true),nr=v.getUint16(22,true);
 assert.equal(buf.byteLength,28+nr*6+np*4,'size matches the header');
 assert.ok(box[0]<box[2]&&box[1]<box[3],'box ordered');
 assert.ok(box[2]-box[0]<=65535&&box[3]-box[1]<=65535,'box fits uint16 offsets');
 const rings=[];
 for(let i=0;i<nr;i++){const o=28+6*i,first=v.getUint16(o,true),count=v.getUint16(o+2,true),kind=v.getUint8(o+4);
  assert.ok(kind<=2,'kind'); assert.ok(count>=(kind===2?2:3),'ring length'); assert.ok(first+count<=np,'ring inside points');
  rings.push({first,count,kind})}
 const po=28+6*nr,pts=[];
 for(let i=0;i<np;i++){const la=v.getUint16(po+4*i,true),lo=v.getUint16(po+4*i+2,true);
  assert.ok(la<=box[2]-box[0]&&lo<=box[3]-box[1],'point inside the box');pts.push([(box[0]+la)/1e4,(box[1]+lo)/1e4])}
 return {box,np,nr,rings,pts,id:v.getUint32(24,true)};
}

// The box: about 175 km each way, the lon span capped for uint16 offsets.
{
 const b=ctx.rmBox(HLAT,HLON);
 assert.ok(Math.abs((b[2]-b[0])*111/2-175)<1,'175 km north-south');
 assert.ok((b[3]-b[1])<=6.5+1e-9,'lon span capped');
 const n=ctx.rmBox(72,20);
 assert.ok((n[3]-n[1])<=6.5+1e-9,'capped far north too');
}

// Both screens: the plane radar's screen fits in the box, the rain box kept.
{
 const r=ctx.rmBox(HLAT,HLON), b=ctx.rmBoxBoth(HLAT,HLON,HLAT+1.2,HLON+2.6,80);
 const e=80*120/112;
 assert.ok(b[0]<=r[0]&&b[1]<=r[1]&&b[2]>=r[2]&&b[3]>=r[3],'the rain box is inside');
 assert.ok(b[2]>=HLAT+1.2+e/111&&b[3]>=HLON+2.6+e/(111*Math.cos((HLAT+1.2)*Math.PI/180)),'the radar screen is inside');
 assert.ok(b[3]-b[1]<=6.5&&b[2]-b[0]<=6.5,'within the caps');
 assert.equal(ctx.rmBoxBoth(HLAT,HLON,HLAT,HLON,15).join(),r.join(),'a small radar at home: the rain box');
 assert.equal(ctx.rmBoxBoth(HLAT,HLON,HLAT+10,HLON,50).join(),r.join(),'too far apart: the rain box');
 assert.equal(ctx.rmBoxBoth(HLAT,HLON,0,0,50).join(),r.join(),'no radar location: the rain box');
}

// Clip: a polygon bigger than the box becomes the box.
{
 const b=[1,1,2,2];
 const c=ctx.rmClipPoly([[0,0],[0,3],[3,3],[3,0]],b);
 assert.equal(c.length,4);
 for(const p of c){assert.ok(p[0]>=1&&p[0]<=2&&p[1]>=1&&p[1]<=2,'clipped corner inside')}
 assert.equal(ctx.rmClipPoly([[5,5],[5,6],[6,6]],b).length,0,'outside: nothing');
}

// Line clip: the runs that touch the box, one point past each end.
{
 const runs=ctx.rmClipLine([[0,1.5],[0.5,1.5],[1.5,1.5],[2.5,1.5],[3,1.5],[4,1.5]],[1,1,2,2]);
 assert.equal(runs.length,1);
 assert.equal(runs[0].map(p=>p[0]).join(),"0.5,1.5,2.5");
}

// Simplify: collinear points go, a corner stays.
{
 const s=ctx.rmSimplify([[0,0],[0,1],[0,2],[0,3],[1,3]],0.01);
 assert.deepEqual(s.map(p=>p.join()),['0,0','0,3','1,3']);
}

// A small world: land with a hole, a lake, a border crossing the box, and a
// polygon far away. Packed, decoded, checked.
{
 const b=ctx.rmBox(HLAT,HLON);
 const sq=(lat,lon,h)=>[[lon-h,lat-h],[lon+h,lat-h],[lon+h,lat+h],[lon-h,lat+h],[lon-h,lat-h]];
 const land={features:[
  {geometry:{type:'Polygon',coordinates:[sq(HLAT,HLON,0.5),sq(HLAT+0.2,HLON,0.05)]}},
  {geometry:{type:'MultiPolygon',coordinates:[[sq(HLAT,HLON+10,0.5)]]}}]};   // far away: dropped
 const lakes={features:[{geometry:{type:'Polygon',coordinates:[sq(HLAT-0.2,HLON,0.05)]}}]};
 const borders={features:[{geometry:{type:'LineString',coordinates:[[HLON-5,HLAT],[HLON-1,HLAT],[HLON,HLAT+0.01],[HLON+1,HLAT],[HLON+5,HLAT]]}}]};
 const layers=[].concat(ctx.rmLayer(land,0,b),ctx.rmLayer(lakes,1,b),ctx.rmLayer(borders,2,b));
 assert.equal(layers.filter(r=>r.k===0).length,2,'outer ring and hole');
 assert.equal(layers.filter(r=>r.k===1).length,1,'the lake');
 assert.equal(layers.filter(r=>r.k===2).length,1,'one border run');
 const pk=ctx.rmPack(layers,b,1234,ctx.RM_TOL);
 assert.ok(pk,'packed');
 const d=decode(pk.buf);
 assert.equal(d.id,1234);
 assert.equal(d.nr,4);
 const border=d.rings.find(r=>r.kind===2);
 const bp=d.pts.slice(border.first,border.first+border.count);
 assert.ok(bp.some(p=>Math.abs(p[1]-HLON)<1e-3),'the border keeps its bend');
 assert.ok(bp[0][1]>=b[1]-1e-4&&bp[bp.length-1][1]<=b[3]+1e-4,'the points past the box are clamped onto it');
}

// Too detailed: null, then a coarser tolerance fits.
{
 const b=ctx.rmBox(HLAT,HLON);
 const ring=[];for(let i=0;i<14000;i++){const a=i/14000*2*Math.PI;ring.push([HLAT+0.5*Math.sin(a)+0.002*Math.sin(a*900),HLON+0.5*Math.cos(a)])}
 const layers=[{k:0,pts:ring,closed:true}];
 assert.equal(ctx.rmPack(layers,b,1,0.00001),null,'over the point limit');
 const pk=ctx.rmPack(layers,b,1,0.01);
 assert.ok(pk&&pk.points<=ctx.RM_MAXPTS,'fits once coarser');
 decode(pk.buf);
}

// Real data, when given (not in CI): the size of a real map.
if(process.env.RAIN_MAP_DATA){
 const dir=process.env.RAIN_MAP_DATA, lat=+(process.env.RAIN_MAP_LAT||HLAT), lon=+(process.env.RAIN_MAP_LON||HLON);
 const b=ctx.rmBox(lat,lon);
 let layers=[];
 for(const [name,kind] of ctx.RM_FILES)layers=layers.concat(ctx.rmLayer(JSON.parse(fs.readFileSync(path.join(dir,name+'.geojson'),'utf8')),kind,b));
 let pk=null;for(let t=0,tol=ctx.RM_TOL;t<6&&!pk;t++,tol*=2)pk=ctx.rmPack(layers,b,1,tol);
 assert.ok(pk,'a real map fits');
 const d=decode(pk.buf);
 console.log(`real map: ${d.np} points, ${d.nr} rings, ${pk.buf.byteLength} B, tolerance ${pk.tol}`);
 if(process.env.RAIN_MAP_OUT)fs.writeFileSync(process.env.RAIN_MAP_OUT,Buffer.from(pk.buf));
}
// The map's controls show only where the board has the map; elsewhere the
// checkboxes would do nothing (an ESP8266, a build without rain).
{
 const els={};['rainMapStatus','rainMapRow','rainShowMapRow','radarShowMapRow'].forEach(id=>els[id]={style:{display:'none'},textContent:''});
 ctx.$=id=>els[id];
 ctx.rmShow({supported:false});
 for(const id of ['rainMapRow','rainShowMapRow','radarShowMapRow'])assert.equal(els[id].style.display,'none',id+' hidden without the map');
 ctx.rmShow({supported:true,present:false});
 for(const id of ['rainMapRow','rainShowMapRow','radarShowMapRow'])assert.equal(els[id].style.display,'',id+' shown with the map');
 assert.match(els.rainMapStatus.textContent,/No map/);
 ctx.rmShow(null);
 assert.equal(els.radarShowMapRow.style.display,'none','no answer: hidden');
 for(const id of ['rainShowMapRow','radarShowMapRow'])assert.ok(html.includes('id="'+id+'" style="display:none"'),id+' starts hidden');
 // An upload whose layer could not be drawn says which, and why. The
 // builder adds it to the status after the upload; the page, which every
 // board carries, has none of it.
 const map={supported:true,present:true,points:4,bytes:2048,box:[46.89,-5.99,49.89,-2.99],homeInside:true,radarInside:true};
 assert.equal(ctx.rmErr(Object.assign({rainBuilt:true,radarBuilt:true},map)),'','both drawn: no warning');
 const one=ctx.rmErr(Object.assign({rainBuilt:false,radarBuilt:true,rainError:'Not enough memory to draw the map'},map));
 assert.match(one,/Not drawn yet \(rain radar: Not enough memory to draw the map\)/);
 assert.doesNotMatch(one,/plane radar:/,'only the layer that failed');
 assert.match(ctx.rmErr(Object.assign({rainBuilt:false,radarBuilt:false,rainError:'a',radarError:'Not enough storage to draw the map'},map)),
              /rain radar: a; plane radar: Not enough storage/);
 assert.equal(ctx.rmErr(Object.assign({rainBuilt:false,radarBuilt:false},map)),'','not built, no error (outside the map): no warning');
 assert.ok(builder.includes("rmShow(d);var e=rmErr(d);if(e)st.textContent+=e;toast(e?'Map installed, but not drawn yet':'Map installed')"),
           'after the upload: the status and the toast say so');
 assert.ok(!html.includes('rmErr'),'the shared page carries none of it');
}

// The Natural Earth downloads carry no Referer (the device's address).
{
 const calls=builder.match(/fetch\([^;]*/g)||[];
 assert.ok(calls.length>=1,'the downloads');
 for(const c of calls)assert.ok(c.includes("referrerPolicy:'no-referrer'"),'no Referer: '+c.slice(0,60));
}

// The page itself does not carry the builder: the button loads it from the
// device first, once, and a failed load says so and can be tried again.
(async()=>{
 const block=between('// rainmap begin','// rainmap end');
 assert.ok(!/function rmBuild|RM_NE|fetch\(/.test(block),'the builder is not in the page');
 assert.ok(html.includes('onclick="rmStart()"'),'the button loads the builder');
 const added=[],els={rainMapStatus:{textContent:''}},tick=()=>new Promise(r=>setImmediate(r));
 const doc={createElement:()=>({remove(){this.gone=true}}),head:{appendChild:s=>added.push(s)}};
 const c2={Promise,document:doc,$:id=>els[id],toast:()=>{}};
 vm.createContext(c2);
 vm.runInContext(block,c2);
 let built=0;c2.rmBuild=()=>{built++};
 c2.rmStart();
 assert.equal(added.length,1);assert.equal(added[0].src,'/rainmap.js');
 added[0].onerror();await tick();
 assert.match(els.rainMapStatus.textContent,/Cannot load the map builder/);
 assert.ok(added[0].gone,'the failed script is removed');
 assert.equal(built,0);
 c2.rmStart();
 assert.equal(added.length,2,'tried again after a failure');
 added[1].onload();await tick();
 assert.equal(built,1,'built once loaded');
 c2.rmStart();await tick();
 assert.equal(added.length,2,'loaded once');assert.equal(built,2);
 console.log('rain map page tests passed');
})().catch(e=>{console.error(e);process.exit(1)});
