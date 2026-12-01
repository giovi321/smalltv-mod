// A check on the sources: GET /api/scan frees the running theme in its own
// handler, AFTER the password check and BEFORE the scan starts. A scan keeps
// the radio's results and the reply's document in the heap at once, and beside
// a running theme that is too much on the ESP8266. The release comes after
// requireAuth(), so a client without the password cannot blank the screen.
// It uses appRelease(): every mode frees itself at the request limits
// (ThemeMode::freeForRequest), so a theme with enough room stays on screen.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');

const root=process.env.SRC_ROOT||'src';
const portal=fs.readFileSync(path.join(root,'WebPortal.cpp'),'utf8');
const body=(text,head)=>{const i=text.indexOf(head);assert.ok(i>=0,'not found: '+head);
 const k=text.indexOf('\n}\n',i);assert.ok(k>i,'end of '+head);return text.slice(i,k)};
const count=(text,needle)=>text.split(needle).length-1;

const scan=body(portal,'static void handleScan() {');
const auth=scan.indexOf('requireAuth()');
const rel=scan.indexOf('appRelease();');
const run=scan.indexOf('WiFi.scanNetworks(');

// 1. The password check is the first thing the handler does, and it leaves.
assert.ok(/^static void handleScan\(\) \{\s*if \(!requireAuth\(\)\) return;/.test(scan),
  'the scan checks the password first and returns when it fails');
// 2. It frees the theme, once, after that check (nothing is freed for a client
//    that has no password) and before it scans.
assert.equal(count(scan,'appRelease();'),1,'the scan calls appRelease() once');
assert.ok(auth>=0&&rel>auth,'the scan frees after requireAuth()');
assert.ok(run>rel,'the scan frees before WiFi.scanNetworks()');
// 3. It uses the request limits (appRelease), not a release of everything.
assert.ok(!/release\(|UINT32_MAX/.test(scan),'no unconditional release in the scan');
// 4. The release is a plain statement, not inside a branch of the handler
//    (the scan's own `if` checks are the password and the empty result).
assert.ok(/\n  appRelease\(\);\n/.test(scan),'appRelease() is a statement of the handler body');
// 5. appRelease() is declared in this file (it lives in main.cpp).
assert.ok(/extern void appRelease\(\);/.test(portal),'appRelease() is declared');

console.log('scan release wiring: all passed');
