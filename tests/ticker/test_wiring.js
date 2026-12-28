// Checks on the sources for the ticker's price block (issue #204): the parts
// that only the device runs and test_heap.cpp cannot reach.
//
//   1. WebPortal.cpp writes "tickerError" from stocksProblem() (the ticker's
//      own text), and only in a build with the ticker.
//   2. main.cpp defines appModeCompiled() from the mode list kModes (the same
//      list activeMode() takes its fallback from), and the ticker asks it.
//   3. The page shows the ticker's problem in the "Live data" box, and keeps
//      showing the rows and "No tickers configured" as before.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const vm=require('node:vm');
const root=process.env.SRC_ROOT||'src';
const read=p=>fs.readFileSync(root+'/'+p,'utf8');
const portal=read('WebPortal.cpp'), main=read('main.cpp'), client=read('features/ticker/StockClient.cpp'),
      mode=read('features/ticker/TickerMode.cpp'), html=read('webui.html');
const fn=(text,head)=>{const i=text.indexOf(head);assert.ok(i>=0,'not found: '+head);
  const k=text.indexOf('\n}\n',i);assert.ok(k>i,'end of '+head);return text.slice(i,k)};

// 1. The status handler.
{
 const handler=fn(portal,'void handleStatus()');
 const at=handler.indexOf('d.tickerError');
 assert.ok(at>=0,'handleStatus sets d.tickerError');
 const before=handler.slice(0,at), after=handler.slice(at);
 assert.ok(before.lastIndexOf('#if WITH_TICKER')>before.lastIndexOf('#endif'),'d.tickerError is set inside #if WITH_TICKER');
 assert.ok(/d\.tickerError\s*=\s*[^;]*stocksProblem\(\)/.test(after),'d.tickerError comes from stocksProblem()');
 assert.ok(after.indexOf('writeStatusHead')<0||after.indexOf('d.tickerError')<after.indexOf('writeStatusHead'),'set before the head is written');
}

