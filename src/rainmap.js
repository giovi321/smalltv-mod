// rainmap.js - the Rain tab's map builder. The device serves it gzipped at
// /rainmap.js (src/rainmap_js.h, made by tools/gzip_webui.py), only on a board
// with the map, and the page loads it when the device says it has the map.
// It holds the map's controls too, so the page every board carries has none
// of them. It runs in the page: $, j, sc, C and toast are the page's own.
// Tested by tests/rain/test_map_webui.js.
// The browser builds the map: Natural Earth land, lakes and land borders
// (public domain), clipped to a box around the radar's home, simplified, and
// packed in the RMP2 layout of src/features/rain/RainMapPack.h. The location
// only goes to the device; GitHub only sees the three file requests, sent
// without a Referer, so not even the device's address goes with them.
var RM_NE='https://raw.githubusercontent.com/nvkelso/natural-earth-vector/v5.1.2/geojson/';
var RM_FILES=[['ne_10m_land',0],['ne_10m_lakes',1],['ne_10m_admin_0_boundary_lines_land',2]];
var RM_HALF_KM=175, RM_TOL=0.001, RM_MAXPTS=8000, RM_MAXRINGS=1500;
// The box: the 100 km range ring and the screen corners (141 km), with room
// to spare. Its lon span is capped at 6.5 degrees (uint16 in 1e-4 degree).
function rmBox(lat,lon){
 var dl=RM_HALF_KM/111, dn=Math.min(3.25,RM_HALF_KM/(111*Math.cos(lat*Math.PI/180)));
 return [Math.max(-85,lat-dl),Math.max(-180,lon-dn),Math.min(85,lat+dl),Math.min(180,lon+dn)];
}
// The box for both screens: the rain box, grown to the plane radar's screen
// (its range ring is 112 of 120 px, plus a margin) when that fits the caps;
// the rain area is kept first.
function rmBoxBoth(rlat,rlon,plat,plon,rangeKm){
 var b=rmBox(rlat,rlon);
 if((!plat&&!plon)||!rangeKm)return b;
 var e=rangeKm*120/112*1.05+1, dl=e/111, dn=e/(111*Math.cos(plat*Math.PI/180));
 var u=[Math.min(b[0],plat-dl),Math.min(b[1],plon-dn),Math.max(b[2],plat+dl),Math.max(b[3],plon+dn)];
 if(u[2]-u[0]>6.5||u[3]-u[1]>6.5)return b;   // too far apart: the rain area only
 return [Math.max(-85,u[0]),Math.max(-180,u[1]),Math.min(85,u[2]),Math.min(180,u[3])];
}
// Sutherland-Hodgman against the box; points are [lat,lon].
function rmClipPoly(pts,b){
 var sides=[[0,b[0],1],[0,b[2],-1],[1,b[1],1],[1,b[3],-1]],out=pts;
 for(var s=0;s<4&&out.length;s++){
  var ax=sides[s][0],lim=sides[s][1],dir=sides[s][2],inp=out;out=[];
  var ins=function(p){return dir>0?p[ax]>=lim:p[ax]<=lim};
  var cut=function(a,c){var t=(lim-a[ax])/(c[ax]-a[ax]),q=[a[0]+t*(c[0]-a[0]),a[1]+t*(c[1]-a[1])];q[ax]=lim;return q};
  var prev=inp[inp.length-1];
  for(var i=0;i<inp.length;i++){var cur=inp[i];
   if(ins(cur)){if(!ins(prev))out.push(cut(prev,cur));out.push(cur)}
   else if(ins(prev))out.push(cut(prev,cur));
   prev=cur}
 }
 return out;
}
// A line: the runs that touch the box, each keeping one point past it.
function rmClipLine(pts,b){
 var inb=function(p){return p[0]>=b[0]&&p[0]<=b[2]&&p[1]>=b[1]&&p[1]<=b[3]};
 var runs=[],cur=[];
 for(var i=0;i<pts.length;i++){
  var near=inb(pts[i])||(i>0&&inb(pts[i-1]))||(i+1<pts.length&&inb(pts[i+1]));
  if(near)cur.push(pts[i]);else if(cur.length){runs.push(cur);cur=[]}
 }
 if(cur.length)runs.push(cur);
 return runs.filter(function(r){return r.length>=2});
}
// Douglas-Peucker, tolerance in degrees.
function rmSimplify(pts,tol){
 if(pts.length<3)return pts.slice();
 var keep=new Uint8Array(pts.length),st=[[0,pts.length-1]];keep[0]=keep[pts.length-1]=1;
 while(st.length){var se=st.pop(),a=se[0],c=se[1],A=pts[a],C=pts[c],dx=C[0]-A[0],dy=C[1]-A[1],n2=dx*dx+dy*dy,best=-1,bi=-1;
  for(var i=a+1;i<c;i++){var P=pts[i],t=n2?((P[0]-A[0])*dx+(P[1]-A[1])*dy)/n2:0;t=t<0?0:t>1?1:t;
   var ex=P[0]-A[0]-t*dx,ey=P[1]-A[1]-t*dy,d=ex*ex+ey*ey;if(d>best){best=d;bi=i}}
  if(bi>=0&&best>tol*tol){keep[bi]=1;st.push([a,bi],[bi,c])}}
 return pts.filter(function(p,i){return keep[i]});
}
// One layer of a GeoJSON file, clipped (not yet simplified): [{k,pts,closed}].
function rmLayer(gj,kind,b){
 var out=[];
 var hit=function(c){var la0=1e9,la1=-1e9,lo0=1e9,lo1=-1e9;for(var i=0;i<c.length;i++){var p=c[i];if(p[1]<la0)la0=p[1];if(p[1]>la1)la1=p[1];if(p[0]<lo0)lo0=p[0];if(p[0]>lo1)lo1=p[0]}
  return !(la1<b[0]||la0>b[2]||lo1<b[1]||lo0>b[3])};
 var ll=function(c){return c.map(function(p){return [p[1],p[0]]})};
 (gj.features||[]).forEach(function(f){var g=f.geometry;if(!g)return;
  if(kind<2){var polys=g.type==='Polygon'?[g.coordinates]:g.type==='MultiPolygon'?g.coordinates:[];
   polys.forEach(function(poly){poly.forEach(function(ring){if(!hit(ring))return;
    var p=ll(ring);if(p.length>1&&p[0][0]===p[p.length-1][0]&&p[0][1]===p[p.length-1][1])p.pop();
    var c=rmClipPoly(p,b);if(c.length>=3)out.push({k:kind,pts:c,closed:true})})})}
  else{var lines=g.type==='LineString'?[g.coordinates]:g.type==='MultiLineString'?g.coordinates:[];
   lines.forEach(function(ln){if(!hit(ln))return;rmClipLine(ll(ln),b).forEach(function(r){out.push({k:2,pts:r,closed:false})})})}
 });
 return out;
}
// Simplify and pack. null when over the device's limits (the caller retries
// with a coarser tolerance).
function rmPack(layers,b,id,tol){
 var rings=[],np=0;
 layers.forEach(function(r){var p=r.closed?rmSimplify(r.pts.concat([r.pts[0]]),tol).slice(0,-1):rmSimplify(r.pts,tol);
  if(p.length>=(r.closed?3:2)){rings.push({k:r.k,pts:p});np+=p.length}});
 if(np>RM_MAXPTS||rings.length>RM_MAXRINGS)return null;
 var o=[Math.round(b[0]*1e4),Math.round(b[1]*1e4),Math.round(b[2]*1e4),Math.round(b[3]*1e4)];
 var buf=new ArrayBuffer(28+rings.length*6+np*4),v=new DataView(buf);
 v.setUint32(0,0x32504D52,true);for(var i=0;i<4;i++)v.setInt32(4+4*i,o[i],true);
 v.setUint16(20,np,true);v.setUint16(22,rings.length,true);v.setUint32(24,id>>>0,true);
 var off=28,po=28+rings.length*6,first=0;
 rings.forEach(function(r){v.setUint16(off,first,true);v.setUint16(off+2,r.pts.length,true);v.setUint8(off+4,r.k);v.setUint8(off+5,0);off+=6;
  r.pts.forEach(function(p){var la=Math.round(p[0]*1e4),lo=Math.round(p[1]*1e4);
   la=Math.min(Math.max(la,o[0]),o[2]);lo=Math.min(Math.max(lo,o[1]),o[3]);   // a border keeps one point past the box
   v.setUint16(po,la-o[0],true);v.setUint16(po+2,lo-o[1],true);po+=4});
  first+=r.pts.length});
 return {buf:buf,points:np,rings:rings.length,tol:tol};
}
// An upload's reply says when a layer could not be drawn: the map is kept
// and tried again later. (Here, not in webui.html: only the Pro serves this.)
function rmErr(d){var e=[];if(d&&d.rainError)e.push('rain radar: '+d.rainError);if(d&&d.radarError)e.push('plane radar: '+d.radarError);
 return e.length?'. Not drawn yet ('+e.join('; ')+'); the device tries again later.':''}
