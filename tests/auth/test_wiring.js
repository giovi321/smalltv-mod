// A check on the sources: every place that decides "is this page locked?"
// must look at the stored password alone, and the two requests that can
// change the password (save and import) must sit behind the login.
// The decision itself is tested in test_settings.cpp; this keeps the places
// that use it from drifting back to a second switch.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');

const root=process.env.SRC_ROOT||'src';
const files=[];
(function walk(d){for(const f of fs.readdirSync(d,{withFileTypes:true})){
 const p=path.join(d,f.name);
 if(f.isDirectory())walk(p);
 else if(/\.(cpp|h|ino)$/.test(f.name)&&f.name!=='webui.h')files.push(p);}})(root);

// 1. No code reads a separate "enabled" switch for the web password.
for(const f of files){
 const text=fs.readFileSync(f,'utf8');
 assert.ok(!/\bauth\s*\.\s*enabled\b/.test(text),f+' still reads auth.enabled');
}

const portal=fs.readFileSync(path.join(root,'WebPortal.cpp'),'utf8');
const body=(text,head)=>{const i=text.indexOf(head);assert.ok(i>=0,'not found: '+head);
 const k=text.indexOf('\n}\n',i);assert.ok(k>i,'end of '+head);return text.slice(i,k)};

// 2. The login check: a stored password, nothing else.
{
 const b=body(portal,'static bool requireAuth() {');
 assert.ok(/if \(!S->auth\.pass\.length\(\)\) return true;/.test(b),'requireAuth looks at the password alone');
 assert.ok(/loginValid\(&stale\)/.test(b),'requireAuth checks the login');
 assert.ok(/sendChallenge\(stale\)/.test(b),'requireAuth answers a failed login with a challenge');
}
// 2b. The login itself: Digest goes to digestauth on the ESP8266 only; Basic
// (and everything on the ESP32, whose core has the fix) stays with the core.
{
 const b=body(portal,'static bool loginValid(bool* stale) {');
 assert.ok(/#if defined\(SMALLTV_FAMILY_ESP8266\)/.test(b),'digestauth is for the ESP8266 only');
 assert.ok(/digestauth::isDigestScheme\(/.test(b),'only a Digest header goes to digestauth');
 assert.ok(/digestauth::check\(/.test(b),'the ESP8266 checks Digest with digestauth');
 assert.ok(/return r == digestauth::Ok;/.test(b),'only Ok lets the request through (not Stale)');
 assert.ok(/if \(stale\) \*stale = \(r == digestauth::Stale\);/.test(b),'a stale nonce is reported for stale=true');
 assert.ok(/kDigestCrypto, reinterpret_cast<const uint8_t\*>\(g_digestKey\), millis\(\),/.test(b),'the check uses the boot key and millis()');
 assert.ok(/methodName\(server\.method\(\)\), server\.uri\(\)\.c_str\(\), S->auth\.user\.c_str\(\), S->auth\.pass\.c_str\(\), AUTH_REALM\)/.test(b),
  'the check gets the real method, the request path and the stored login');
 assert.ok(/server\.authenticate\(S->auth\.user\.c_str\(\), S->auth\.pass\.c_str\(\)\)/.test(b),'Basic and the ESP32 use the core check');
}
// 2a. The 401 asks with a nonce made from the same key and clock, and says stale only when told to.
{
 const b=body(portal,'static void sendChallenge(bool stale) {');
 assert.ok(/digestauth::makeNonce\(kDigestCrypto, reinterpret_cast<const uint8_t\*>\(g_digestKey\), millis\(\), nonce\);/.test(b),'the nonce comes from the boot key and millis()');
 assert.ok(/digestauth::challenge\(value, sizeof value, AUTH_REALM, nonce, stale\)/.test(b),'the stale flag goes into the challenge');
 assert.ok(/server\.send\(401,/.test(b),'the challenge is sent as a 401');
}
// 2c. server.authenticate() is called in that one place, and the nonce key
// never leaves WebPortal.cpp (it is drawn at boot and never saved).
{
 let calls=0,keyFiles=[];
 for(const f of files){
  const text=fs.readFileSync(f,'utf8');
  calls+=(text.match(/\.authenticate\(/g)||[]).length;
  if(/g_digestKey/.test(text))keyFiles.push(path.basename(f));
 }
 assert.equal(calls,1,'server.authenticate( is called in exactly one place (loginValid), found '+calls);
 assert.deepEqual(keyFiles,['WebPortal.cpp'],'the nonce key stays in WebPortal.cpp');
 assert.ok(/g_digestKey[^;]*ESP\.random\(\)|ESP\.random\(\)[^;]*g_digestKey/.test(portal),'the nonce key comes from ESP.random()');
}
// 2d. In the pure header the secrets are compared without an early exit.
{
 const dh=fs.readFileSync(path.join(root,'DigestAuth.h'),'utf8');
 const nv=body(dh,'static inline bool nonceValid(');
 assert.ok(/ctEqual\(expect, nonce, kNonceLen\)/.test(nv)&&!/memcmp|strcmp|strncmp/.test(nv),'nonce tag compared in constant time');
 const ck=body(dh,'static inline Result check(');
 assert.ok(/ctEqual\(expect, got, 32\)/.test(ck),'response compared in constant time');
 const ct=body(dh,'static inline bool ctEqual(');
 assert.ok(/diff \|= /.test(ct)&&!/return/.test(ct.replace(/return diff == 0;/,'')),'ctEqual has no early exit');
 assert.ok(!/(strcmp|strncmp|bcmp)\(/.test(dh),'no strcmp-style compare in DigestAuth.h');
 assert.equal((dh.match(/memcmp\(/g)||[]).length,1,'memcmp only for the request path in check()');
 assert.ok(!/(Serial|printf)\s*\(/.test(dh.replace(/snprintf\(out, cap,/,'')),'DigestAuth.h prints nothing');
}
// 3. The firmware upload callback runs before the final handler: same rule.
{
 const b=body(portal,'static void handleUpdateUpload() {');
 assert.ok(/if \(S->auth\.pass\.length\(\) &&\s*!loginValid\(nullptr\)\)/.test(b),'upload callback: password alone, then the login');
}
// 4. The theme upload.
{
 const theme=fs.readFileSync(path.join(root,'features/theme/ThemeWeb.cpp'),'utf8');
 assert.ok(/uploadAllowed = allowed\(\) && \(!settings->auth\.pass\.length\(\) \|\| loginOk\(\)\)/.test(theme),
  'theme upload: password alone, then the login');
}
// 5. Save and import (both can carry the password, and the remove key) start with the login check.
for(const head of ['static void handlePostConfig() {','static void handleImport() {']){
 const b=body(portal,head);
 assert.ok(b.slice(head.length).trimStart().startsWith('if (!requireAuth()) return;'),head+' must start with requireAuth()');
}
console.log('password wiring tests passed');