// 2. The mode list and the hook.
{
 const hook=fn(main,'bool appModeCompiled(uint8_t');
 assert.ok(/kModes\[i\]->modeConst\(\)\s*==\s*mode/.test(hook)||/modeConst\(\)\s*==\s*mode/.test(hook),'appModeCompiled compares modeConst() with the mode');
 assert.ok(/for \(size_t i = 0; i < kModeCount; i\+\+\)/.test(hook),'appModeCompiled walks kModes');
 const active=fn(main,'static DisplayMode* activeMode(');
 assert.ok(/kModeCount \? kModes\[0\] : nullptr/.test(active),'activeMode still falls back to the first compiled mode');
 assert.ok(/extern bool appModeCompiled\(uint8_t\s*\w*\)/.test(client),'StockClient.cpp declares the hook');
 assert.ok(/appModeCompiled\(/.test(fn(client,'static bool stocksWanted(')),'the want-test asks the hook');
 // The carousel with no page ticked: main.cpp's hook says whether any compiled-in
 // mode is ticked, with the same carouselHas() that the rotation (Carousel.h) uses.
 const pages=fn(main,'bool appCarouselHasPage(const Settings&');
 assert.ok(/for \(size_t i = 0; i < kModeCount; i\+\+\)/.test(pages),'appCarouselHasPage walks kModes');
 assert.ok(/if \(smalltv::carouselHas\(s, kModes\[i\]\)\) return true;/.test(pages)&&/return false;/.test(pages),'appCarouselHasPage asks carouselHas()');
 assert.ok(/extern bool appCarouselHasPage\(const Settings&\s*\w*\)/.test(client),'StockClient.cpp declares the second hook');
 assert.ok(/s\.carouselTicker\s*\|\|\s*!appCarouselHasPage\(s\)/.test(fn(client,'static bool stocksWanted(')),'the want-test counts a carousel with no page ticked');
 // The block is taken in stocksInit() and in the retry at the service tick, nowhere else.
 const takes=[...client.matchAll(/new \(std::nothrow\)/g)].length;
 assert.equal(takes,1,'one place takes the block');
 assert.ok(/new \(std::nothrow\) StockData\[MAX_SYMBOLS\]/.test(fn(client,'static bool stocksTake(')),'it is taken in stocksTake()');
 for (const head of ['bool stocksService(','void stocksService(','static bool stepSymbol(','static bool fetchUrl(']) {
   if (client.indexOf(head)<0) continue;
   assert.ok(!/stocksTake\(|stocksInit\(/.test(fn(client,head)),head+' does not take the block');
 }
 assert.ok(/stocksProblem\(\)/.test(fn(mode,'void TickerMode::service(')),'the service tick looks at the problem and retries');
}

// 3. The page.
{
 const i=html.indexOf("var tb=$('tickBox');"), k=html.indexOf('No tickers configured',i);
 assert.ok(i>=0&&k>i,'ticker box code');
 const code=html.slice(i,html.indexOf('\n',k));
 const run=s=>{const tb={innerHTML:''};
  const ctx={$:id=>id==='tickBox'?tb:null,s};vm.createContext(ctx);vm.runInContext(code,ctx);return tb.innerHTML};
 assert.match(run({tickers:[],tickerError:'ticker: no memory'}),/ticker: no memory/);
 assert.doesNotMatch(run({tickers:[],tickerError:'ticker: no memory'}),/No tickers configured/);
 assert.match(run({tickers:[]}),/No tickers configured/);
 assert.match(run({}),/No tickers configured/);
 const rows=run({tickers:[{symbol:'SYM-0',valid:true,price:12.5}],tickerError:'ticker: no memory'});
 assert.match(rows,/SYM-0/);
}
// 4. The parsers keep only the documents in their frame while the body is read
// (#144): the filter is built and the result applied in noinline helpers, so
// neither sits on the loop stack under the TLS read.
for (const [fn,base] of [['parseWebhook','webhook'],['parseYahoo','yahoo'],
                         ['parseCash','cash']]) {
 for (const h of [base+'Filter',base+'Apply'])
  assert.match(client,new RegExp('__attribute__\\(\\(noinline\\)\\) static \\w+ '+h+'\\('),h+' is noinline');
 const i=client.indexOf('static bool '+fn+'(');
 assert.ok(i>=0,fn+' found');
 const body=client.slice(i,client.indexOf('\n}\n',i));
 assert.ok(body.includes(base+'Filter(filter);')&&body.includes('return '+base+'Apply(s, d, doc);'),fn+' calls its helpers');
 assert.ok(body.split('\n').length<=10,fn+' holds nothing but the parse');
}
// Dashboard is opt-in and uses the same boolean list for load and save.
assert.match(html, /id="dashboard" type="checkbox"/);
assert.match(html, /var T_BOOL=\[[^\]]*'dashboard'/);
assert.ok(html.includes('T_BOOL.forEach(function(k){sc(k,t[k])})'));
assert.ok(html.includes('T_BOOL.forEach(function(k){t[k]=gc(k)})'));
assert.ok(mode.includes('s.ticker.dashboard ? dashboardPages(n) : n'));
// Exercise the page arithmetic from the display code, including a partial last page.
const rows = Number(mode.match(/DASHBOARD_ROWS = (\d+);/)[1]);
const page = name => {
 const body = fn(mode, 'static uint8_t '+name+'(');
 const expr = body.match(/return ([^;]+);/)[1].replace('(uint8_t)', '');
 return vars => Math.trunc(vm.runInNewContext(expr, {DASHBOARD_ROWS:rows, ...vars}));
};
const pages = page('dashboardPages'), end = page('dashboardEnd');
assert.equal(rows, 6);
for (let n=0; n<=8; ++n) {
 assert.equal(pages({n}), Math.ceil(n/6));
 const seen=[];
 for (let i=0;i<pages({n});++i) {
  const first=i*rows, last=end({first,count:n});
  assert.ok(last<=n && last-first<=rows);
  for(let j=first;j<last;++j) seen.push(j);
 }
 assert.deepEqual(seen,Array.from({length:n},(_,i)=>i));
}
assert.ok(mode.includes('stockDisplayChange(d, s.ticker, chg, pct)'));
console.log('ticker wiring: all passed');
