// What the host tests cannot run: setup() and the web handlers need the
// device. This checks, on the sources, that they are wired to the boot-time
// allocation. Each check names the mistake it would catch.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const read=f=>fs.readFileSync(f,'utf8');
// Comments and #include lines do not count.
const strip=t=>t.replace(/\/\*[\s\S]*?\*\//g,'').replace(/\/\/.*$/gm,'').replace(/^#include.*$/gm,'');
const main=strip(read('src/main.cpp'));
const portal=strip(read('src/WebPortal.cpp'));
const screens=strip(read('src/features/ha/HaScreens.cpp'));
const mqtt=strip(read('src/MqttClient.cpp'));
const boot=strip(read('src/features/ha/HaBoot.cpp'));
const at=(t,s)=>{const i=t.indexOf(s);assert.ok(i>=0,'not found: '+s);return i};

// setup(): the allocation comes right after the settings are read, before the
// display, the Wi-Fi and the web server take their memory.
{
 const setup=main.slice(at(main,'void setup()'));
 const load=at(setup,'loadSettings(g_settings)');
 const ha=at(setup,'haBoot(');
 assert.ok(load<ha,'haBoot must come after loadSettings');
 assert.ok(ha<at(setup,'gfxBegin('),'haBoot must come before gfxBegin');
 assert.ok(ha<at(setup,'netBegin('),'haBoot must come before netBegin');
 assert.ok(ha<at(setup,'webPortalBegin('),'haBoot must come before the web server');
 assert.match(setup.slice(ha,ha+80),/haBoot\(haWanted\(g_settings\),\s*g_safeMode\)/,
  'haBoot gets the broker-host rule and the safe-mode flag');
 assert.match(setup.slice(Math.max(0,ha-40),ha),/#if WITH_HA|WITH_HA/,'only in builds with Home Assistant');
}

// The screen store only while Home Assistant is shown (#254): given back in
// setup() before the display and the network take their memory, and followed
// in loop() after the client's turn; the client follows the store.
{
 const setup=main.slice(at(main,'void setup()'));
 const ha=at(setup,'haBoot(');
 const sync=at(setup,'haStoreSync(appHaShown(g_settings));');
 assert.ok(ha<sync&&sync<at(setup,'gfxBegin('),'setup gives the store back right after haBoot');
 const loop=main.slice(at(main,'void loop()'));
 const turn=at(loop,'mqttLoop();');
 assert.ok(at(loop,'if (g_safeMode)')<turn,'after the return of safe mode');
 assert.match(loop.slice(turn,turn+120),/mqttLoop\(\);\s*haStoreSync\(haStoreShown\(g_settings\)\);/,'loop follows the settings after mqttLoop');
 // An HTTPS fetch short of heap gives the store back while another page is on
 // screen, and the Home Assistant page takes it again before it draws.
 const tls=main.slice(at(main,'void appReleaseForTls('),at(main,'void appReleaseForTls(')+900);
 assert.match(tls,/g_onScreenMode != MODE_HA && haScreensHeld\(\)/,'not while the Home Assistant page is on screen');
 assert.match(tls,/g_haTlsReleased = true;\s*haStoreSync\(false\);/,'given back through the sync');
 const draw=loop.slice(at(loop,'DisplayMode* m = activeMode(g_settings);'));
 assert.ok(at(draw,'g_haTlsReleased = false;')<at(draw,'m->service(g_settings);'),'taken again before the page draws');
 const shown=main.slice(at(main,'bool appHaShown(const Settings& s)'),at(main,'static Settings g_settings;'));
 assert.match(shown,/s\.mode == MODE_HA/,'the mode itself');
 assert.match(shown,/s\.mode == MODE_CAROUSEL\) return s\.carouselHa/,'a page of the carousel');
 const follow=mqtt.slice(at(mqtt,'static void followScreenStore()'),at(mqtt,'static bool brokerChanged()'));
 assert.match(follow,/haScreensHeld\(\)/,'the screen topic follows the store');
 assert.match(follow,/subscribe\(H->screenSub\)[^;]*unsubscribe\(H->screenSub\)/,'subscribed with a store, unsubscribed without');
 const conn=mqtt.slice(at(mqtt,'void mqttLoop()'));
 assert.ok(!/g_mqtt->subscribe\(H->screenSub\)/.test(conn),'the connect does not subscribe the screen topic on its own');
 assert.match(boot,/haScreensRelease\(\)/,'the sync gives the store back through the release that writes first');
}

// No fixed arrays or objects left: the store and the client come from boot.
assert.ok(!/static\s+HaScreen\s+g_screens\s*\[/.test(screens),'g_screens must not be a static array');
assert.ok(!/static\s+PubSubClient\s+g_mqtt\b/.test(mqtt),'the MQTT client must not be a static object');
// Failure must come back as a value, not a panic: nothrow forms only.
for(const [name,t] of [['HaScreens.cpp',screens],['MqttClient.cpp',mqtt]]){
 const news=t.match(/\bnew\b[^;]*/g)||[];
 assert.ok(news.length>0,name+' allocates with new');
 for(const n of news)assert.match(n,/std::nothrow/,name+': every new must be new (std::nothrow): '+n);
}

// Nothing else decides "wanted" with its own rule: the status code and the
// save reply ask haProblem() with the same haWanted() setting rule.
{
 const st=portal.slice(at(portal,'static void handleStatus()'),at(portal,'static String netFingerprint'));
 assert.match(st,/haNote\s*=\s*haProblem\(haWanted\(\*S\)\)/,'handleStatus asks haProblem(haWanted(*S))');
 assert.match(st,/d\.ha\s*=\s*haNote\b/,'handleStatus puts the note into the status field');
 const post=portal.slice(at(portal,'static void handlePostConfig()'),at(portal,'static void handleScan()'));
 assert.match(post,/haNote\s*=\s*haProblem\(haWanted\(\*S\)\)/,'the save asks haProblem(haWanted(*S))');
 assert.match(post,/res\["ha"\]\s*=\s*haNote\b/,'the save reply carries the Home Assistant note');
}

// The loop and the carousel need no change, because a missing store answers
// "no screens"; but the loop must not use the client without one.
{
 const loop=mqtt.slice(at(mqtt,'void mqttLoop()'));
 const guard=at(loop,'if (!g_mqtt) return;');
 assert.ok(guard<at(loop,'g_mqtt->'),'mqttLoop checks for a client before it uses it');
}
// A failed boot must not leave memory taken.
assert.match(boot,/haScreensFree\(\)/,'the boot code gives the store back when the client fails');

// The ESP8266's second heap (src/IramHeap.h): made in haBoot() only, after the
// off and safe-mode returns and before the two allocations, so they are in it
// ahead of any TLS record buffer, and there is none without Home Assistant.
{
 const body=boot.slice(at(boot,'HaState haBoot('),at(boot,'HaState haState()'));
 const begin=at(body,'iramHeapBegin();');
 assert.ok(at(body,'HA_STATE_SAFE_MODE')<begin,'no second heap when Home Assistant is off or in safe mode');
 assert.ok(begin<at(body,'haScreensAlloc()'),'the second heap exists before the store is taken');
 for(const [name,t] of [['main.cpp',main],['WebPortal.cpp',portal],['HaScreens.cpp',screens],['MqttClient.cpp',mqtt]])
  assert.ok(!/iramHeapBegin\(/.test(t),name+' must not make the second heap');
 const iram=strip(read('src/IramHeap.cpp'));
 assert.match(iram,/extern "C" void umm_init_iram\(void\) \{\}/,'IramHeap.cpp replaces the core\'s start of the second heap with nothing');
 assert.match(iram,/umm_init_iram_ex\(mmu_sec_heap\(\), size, true\)/,'iramHeapBegin() makes it at the core\'s address');
 assert.ok(!/IRAM_HEAP_SIZE/.test(iram),'and from all the free instruction RAM, not a smaller part');
}
console.log('ha wiring tests passed');
