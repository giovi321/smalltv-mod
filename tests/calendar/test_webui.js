// The Calendar tab of the settings page, run with a small fake DOM (like
// tests/sun/test_webui.js). No browser needed.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const html = fs.readFileSync('src/webui.html', 'utf8');
const begin = html.indexOf('// calendar begin');
const end = html.indexOf('// calendar end');
assert.ok(begin > 0 && end > begin, 'markers "// calendar begin" / "// calendar end" not found in webui.html');
const code = html.slice(begin, end);

const ids = ['calSource', 'calUrl', 'calUrlClear', 'calUrlHint', 'calIcsHint', 'calHookHint', 'calDays',
  'calPollSec', 'calShowAllDay', 'calShowLocation'];
const nodes = {};
for (const id of ids) nodes[id] = { value: '', textContent: '', placeholder: '', checked: false, style: {} };
const context = {
  $: id => nodes[id], JSON, Math, parseInt,
  sv: (id, v) => { nodes[id].value = v != null ? String(v) : ''; },
  sc: (id, v) => { nodes[id].checked = !!v; },
  gv: id => nodes[id].value, gc: id => nodes[id].checked,
  esc: s => String(s).replace(/[<>&"]/g, c => ({ '<': '&lt;', '>': '&gt;', '&': '&amp;', '"': '&quot;' }[c])),
  fmtUp: s => s + 's',
};
vm.createContext(context);
vm.runInContext(code, context);

// A stored address: the field stays blank, the hint names the host only.
context.calLoad({ source: 0, urlSet: true, urlHost: 'https://calendar.example.com', days: 7, pollSec: 600,
  showAllDay: false, showLocation: true });
assert.equal(nodes.calUrl.value, '');
assert.equal(nodes.calUrl.placeholder, '(unchanged)');
assert.match(nodes.calUrlHint.textContent, /^Set: https:\/\/calendar\.example\.com/);
assert.equal(nodes.calDays.value, '7');
assert.equal(nodes.calPollSec.value, '600');
assert.equal(nodes.calShowAllDay.checked, false);
assert.equal(nodes.calShowLocation.checked, true);
assert.equal(nodes.calIcsHint.style.display, '');
assert.equal(nodes.calHookHint.style.display, 'none');

// Saving without typing an address sends none: the device keeps its own.
let o = context.calCollect();
assert.ok(!('url' in o), 'a blank field sends no address');
assert.ok(!('urlClear' in o));
assert.equal(o.days, 7);
assert.equal(o.pollSec, 600);
assert.equal(o.showAllDay, false);

// A typed address is sent trimmed; the box clears.
nodes.calUrl.value = '  webcal://p01-caldav.example.com/published/2/abc  ';
o = context.calCollect();
assert.equal(o.url, 'webcal://p01-caldav.example.com/published/2/abc');
// Over the device's 512 characters: not sent, and the hint says so.
nodes.calUrl.value = 'https://calendar.example.com/' + 'a'.repeat(500);
o = context.calCollect();
assert.equal(o.url, undefined);
assert.match(nodes.calUrlHint.textContent, /^Too long \(512 characters at most\): not saved/);
nodes.calUrl.value = '';
nodes.calUrlClear.checked = true;
o = context.calCollect();
assert.equal(o.urlClear, true);

// Defaults, the webhook hint.
context.calLoad({ source: 1 });
assert.equal(nodes.calUrl.placeholder, 'https://...');
assert.equal(nodes.calUrlHint.textContent, 'No address set.');
assert.equal(nodes.calDays.value, '14');
assert.equal(nodes.calPollSec.value, '900');
assert.equal(nodes.calShowAllDay.checked, true);
assert.equal(nodes.calUrlClear.checked, false);
assert.equal(nodes.calHookHint.style.display, '');
assert.equal(nodes.calIcsHint.style.display, 'none');

// The status line, escaped.
assert.equal(context.calLine({ stage: 'ok', shown: 3, events: 412, http: 200, bytes: 182340, fetchMs: 6120, okAgo: 42 }),
  'ok, 3 shown, 412 events read, 178 KB in 6.1 s, updated 42s ago');
assert.equal(context.calLine({ stage: 'HTTP error', http: 404, error: true }), 'HTTP error, HTTP 404');
assert.equal(context.calLine({ stage: '<b>' }), '&lt;b&gt;');

// The tab, the mode, the carousel, the feature switch.
assert.match(html, /<button data-t="calendar">Calendar<\/button>/);
assert.match(html, /<option value="calendar">Calendar<\/option>/);
assert.match(html, /<input id="carouselCalendar" type="checkbox">/);
assert.match(html, /calendar:'calendar'/);
assert.match(html, /calendar:'carouselCalendar'/);
assert.match(html, /\['ticker','usage','radar','rain','calendar','ha'\]\.forEach/);
assert.match(html, /sc\('carouselCalendar',c\.carouselCalendar===true\)/);
assert.match(html, /if\(\$\('calendar'\)\)o\.calendar=calCollect\(\);/);

console.log('calendar web page tests passed');
