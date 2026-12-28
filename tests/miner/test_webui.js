const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const html = fs.readFileSync('src/webui.html','utf8');
const js = html.split('<script>')[1].split('</script>')[0];
new vm.Script(js);
const valid = vm.runInNewContext(js.slice(js.indexOf('function minerAddress('),js.indexOf('function saveAll('))+';minerAddress');
for(const ip of ['192.168.1.100','10.0.1.1','172.16.0.1','172.31.254.254']) assert.ok(valid(ip));
for(const ip of ['','192.168.001.1','172.32.1.1','10.0.0.0','192.168.1.255','127.0.0.1','10.0.1.2:80','http://10.0.0.1','10.1.1.256']) assert.ok(!valid(ip));
for (const key of ['minerIP','minerPoll','minerAlerts','carouselMiner']) {
  assert.equal(html.split('id="'+key+'"').length,2);
  assert.ok(js.includes('c.'+key));
}
const main=fs.readFileSync('src/main.cpp','utf8');
assert.match(main,/&g_tickerMode,[\s\S]*&g_minerMode,[\s\S]*&g_rainMode,/);
assert.match(fs.readFileSync("src/Carousel.h","utf8"),/case MODE_MINER: return s.carouselMiner;/);
console.log('Miner web UI and carousel checks passed');