function rmBuild(){
 var st=$('rainMapStatus'),btn=$('rainMapBtn'),b,id=Math.floor(Date.now()/1000),layers=[];
 btn.disabled=true;
 j('/api/config').then(function(c){
  var rn=c.rain||{},rd=c.radar||{},ck=c.clock||{},dev=rn.useDevice!==false,lat=dev?ck.lat:rn.lat,lon=dev?ck.lon:rn.lon;
  var pdev=rd.useDevice!==false,plat=pdev?ck.lat:rd.lat,plon=pdev?ck.lon:rd.lon;
  if(!lat&&!lon)throw new Error('Set and save the radar location first');
  b=rmBoxBoth(lat,lon,plat,plon,rd.rangeKm);
  return RM_FILES.reduce(function(p,f,i){return p.then(function(){
   st.textContent='Downloading map data '+(i+1)+' of 3 from Natural Earth…';
   return fetch(RM_NE+f[0]+'.geojson',{referrerPolicy:'no-referrer'}).then(function(r){if(!r.ok)throw new Error('Map download failed ('+r.status+')');return r.json()})
    .then(function(g){st.textContent='Cutting out the area…';layers=layers.concat(rmLayer(g,f[1],b))})})},Promise.resolve());
 }).then(function(){
  var pk=null;for(var t=0,tol=RM_TOL;t<6&&!pk;t++,tol*=2)pk=rmPack(layers,b,id,tol);
  if(!pk)throw new Error('Too much map detail around this location');
  var fd=new FormData();fd.append('map',new Blob([pk.buf],{type:'application/octet-stream'}),'map.rmap');
  st.textContent='Sending the map to the device…';
  return j('/api/rain/map',{method:'POST',body:fd});
 }).then(function(d){rmShow(d);var e=rmErr(d);if(e)st.textContent+=e;toast(e?'Map installed, but not drawn yet':'Map installed')})
 .catch(function(e){st.textContent=e.message;toast(e.message)})
 .finally(function(){btn.disabled=false});
}

