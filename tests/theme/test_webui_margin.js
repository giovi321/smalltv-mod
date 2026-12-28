// The web UI shows why a theme did not run when the device refused it for lack
// of memory (the "themeError" field of /api/status, theme memory margin).
// Property: the text appears in the status box when the field is there, and
// nothing is added when it is not.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const vm=require('node:vm');
const html=fs.readFileSync('src/webui.html','utf8');
const start=html.indexOf('function themeNote(');
assert.ok(start>0,'themeNote() not found in src/webui.html');
const code=html.slice(start,html.indexOf('\n}',start)+2);
const context={};
vm.createContext(context);vm.runInContext(code,context);

assert.equal(context.themeNote(undefined),'');
assert.equal(context.themeNote(''),'');
assert.match(context.themeNote('not enough memory to run this theme'),/not enough memory to run this theme/);
// A text from the device is shown as text, never as markup (the status box is built with innerHTML).
assert.ok(!/[<>]/.test(context.themeNote('<b>x</b>')));

// A failed save of the picked theme (review of #147, round 2, point 5): the
// theme runs, so the line must not say "Not run". The device sends this text
// in the same field as a refusal; the page tells them apart by it. The text
// the firmware sends is read from ThemeMode.h, so the two cannot drift apart.
const mode=fs.readFileSync('src/features/theme/ThemeMode.h','utf8');
const m=/void saveFailed\(\) \{\s*refusal_ = (?:F\()?"([^"]+)"\)?;/.exec(mode);
assert.ok(m,'saveFailed() text not found in ThemeMode.h');
const saveFailed=context.themeNote(m[1]);
assert.ok(!/Not run/i.test(saveFailed),'a failed save is shown as "Not run": '+saveFailed);
assert.match(saveFailed,/runs/i);
assert.match(saveFailed,/not saved|could not be saved|saving .* failed/i);
assert.match(saveFailed,/restart/i);
assert.ok(!/[<>]/.test(saveFailed));
// A refusal keeps its wording.
assert.match(context.themeNote('not enough memory to run this theme'),/^Not run: /);
// The wording is the page's own: it does not repeat the device's text.
assert.notEqual(saveFailed,m[1]);

// showStatus() puts it in the status box.
const show=html.slice(html.indexOf('function showStatus('),html.indexOf('\n}',html.indexOf('function showStatus('))+2);
assert.ok(show.includes("themeNote(s.themeError)"),'showStatus() does not use themeNote(s.themeError)');
assert.match(show,/themeNote\(s\.themeError\)\?kv\('Theme'/);
console.log('web UI theme margin tests passed');
