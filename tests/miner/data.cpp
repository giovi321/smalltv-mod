#include "features/miner/MinerData.h"
#include "features/miner/MinerBody.h"
#include <cassert>
#include <string>

struct Source {
  const std::string& wire;
  size_t pos;
  bool eof;
  int get() { return pos < wire.size() ? static_cast<unsigned char>(wire[pos++]) : -1; }
  bool closed() { return eof; }
};

static bool parse(const std::string& wire, int length, bool chunked, bool eof = true) {
  Source src{wire,0,eof};
  miner::Body<Source> body(src,length,chunked);
  miner::Reading r;
  return miner::decode(body,r) && body.finish() && r.th == 1;
}

static void testBody() {
  const std::string json = R"({"hashRate_10m":1000})";
  assert(parse(json,int(json.size()),false));
  assert(parse(json,-1,false));
  assert(!parse(json,-1,false,false));
  assert(!parse(json,int(json.size()+1),false));
  assert(!parse(json+"X",-1,false));
  assert(parse(json+std::string(6144-json.size(),' '),6144,false));
  assert(!parse(json+std::string(6145-json.size(),' '),-1,false));
  std::string wire;
  for (char c : json) wire += std::string("1\r\n")+c+"\r\n";
  wire += "0\r\n\r\n";
  assert(parse(wire,-1,true));
  for (size_t i=0;i<wire.size();++i) assert(!parse(wire.substr(0,i),-1,true));
  assert(!parse("G\r\n"+wire,-1,true));
  assert(!parse("1801\r\n"+wire,-1,true));
  assert(!parse("1\r\n{xx"+wire,-1,true));
  assert(parse("15;ext=x\r\n"+json+"\r\n0\r\n\r\n",-1,true));
}

int main() {
  testBody();
  using namespace miner;
  assert(localIP("192.168.1.100") && localIP("10.1.2.3") && localIP("172.31.1.1"));
  for (auto ip : {"", "127.0.0.1", "172.32.1.1", "192.168.1.255", "10.0.0.01", "10.1.2.3:80", "10.1.2.3/xx"})
    assert(!localIP(ip));
  char json[] = R"({"hashRate_10m":6309.53,"power":106.5,"vrTemp":55.06,"temp":58.88,"lastpingrtt":20.17,"sharesAccepted":240388,"sharesRejected":766,"totalFoundBlocks":5,"foundBlocks":1,"deviceModel":"NerdQAxe++"})";
  Reading r;
  assert(decode(json,r));
  assert(fabs(r.th-6.30953)<0.0001 && fabs(r.rejects-0.31764)<0.001);
  assert(r.blocks==5 && r.counter==1 && !strcmp(r.model,"NerdQAxe++"));
  Alert a;
  a.observe(r,true);
  assert(!a.pending);
  ++r.blocks;
  a.observe(r,true);
  assert(a.pending);
  a.pending=false;
  a.observe(r,true);
  assert(!a.pending);
  r.blocks=0;
  a.observe(r,true);
  assert(!a.pending);
  char empty[] = R"({"hashRate_10m":0,"sharesAccepted":0,"sharesRejected":0})";
  Reading e;
  assert(decode(empty,e) && isnan(e.rejects) && isnan(e.ping));
  // Synthetic Bitaxe SystemInfo using ESP-Miner's published AxeOS schema.
  char axe[] = R"({"ASICModel":"BM1370","hashRate_10m":1210,"temp":52,"vrTemp":49,"power":18,"responseTime":31.5,"sharesAccepted":99,"sharesRejected":1,"blockFound":7})";
  Reading bitaxe;
  assert(decode(axe,bitaxe) && !strcmp(bitaxe.model,"BM1370"));
  assert(fabs(bitaxe.th-1.21)<0.001 && bitaxe.ping==31.5 && bitaxe.rejects==1);
  assert(bitaxe.asic==52 && bitaxe.vrm==49 && bitaxe.watts==18);
  assert(bitaxe.counter==3 && bitaxe.blocks==7);
  a.observe(bitaxe,true);
  assert(!a.pending);
  ++bitaxe.blocks;
  a.observe(bitaxe,true);
  assert(a.pending);
  char minimal[] = R"({"hashRate_10m":1000})";
  Reading partial;
  assert(decode(minimal,partial) && isnan(partial.vrm) && isnan(partial.ping));
  assert(isnan(partial.rejects) && partial.counter==0);
  char broken[] = "{}";
  assert(!decode(broken,e));
}
