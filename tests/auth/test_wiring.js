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
 assert.ok(/int r = digestLogin\(\);/.test(b)&&/if \(r >= 0\) \{/.test(b),'a request with a Digest header goes to digestLogin');
 assert.ok(/return r == digestauth::Ok;/.test(b),'only Ok lets the request through (not Stale)');
 assert.ok(/if \(stale\) \*stale = \(r == digestauth::Stale\);/.test(b),'a stale nonce is reported for stale=true');
 assert.ok(/return basicLogin\(\);/.test(b),'Basic and the ESP32 use the core check');
 const d=body(portal,'static int __attribute__((noinline)) digestLogin() {');
 assert.ok(/digestauth::isDigestScheme\(/.test(d)&&/return -1;/.test(d),'only a Digest header goes to digestauth');
 assert.ok(/digestauth::check\(/.test(d),'the ESP8266 checks Digest with digestauth');
 assert.ok(/DigestCrypto\(\), reinterpret_cast<const uint8_t\*>\(g_digestKey\), millis\(\),/.test(d),'the check uses the boot key and millis()');
 assert.ok(/char method\[8\];\s*digestauth::copyP\(method, sizeof method, methodName\(server\.method\(\)\)\);/.test(d),
  'the method name is copied out of flash into a small buffer before it is hashed');
 assert.ok(/method, server\.uri\(\)\.c_str\(\), S->auth\.user\.c_str\(\), S->auth\.pass\.c_str\(\), AUTH_REALM\)/.test(d),
  'the check gets the real method, the request path and the stored login');
 const mn=body(portal,'static digestauth::PStr methodName(HTTPMethod m) {');
 assert.ok(!/return "/.test(mn),'the method names are not plain (RAM) literals');
 for(const m of ['POST','PUT','DELETE','HEAD','PATCH','OPTIONS','GET'])
  assert.ok(new RegExp('return DIGESTAUTH_P\\("'+m+'"\\);').test(mn),'method '+m+' comes from flash');
 assert.ok(/default:\s*return DIGESTAUTH_P\("GET"\);/.test(mn),'an unknown method hashes as GET, as before');
 const bl=body(portal,'static bool __attribute__((noinline)) basicLogin() {');
 assert.ok(/server\.authenticate\(S->auth\.user\.c_str\(\), S->auth\.pass\.c_str\(\)\)/.test(bl),'Basic uses the core check');
}
// 2a. The 401 asks with a nonce made from the same key and clock, and says stale only when told to.
{
 const b=body(portal,'static void __attribute__((noinline)) sendChallenge(bool stale) {');
 assert.ok(/digestauth::makeNonce\(DigestCrypto\(\), reinterpret_cast<const uint8_t\*>\(g_digestKey\), millis\(\), nonce\);/.test(b),'the nonce comes from the boot key and millis()');
 assert.ok(/addChallengeHeader\(nonce, stale\)/.test(b),'the stale flag goes to the header');
 assert.ok(/server\.send\(401,/.test(b),'the challenge is sent as a 401, after the header buffer is gone');
 const s=body(portal,'static void __attribute__((noinline)) addChallengeHeader(const char* nonce, bool stale) {');
 assert.ok(/static_assert\(sizeof\(AUTH_REALM\) \+ 89 <= sizeof value,/.test(s),'the challenge text always fits (there is no fallback)');
 assert.ok(!/requestAuthentication/.test(b.split('#else')[0]+s),'no fallback to the library 401 on the ESP8266 (its String temporaries cost 200 B of stack)');
 assert.ok(/digestauth::challenge\(value, sizeof value, AUTH_REALM, nonce, stale\)/.test(s),'the stale flag goes into the challenge');
 assert.ok(/server\.sendHeader\(F\("WWW-Authenticate"\), value\)/.test(s),'the challenge text is the WWW-Authenticate header (the name from flash)');
 assert.ok(!/server\.send\(/.test(s),'the text buffer is gone before the 401 is sent (the send is in sendChallenge)');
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
 assert.equal(calls,1,'server.authenticate( is called in exactly one place (basicLogin), found '+calls);
 assert.deepEqual(keyFiles,['WebPortal.cpp'],'the nonce key stays in WebPortal.cpp');
 assert.ok(/g_digestKey[^;]*ESP\.random\(\)|ESP\.random\(\)[^;]*g_digestKey/.test(portal),'the nonce key comes from ESP.random()');
}
// 2e. The stack plan (TRAPS T12, T13, T81): the HMAC is built by hand on
// BearSSL's hash, not through the core's helper (which keeps a 464-byte frame
// and reads 1,024 bytes past the message); the crypto is a policy the stack
// tools can follow, not a table of function pointers; the steps are noinline siblings.
{
 assert.ok(!/#include <Crypto\.h>|experimental::crypto|hmacCT/.test(portal),'WebPortal.cpp does not use the core HMAC helper');
 assert.ok(/#include <bearssl\/bearssl_hash\.h>/.test(portal),'the hash is BearSSL\'s');
 const sha=body(portal,'struct DigestSha256 {');
 assert.ok(/br_sha256_init\(&ctx\)/.test(sha)&&/br_sha256_update\(&ctx, p, n\)/.test(sha)&&/br_sha256_out\(&ctx, out\)/.test(sha),'the policy calls the three br_sha256 functions directly');
 const cr=body(portal,'struct DigestCrypto {');
 assert.ok(/digestauth::hmac16Sha256\(sha, key, msg, len, out\)/.test(cr),'the HMAC is the one in DigestAuth.h');
 assert.ok(/digestMd5Hex\(parts, count, out\)/.test(cr),'MD5 goes to the core MD5Builder');
 for(const head of ['static int __attribute__((noinline)) digestLogin() {','static bool __attribute__((noinline)) basicLogin() {',
                    'static void __attribute__((noinline)) addChallengeHeader(const char* nonce, bool stale) {',
                    'static void __attribute__((noinline)) sendChallenge(bool stale) {'])
  assert.ok(portal.includes(head),'noinline sibling: '+head);
 const dh=fs.readFileSync(path.join(root,'DigestAuth.h'),'utf8');
 assert.ok(!/\(\*\s*\w+\s*\)\s*\(/.test(dh),'DigestAuth.h has no function pointer');
 assert.ok(!/struct Crypto\b/.test(dh),'no table of function pointers: the crypto is a template parameter');
 assert.ok(/DIGESTAUTH_NOINLINE static Result checkResponse\(/.test(dh)&&/DIGESTAUTH_NOINLINE static bool nonceValid\(/.test(dh),
  'the MD5 side and the HMAC side are noinline siblings');
 const ck=body(dh,'static inline Result check(');
 assert.ok(/checkResponse\(crypto, header, headerLen,/.test(ck)&&/nonceValid\(crypto, key, nowMs,/.test(ck),'check() calls the two siblings in turn');
 assert.ok(!/\bFields\b|parseHeader/.test(ck),'check() holds no parsed fields while the HMAC runs');
 assert.ok(/static_assert\(kKeyLen == 32,/.test(dh),'hmac16Sha256 hard-codes a 32-byte key: any other length must not compile');
 const hm=body(dh,'static inline void hmac16Sha256(');
 assert.ok(/0x36/.test(hm)&&/0x5c/.test(hm),'the two HMAC pads');
}
// 2d. In the pure header the secrets are compared without an early exit.
{
 const dh=fs.readFileSync(path.join(root,'DigestAuth.h'),'utf8');
 const nv=body(dh,'DIGESTAUTH_NOINLINE static bool nonceValid(');
 assert.ok(/ctEqual\(expect, nonce, kNonceLen\)/.test(nv)&&!/memcmp|strcmp|strncmp/.test(nv),'nonce tag compared in constant time');
 const ck=body(dh,'DIGESTAUTH_NOINLINE static Result checkResponse(');
 assert.ok(/ctEqual\(expect, got, 32\)/.test(ck),'response compared in constant time');
 const ct=body(dh,'static inline bool ctEqual(');
 assert.ok(/diff \|= /.test(ct)&&!/return/.test(ct.replace(/return diff == 0;/,'')),'ctEqual has no early exit');
 assert.ok(!/(strcmp|strncmp|bcmp)\(/.test(dh),'no strcmp-style compare in DigestAuth.h');
 assert.equal((dh.match(/memcmp\(/g)||[]).length,1,'memcmp only for the request path in checkResponse()');
 assert.ok(!/(Serial|printf)\s*\(/.test(dh),'DigestAuth.h prints nothing');
}
// 2f. RAM (TRAPS: ESP8266 .rodata is RAM). The parser's names and the 401's text
// are PROGMEM (DIGESTAUTH_P), so no function of the Digest code holds a plain
// string literal. Comments are not code; the char literals ':' etc. are fine.
{
 const dh=fs.readFileSync(path.join(root,'DigestAuth.h'),'utf8');
 const heads=['static inline bool isDigestScheme(','static inline Piece* fieldFor(','static inline bool parseHeader(',
              'static inline void response(','DIGESTAUTH_NOINLINE static Result checkResponse(','static inline size_t challenge(',
              'static inline bool appendP(','static inline bool append('];
 for(const h of heads){
  const code=body(dh,h).replace(/\/\/.*$/gm,'').replace(/'(?:[^'\\]|\\.)'/g,"''").replace(/DIGESTAUTH_P\("(?:[^"\\]|\\.)*"\)/g,'');
  assert.ok(!/"/.test(code),'a plain string literal (RAM) in '+h+': '+(code.match(/.*".*/)||[''])[0].trim());
 }
 // The device's flash text: PSTR() in a plain struct (no conversion to const char*), read with pgm_read_byte only.
 // (Host tests cannot compile this branch; the text is what is checked here.)
 assert.ok(/#if defined\(ARDUINO_ARCH_ESP8266\)\nstruct PStr \{\n  const char\* p;\n\};\n/.test(dh),'the device PStr is a plain struct, with no conversion to const char*');
 assert.ok(/#define DIGESTAUTH_P\(s\) \(::digestauth::PStr\{PSTR\(s\)\}\)\n/.test(dh),'the device DIGESTAUTH_P puts the text in flash with PSTR');
 assert.ok(/static inline uint8_t pByte\(PStr s, size_t i\) \{ return pgm_read_byte\(s\.p \+ i\); \}/.test(dh),'the device reads flash text with pgm_read_byte');
 assert.equal((dh.match(/pgm_read_byte\(/g)||[]).length,1,'pgm_read_byte is used in one place (pByte)');
 assert.ok(!/(strlen_P|strcpy_P|memcpy_P|strncasecmp_P|strcmp_P)\(/.test(dh),'flash text is read through pByte only');
 assert.ok(!/static const Slot|struct Slot/.test(dh),'the field table is code, not a RAM table');
 assert.ok(!/static const Piece /.test(dh),'no static Piece (its text would sit in RAM)');
 const cw=fs.readFileSync(path.join(root,'WebPortal.cpp'),'utf8');
 const dl=body(cw,'static int __attribute__((noinline)) digestLogin() {');
 assert.ok(!/"[A-Za-z]/.test(dl.replace(/F\("Authorization"\)/,'').replace(/\/\/.*$/gm,'')),'digestLogin holds no plain text literal');
}
// 3. The firmware upload callback runs before the final handler: same rule (the
// password alone decides whether a login is needed). The login is checked ONCE,
// at UPLOAD_FILE_START, and latched for the rest of the request (UploadLatch.h),
// as the theme upload does: a nonce that runs out during a long upload must not
// cut it off (review of #166). The final handler uses the latched result.
{
 const b=body(portal,'static void handleUpdateUpload() {');
 const d=body(portal,'static void handleUpdateDone() {');
 assert.ok(/#include "UploadLatch\.h"/.test(portal),'WebPortal.cpp includes UploadLatch.h');
 assert.ok(/^static UploadLatch g_updateLatch;$/m.test(portal),'one latch for the firmware upload');
 const start=b.indexOf('if (up.status == UPLOAD_FILE_START) {');
 const latch=b.indexOf('g_updateLatch.start(guardAllowed() && (!S->auth.pass.length() || loginValid(nullptr)));');
 const gate=b.indexOf('if (!g_updateLatch.allows()) {');
 assert.ok(start>=0&&latch>start,'the START branch decides the latch: guard, then the password alone, then the login');
 assert.equal((b.match(/loginValid\(/g)||[]).length,1,'the upload callback asks for the login in one place only (not on every chunk)');
 assert.equal((b.match(/guardAllowed\(/g)||[]).length,1,'the upload callback asks the guard in one place only');
 assert.ok(gate>latch,'the gate on the latched result comes after the START decision');
 assert.ok(/if \(up\.status != UPLOAD_FILE_START\) Update\.end\(\);\s*return;/.test(b.slice(gate)),'a closed latch aborts a begun update and writes nothing');
 const abort=b.search(/if \(up\.status == UPLOAD_FILE_ABORTED\) \{\s*g_updateLatch\.abort\(\);/);
 assert.ok(abort>gate&&abort>b.indexOf('Update.end();',b.indexOf('UPLOAD_FILE_ABORTED')),'an aborted upload closes the latch after the abort of the update');
 assert.ok(abort<b.indexOf('yield();'),'the abort is closed before the callback returns');
 assert.ok(gate<b.indexOf('Update.begin(')&&gate<b.indexOf('Update.write('),'the gate is before the first write to flash');
 const dCode=d.slice('static void handleUpdateDone() {'.length).replace(/\/\/.*$/gm,'').trimStart();
 assert.ok(/^bool hadFile = g_updateHadFile;\s*g_updateHadFile = false;\s*if \(!g_updateLatch\.finish\(\) && !requireAuth\(\)\) return;/.test(dCode),
  'the final handler takes the file flag and the latched result once, and asks for the login itself only when there is none');
}
// 3a. A POST whose body is not a multipart form reaches the upload callbacks on
// the ESP32 core with no upload object, and server.upload() would read through
// a null pointer (#171). Both callbacks ask first, and the firmware handler
// answers 400 to a request without a file instead of "OK" and a reboot.
{
 const theme=fs.readFileSync(path.join(root,'features/theme/ThemeWeb.cpp'),'utf8');
 assert.ok(/bool uploadInProgress\(\) const \{ return _currentUpload != nullptr; \}/.test(portal),'the server tells whether an upload object exists');
 const b=body(portal,'static void handleUpdateUpload() {');
 const ask=b.indexOf('if (!server.uploadInProgress()) return;');
 assert.ok(ask>=0&&ask<b.indexOf('server.upload()'),'the firmware upload callback asks before server.upload()');
 const r=body(theme,'void receiveUpload() {');
 const askT=r.indexOf('if (!uploadActive()) return;');
 assert.ok(askT>=0&&askT<r.indexOf('server->upload()'),'the theme upload callback asks before server->upload()');
 assert.ok(/uploadActive = uploadInProgress;/.test(theme),'themeWebBegin keeps the check');
 assert.ok(/themeWebBegin\(server, settings, requireAuth, guardAllowed, loginOk, uploadInProgress\);/.test(portal),'WebPortal passes the check to the theme routes');
 assert.ok(/if \(up\.status == UPLOAD_FILE_START\) \{\s*g_updateHadFile = true;/.test(b),'a firmware file sets the flag at its start');
 assert.ok(/if \(up\.status == UPLOAD_FILE_ABORTED\) \{[^}]*g_updateHadFile = false;/.test(b),'an abort clears the flag');
 const d=body(portal,'static void handleUpdateDone() {');
 const no=d.indexOf('if (!hadFile) {');
 assert.ok(no>d.indexOf('requireAuth()'),'the missing-file answer comes after the login');
 const blk=d.slice(no,d.indexOf('return;',no));
 assert.ok(/server\.send\(400,/.test(blk),'a request without a file gets 400');
 assert.ok(no<d.indexOf('scheduleReboot('),'and returns before the reboot');
}
// 3a. A latch never outlives its request: the core can drop a request after a
// finished upload part with neither ABORTED nor the final handler (a read
// timeout in the next form field, Parsing-impl.h: return false, CLIENT_MUST_STOP).
// One request runs inside one handleClient() call, so the loop closes the latch
// before every call, and that is the only place that serves requests.
{
 const lp=body(portal,'void webPortalLoop() {').replace(/^\s*\/\/.*\n/gm,'');
 const close=lp.indexOf('g_updateLatch.abort();');
 const serve=lp.indexOf('server.handleClient();');
 assert.ok(close>=0&&serve>close,'the loop closes the upload latch before server.handleClient()');
 assert.ok(!/#if/.test(lp.slice(close,serve)),'the close is not inside a conditional');
 const before=lp.slice(0,close);
 assert.equal((before.match(/^#if/gm)||[]).length,(before.match(/^#endif/gm)||[]).length,'every conditional before the close is already closed (the close is on every board)');
 assert.equal((portal.match(/server\.handleClient\(\)/g)||[]).length,1,'requests are served in one place only');
}
// 3b. The key is drawn again whenever millis() wraps (49.7 days), so a sniffed
// header cannot open the device again 2^32 ms later (review of #166). The loop
// asks the watch before it serves a request; boot and wrap use the same draw.
{
 const dh=fs.readFileSync(path.join(root,'DigestAuth.h'),'utf8');
 assert.ok(/struct WrapWatch \{/.test(dh),'the pure wrap watch is in DigestAuth.h');
 assert.ok(/^static digestauth::WrapWatch g_wrapWatch;$/m.test(portal),'one watch on the device');
 const dk=body(portal,'static void drawDigestKey() {');
 assert.ok(/for \(size_t i = 0; i < sizeof g_digestKey \/ sizeof g_digestKey\[0\]; i\+\+\) g_digestKey\[i\] = ESP\.random\(\);/.test(dk),
  'every word of the key comes from the hardware RNG');
 assert.equal((portal.match(/ESP\.random\(\)/g)||[]).length,1,'ESP.random() is called in drawDigestKey only');
 const bg=body(portal,'void webPortalBegin(Settings& settings) {');
 assert.ok(/#if defined\(SMALLTV_FAMILY_ESP8266\)\n[^#]*drawDigestKey\(\);/.test(bg),'the key is drawn at boot, ESP8266 only');
 const lp=body(portal,'void webPortalLoop() {').replace(/^\s*\/\/.*\n/gm,'');
 const tick=lp.indexOf('if (g_wrapWatch.wrapped(millis())) drawDigestKey();');
 assert.ok(tick>=0,'the loop draws a new key when the clock wraps');
 assert.ok(tick<lp.indexOf('server.handleClient();'),'the wrap is seen before the next request is served');
 assert.ok(/#if defined\(SMALLTV_FAMILY_ESP8266\)\n  if \(g_wrapWatch/.test(lp),'ESP8266 only (the ESP32 build has no key of ours)');
}
// 3c. The PR's own texts do not point at a script that is not in the repository.
for(const f of files){
 assert.ok(!/dg45-stack|scripts\/dg\d+/.test(fs.readFileSync(f,'utf8')),f+' names a helper script that is not in the repository');
}
// 4. The theme upload: its login is decided once at the start and latched for
// the request (UploadLatch.h), as for the firmware upload, so a nonce that runs
// out while a large package streams in does not refuse it at the end (#172).
{
 const theme=fs.readFileSync(path.join(root,'features/theme/ThemeWeb.cpp'),'utf8');
 assert.ok(/#include "UploadLatch\.h"/.test(theme),'ThemeWeb.cpp includes UploadLatch.h');
 assert.ok(!/uploadAllowed/.test(theme),'no separate flag next to the latch');
 const r=body(theme,'void receiveUpload() {');
 assert.ok(r.includes('uploadLatch.start(allowed() && (!settings->auth.pass.length() || loginOk()));'),
  'theme upload: guard, then the password alone, then the login, latched at the start');
 assert.equal((r.match(/loginOk\(/g)||[]).length,1,'the upload callback asks for the login in one place only');
 const f=body(theme,'void finishUpload() {');
 const fin=f.indexOf('const bool latched = uploadLatch.finish();');
 const ask=f.indexOf('if (!latched && !auth())');
 assert.ok(fin>=0&&ask>fin,'the final handler takes the latched result once, and logs in itself only without one');
 assert.equal((f.match(/auth\(\)/g)||[]).length,1,'the final handler asks for the login once at most');
 assert.ok(/void resetUpload\(\) \{[^}]*uploadLatch\.abort\(\);/.test(theme),'a reset closes the latch');
 // Every latch is closed before each handleClient(): a request the core drops
 // halfway must not leave one open for the next request.
 const lp=body(portal,'void webPortalLoop() {').replace(/^\s*\/\/.*\n/gm,'');
 const serve=lp.indexOf('server.handleClient();');
 for(const close of ['themeWebCloseLatch();','rainMapWebCloseLatch();']){
  const at=lp.indexOf(close);
  assert.ok(at>=0&&serve>at,close+' runs before server.handleClient()');
  assert.equal(lp.indexOf(close,at+1),-1,close+' once');
 }
 assert.ok(/void themeWebCloseLatch\(\) \{ uploadLatch\.abort\(\); \}/.test(theme),'themeWebCloseLatch closes the latch');
 const rain=fs.readFileSync(path.join(root,'features/rain/RainMapWeb.cpp'),'utf8');
 assert.ok(/void rainMapWebCloseLatch\(\) \{ g_latch\.abort\(\); \}/.test(rain),'rainMapWebCloseLatch closes the latch');
}
// A notification upload must pass the same checks before touching LittleFS.
// A dropped request may never reach finish(), so the loop cleans up too.
{
 const upload=body(portal,'static void upload() {');
 const start=upload.indexOf('latch.start(guardAllowed() && (!S->auth.pass.length() || loginOk()));');
 const reject=upload.indexOf('if (!latch.allows()) return;');
 assert.ok(start>=0&&reject>start&&upload.indexOf('LittleFS.')>reject);
 const chunk=upload.indexOf('if (!latch.allows() || failure) return;');
 assert.ok(chunk>reject&&upload.indexOf('staging.write(')>chunk);
 const finish=body(portal,'static void finish() {');
 assert.ok(finish.includes('if (!latch.allows()) {')&&finish.includes('if (requireAuth())'));
 const cleanup=body(portal,'static void resetUpload() {');
 assert.ok(cleanup.includes('latch.abort();'));
 const loop=body(portal,'void webPortalLoop() {');
 assert.ok(loop.indexOf('notifyPack::resetUpload();')>loop.indexOf('server.handleClient();'));
 assert.ok(body(portal,'static void removeInstalled() {').includes('if (!requireAuth()) return;'));
}
// 5. Save and import (both can carry the password, and the remove key) start with the login check.
for(const head of ['static void handlePostConfig() {','static void handleImport() {']){
 const b=body(portal,head);
 assert.ok(b.slice(head.length).trimStart().startsWith('if (!requireAuth()) return;'),head+' must start with requireAuth()');
}
console.log('password wiring tests passed');