// The map's controls: the page has an empty slot for each (Rain and Radar
// tabs) and calls rmMount() once this file is loaded, after each loadConfig().
var RM_RAIN_HTML='<div class="chk"><input id="rainShowMap" type="checkbox"><label>Map under the radar: land, sea, coast and borders</label></div>'+
 '<div>'+
 '<div class="row"><button class="btn sec" id="rainMapBtn" onclick="rmBuild()">Download map for the radar location</button><button class="btn sec" onclick="rmDelete()">Remove map</button></div>'+
 '<small class="hint" id="rainMapStatus"></small>'+
 '<small class="hint">The map comes from Natural Earth (public domain). Your browser downloads about 17 MB from GitHub, keeps the area around the saved rain and plane radar locations, and sends the device a small map file. The plane radar shows it too. Save a new location first, then download the map again.</small>'+
 '</div>';
var RM_RADAR_HTML='<div class="chk"><input id="radarShowMap" type="checkbox"><label>Map under the radar: land, sea, coast and borders (download it in the Rain tab)</label></div>';
function rmMount(d){
 var r=$('rainMapSlot'),p=$('radarMapSlot');
 if(r&&!$('rainShowMap'))r.innerHTML=RM_RAIN_HTML;
 if(p&&!$('radarShowMap'))p.innerHTML=RM_RADAR_HTML;
 sc('rainShowMap',(C.rain||{}).showMap!==false);sc('radarShowMap',(C.radar||{}).showMap!==false);
 rmShow(d);
}
function rmShow(d){
 var st=$('rainMapStatus');if(!st||!d)return;
 if(!d.present){st.textContent='No map on the device yet.';return}
 st.textContent='Map on the device: '+d.points+' points, '+(d.bytes/1024).toFixed(1)+' KB, '
  +d.box[0].toFixed(2)+','+d.box[1].toFixed(2)+' to '+d.box[2].toFixed(2)+','+d.box[3].toFixed(2)
  +(d.homeInside?'':' (the radar location is outside it: download it again)')
  +(d.radarInside?'; the plane radar shows it too':'; the plane radar is outside it (location or range changed: download it again)');
}
function rmDelete(){if(!confirm('Remove the map from the device?'))return;j('/api/rain/map',{method:'DELETE'}).then(function(d){rmShow(d);toast('Map removed')}).catch(function(e){toast(e.message)})}
