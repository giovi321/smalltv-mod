// Package fonts (STF, spec 2, #31): the checks at load, the glyph rows the
// renderer reads, and a text drawn through the firmware's renderer compared
// pixel by pixel with what the glyph bitmaps say.
#include "ThemePackage.h"
#include <cassert>
#include <cstring>
#include <iostream>
using namespace smalltv;
struct Memory : Source {
  std::string data;unsigned reads=0,pauses=0;
  uint32_t size() const override {return data.size();}
  void pause() override {++pauses;}
  bool read(uint32_t offset,void* dest,size_t count) override {
    ++reads;
    if(offset>data.size()||count>data.size()-offset) return false;
    memcpy(dest,data.data()+offset,count);return true;
  }
};
struct Pixels : Display {
  uint16_t data[240*240]{};
  uint8_t glyphColumn(uint8_t,uint8_t) const override {return 0;}
  void row(int x,int y,const uint16_t* p,int n) override {assert(x>=0&&y>=0&&x+n<=240&&y<240);for(int i=0;i<n;++i)data[y*240+x+i]=p[i];}
};
static void u16(std::string& s,unsigned n) {s+=char(n);s+=char(n>>8);}
static void u32(std::string& s,unsigned n) {u16(s,n);u16(s,n>>16);}
static void entry(std::string& s,const std::string& path,const std::string& data) {u16(s,path.size());u32(s,data.size());s+=path;s+=data;}
static std::string package(const std::string& json,const std::string& fontPath,const std::string& font) {
  std::string s="STH1";u16(s,font.empty()?1:2);u16(s,0);
  entry(s,"theme.json",json);
  if(!font.empty()) entry(s,fontPath,font);
  return s;
}
static std::string manifest(int spec,const std::string& layers) {
  return "{\"spec\":"+std::to_string(spec)+",\"theme\":{\"id\":\"font\",\"name\":\"Font\",\"author\":\"Me\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":["+layers+"]}";
}
static void record(std::string& s,unsigned offset,unsigned advance,unsigned left,unsigned top,unsigned width,unsigned height) {
  u16(s,offset);s+=char(advance);s+=char(left);s+=char(top);s+=char(width);s+=char(height);s+='\0';
}
// Line height 8, baseline 6, code points 'A' to 'C', fallback 'A':
// 'A' has a 3x2 bitmap at (1, 2) in an advance of 4, 'B' has no glyph and
// 'C' is a space 2 pixels wide. The coverage of 'A', 0-15 per pixel:
static const uint8_t inkA[2][3]={{15,8,0},{3,15,15}};
static std::string font() {
  std::string s="STF1";s+=char(8);s+=char(6);s+='A';s+=char(3);s+='A';s.append(3,'\0');
  record(s,0,4,1,2,3,2);
  record(s,0,0,0,0,0,0);
  record(s,0,2,0,0,0,0);
  s+=char(0xf8);s+='\0';s+=char(0x3f);s+=char(0xf0);
  return s;
}
// The largest font the format allows: 95 glyphs, a line of 96, and as much
// bitmap as fits in 65,535 bytes, every glyph of odd width, so the check
// reads every byte for its padding nibble.
static std::string largestFont() {
  std::string s="STF1";s+=char(96);s+=char(80);s+=' ';s+=char(95);s+='?';s.append(3,'\0');
  for(unsigned i=0;i<95;++i) record(s,i*688,120,0,0,15,86);   // 8 bytes x 86 rows
  s.append(95*688,char(0xf0));
  return s;
}
static const std::string textLayer=R"({"id":"t","type":"text","x":10,"y":20,"value":"ABC","font":"test","color":"#ffffff"})";
// The expected result of blending white over `below` with coverage c/15.
static uint16_t over(uint16_t below,unsigned c) {
  const unsigned a=c*17,b=255-a;
  return (((31*a+(below>>11)*b+127)/255)<<11)|(((63*a+((below>>5)&63)*b+127)/255)<<5)|((31*a+(below&31)*b+127)/255);
}
static bool loads(const std::string& stf,std::string& error) {
  Memory source;source.data=package(manifest(2,textLayer),"fonts/test.stf",stf);
  Package p(source);Theme t;
  return p.load(t,error);
}
static void testLoad() {
  Memory source;source.data=package(manifest(2,textLayer),"fonts/test.stf",font());
  Package p(source);Theme t;std::string error;
  assert(p.load(t,error));
  assert(t.fonts.size()==1&&t.fonts[0].name=="test"&&t.fonts[0].first=='A'&&t.fonts[0].fallback=='A');
  assert(t.fonts[0].advances.size()==3&&t.fonts[0].advances[0]==4&&t.fonts[0].advances[1]==0&&t.fonts[0].advances[2]==2);
  assert(t.layers[0].font==1&&t.layers[0].size==8);
  // Missing glyphs and bytes outside the font fall back to 'A', also the
  // code points just before and just after it.
  assert(t.fonts[0].glyph('B')=='A'&&t.fonts[0].glyph('z')=='A'&&t.fonts[0].glyph(200)=='A'&&t.fonts[0].glyph('C')=='C');
  assert(t.fonts[0].glyph('@')=='A'&&t.fonts[0].glyph('D')=='A');
  assert(t.fonts[0].advance('B')==4&&t.fonts[0].advance('C')==2&&t.fonts[0].advance('D')==4);
  AssetHandle h=p.resolve("fonts/test.stf");assert(h!=InvalidAsset);
  uint8_t coverage[240];int left=-1,width=-1;
  assert(p.glyphRow(h,'A',2,coverage,left,width)&&left==1&&width==3&&coverage[0]==255&&coverage[1]==8*17&&coverage[2]==0);
  assert(p.glyphRow(h,'A',3,coverage,left,width)&&width==3&&coverage[0]==3*17&&coverage[1]==255&&coverage[2]==255);
  assert(p.glyphRow(h,'A',1,coverage,left,width)&&width==0);
  assert(p.glyphRow(h,'C',4,coverage,left,width)&&width==0);
  assert(!p.glyphRow(h,'D',2,coverage,left,width)&&!p.glyphRow(h,'@',2,coverage,left,width));
  // A font is no image, and an image no font.
  uint16_t colors[1];uint8_t alpha[1];
  assert(!p.row(h,0,0,1,colors,alpha));
  assert(!p.glyphRow(p.resolve("theme.json"),'A',2,coverage,left,width));
  // A fallback other than the first code point: 'B' takes the space's place.
  std::string spaceFallback=font();spaceFallback[8]='C';
  source.data=package(manifest(2,textLayer),"fonts/test.stf",spaceFallback);
  Package other(source);Theme t3;
  assert(other.load(t3,error)&&t3.fonts[0].fallback=='C'&&t3.fonts[0].glyph('B')=='C'&&t3.fonts[0].advance('B')==2);
  Engine e3;e3.setTheme(t3,0);e3.update(0,nullptr);
  assert(e3.states()[0].bounds.w==4+2+2);
  // Two layers, one font: read once, both get its line height.
  source.data=package(manifest(2,textLayer+","+R"({"id":"u","type":"text","x":0,"y":0,"value":"A","font":"test","color":"#ffffff"})"),"fonts/test.stf",font());
  Package two(source);Theme t2;
  assert(two.load(t2,error)&&t2.fonts.size()==1&&t2.layers[1].font==1&&t2.layers[1].size==8);
}
static void testRejected() {
  std::string error;
  assert(loads(font(),error));
  // Every byte of the font that a check covers, changed to a wrong value.
  struct Change {size_t at;char value;} changes[]={
    {0,'X'},{3,'2'},
    {4,5},{4,97},{5,0},{5,9},{6,31},{7,0},{7,char(63)},{8,'@'},{8,'B'},{8,'D'},{9,1},{11,1},
    {12+0,1},{12+2,0},{12+2,3},{12+2,121},{12+3,2},{12+4,7},{12+5,4},{12+6,7},{12+7,1},
    {20+0,1},{20+3,1},{20+5,1},{20+7,1},
    {28+0,1},{28+2,121},{28+3,1},{28+4,1},
    {37,1},{39,1},
  };
  for(const Change& c:changes) {
    std::string bad=font();bad[c.at]=c.value;
    if(loads(bad,error)) {std::cerr<<"accepted a change at byte "<<c.at<<"\n";assert(false);}
  }
  // Truncated anywhere, or with a byte too many.
  for(size_t n=0;n<font().size();++n) assert(!loads(font().substr(0,n),error));
  assert(!loads(font()+'\0',error));
  // Code points stop at 126, even in an otherwise well-formed font.
  std::string past="STF1";past+=char(8);past+=char(6);past+='~';past+=char(2);past+='~';past.append(3,'\0');
  record(past,0,1,0,0,0,0);record(past,0,0,0,0,0,0);
  assert(!loads(past,error));
  past[7]=1;past.resize(20);assert(loads(past,error));
  // A font that falls back to a glyph without ink, a space, is fine.
  std::string spaceFallback=font();spaceFallback[8]='C';assert(loads(spaceFallback,error));
  // A baseline of 0 or below the line box gets its own message (#31 review).
  for(char baseline:{char(0),char(9),char(255)}) {
    std::string bad=font();bad[5]=baseline;
    assert(!loads(bad,error)&&error=="fonts/test.stf: font baseline must be 1 to the line height");
  }
  std::string one=font();one[5]=1;assert(loads(one,error));
  one[5]=8;assert(loads(one,error));
  // The bitmaps take at most 65,535 bytes, as far as a record's offset
  // reaches: 11 glyphs of 120x96 pixels, then one of 58x75 or 64x68.
  for(unsigned last:{58u*256+75,64u*256+68}) {
    std::string big="STF1";big+=char(96);big+=char(80);big+='A';big+=char(12);big+='A';big.append(3,'\0');
    unsigned at=0;
    for(int i=0;i<12;++i) {
      const unsigned width=i<11?120:last>>8,rows=i<11?96:last&255;
      record(big,at,120,0,0,width,rows);at+=width/2*rows;
    }
    big.append(at,char(0xff));
    assert(loads(big,error)==(at==65535));
  }
  // A font path must be fonts/<name>.stf.
  Memory source;source.data=package(manifest(2,textLayer),"fonts/.stf",font());
  Package p(source);Theme t;assert(!p.load(t,error));
  source.data=package(manifest(2,textLayer),"other/test.stf",font());assert(!p.load(t,error));
}
// 'A' 1 pixel further left than in font(), and 'Q', 16 code points on: a
// 1x1 bitmap at (2, 5) in an advance of 3, of coverage 10.
static std::string fontAQ() {
  std::string s="STF1";s+=char(8);s+=char(6);s+='A';s+=char(17);s+='A';s.append(3,'\0');
  record(s,0,4,0,2,3,2);
  for(int i=1;i<16;++i) record(s,0,0,0,0,0,0);
  record(s,4,3,2,5,1,1);
  s+=char(0xf8);s+='\0';s+=char(0x3f);s+=char(0xf0);s+=char(0xa0);
  return s;
}
// glyphRow() keeps the records it read, by code point modulo 16 and font:
// 'A' and 'Q' share a slot, and two fonts each have their own 'A'.
static void testGlyphCache() {
  std::string s="STH1";u16(s,3);u16(s,0);
  entry(s,"theme.json",manifest(2,textLayer+","+R"({"id":"u","type":"text","x":0,"y":40,"value":"AQ","font":"aq","color":"#ffffff"})"));
  entry(s,"fonts/test.stf",font());
  entry(s,"fonts/aq.stf",fontAQ());
  Memory source;source.data=s;
  Package p(source);Theme t;std::string error;
  assert(p.load(t,error));
  const AssetHandle test=p.resolve("fonts/test.stf"),aq=p.resolve("fonts/aq.stf");
  uint8_t coverage[240];int left=-1,width=-1;
  for(int round=0;round<2;++round) {
    assert(p.glyphRow(aq,'Q',5,coverage,left,width)&&left==2&&width==1&&coverage[0]==170);
    assert(p.glyphRow(aq,'A',2,coverage,left,width)&&left==0&&width==3&&coverage[0]==255&&coverage[1]==8*17);
    assert(p.glyphRow(test,'A',3,coverage,left,width)&&left==1&&width==3&&coverage[0]==3*17);
    assert(p.glyphRow(aq,'Q',4,coverage,left,width)&&left==2&&width==0);
  }
  // A record is read once, then only the rows' bitmaps are ('Q' took the
  // slot of 'A' last).
  source.reads=0;
  assert(p.glyphRow(test,'A',2,coverage,left,width)&&width==3&&source.reads==2);
  assert(p.glyphRow(test,'A',3,coverage,left,width)&&width==3&&source.reads==3);
  assert(p.glyphRow(test,'C',2,coverage,left,width)&&width==0&&source.reads==4);
  assert(p.glyphRow(test,'C',3,coverage,left,width)&&width==0&&source.reads==4);
  // Drawn together, each layer still shows its own font.
  Engine e;e.setTheme(t,0);Pixels d;
  assert(render(e,e.update(0,nullptr),p,d));
  assert(d.data[22*240+11]==0xffff&&d.data[22*240+10]==0);
  assert(d.data[42*240+0]==0xffff&&d.data[45*240+6]==over(0,10));
}
// Every single-byte change the checks let through must still draw inside
// the text's own rectangle, and no change may crash a load or a draw.
static void testMutations() {
  const std::string valid=font();
  for(size_t at=0;at<valid.size();++at) {
    for(int value:{0,1,2,7,8,15,16,65,66,67,96,120,127,128,200,255}) {
      std::string changed=valid;changed[at]=char(value);
      Memory source;source.data=package(manifest(2,textLayer),"fonts/test.stf",changed);
      Package p(source);Theme t;std::string error;
      if(!p.load(t,error)) continue;
      Engine e;e.setTheme(t,0);Pixels d;
      assert(render(e,e.update(0,nullptr),p,d));
      const Rect b=e.states()[0].bounds;
      for(int y=0;y<240;++y) for(int x=0;x<240;++x)
        if(d.data[y*240+x]) assert(x>=b.x&&x<b.x+b.w&&y>=b.y&&y<b.y+b.h);
    }
  }
}
static void testRender() {
  // A red rectangle under the text: coverage blends over it.
  const std::string below=R"({"id":"r","type":"shape","shape":"rectangle","x":14,"y":20,"width":20,"height":8,"fill":"#ff0000"})";
  Memory source;source.data=package(manifest(2,below+","+textLayer),"fonts/test.stf",font());
  Package p(source);Theme t;std::string error;
  assert(p.load(t,error));
  Engine e;e.setTheme(t,0);Pixels d;
  assert(render(e,e.update(0,nullptr),p,d));
  // "ABC" is 'A', 'A' (for the missing 'B') and a space: 4 + 4 + 2 pixels.
  assert(e.states()[1].bounds.x==10&&e.states()[1].bounds.y==20&&e.states()[1].bounds.w==10&&e.states()[1].bounds.h==8);
  uint16_t expected[240*240]{};
  for(int y=20;y<28;++y) for(int x=14;x<34;++x) expected[y*240+x]=0xf800;
  for(int pen:{10,14}) for(int row=0;row<2;++row) for(int col=0;col<3;++col) {
    uint16_t& px=expected[(20+2+row)*240+pen+1+col];
    px=over(px,inkA[row][col]);
  }
  for(int i=0;i<240*240;++i) if(d.data[i]!=expected[i]) {
    std::cerr<<"pixel "<<i%240<<","<<i/240<<": "<<d.data[i]<<" expected "<<expected[i]<<"\n";assert(false);
  }
  // A dirty rectangle that cuts through the text redraws the same pixels.
  Pixels part;
  assert(render(e,{Rect(12,22,3,1)},p,part));
  for(int x=12;x<15;++x) assert(part.data[22*240+x]==expected[22*240+x]);
  // Centred, the line height counts like a built-in font's size.
  source.data=package(manifest(2,R"({"id":"t","type":"text","x":100,"y":100,"anchor":"center","value":"AC","font":"test","color":"#ffffff"})"),"fonts/test.stf",font());
  Package centred(source);
  assert(centred.load(t,error));
  Engine c;c.setTheme(t,0);c.update(0,nullptr);
  assert(c.states()[0].bounds.x==97&&c.states()[0].bounds.y==96&&c.states()[0].bounds.w==6&&c.states()[0].bounds.h==8);
  // A scrolling text in a 3-pixel viewport shows its glyphs moving left.
  source.data=package(manifest(2,R"({"id":"t","type":"text","x":0,"y":0,"value":"AA","font":"test","color":"#ffffff","scroll":{"width":3,"speed":10,"pause":0,"mode":"loop","gap":2}})"),"fonts/test.stf",font());
  Package scrolling(source);
  assert(scrolling.load(t,error));
  Engine s;s.setTheme(t,0);Pixels sd;
  assert(render(s,s.update(0,nullptr),scrolling,sd));
  assert(sd.data[2*240+0]==0&&sd.data[2*240+1]==0xffff&&sd.data[2*240+2]==over(0,8));
  assert(render(s,s.update(100,nullptr),scrolling,sd));   // 1 pixel on
  assert(sd.data[2*240+0]==0xffff&&sd.data[2*240+1]==over(0,8)&&sd.data[2*240+2]==0);
  // A viewport wider than one cycle (8 + a gap of 2) shows the next copy.
  source.data=package(manifest(2,R"({"id":"t","type":"text","x":0,"y":0,"value":"AA","font":"test","color":"#ffffff","scroll":{"width":12,"speed":10,"pause":0,"mode":"loop","gap":2}})"),"fonts/test.stf",font());
  Package wide(source);
  assert(wide.load(t,error));
  Engine w;w.setTheme(t,0);Pixels wd;
  assert(render(w,w.update(0,nullptr),wide,wd));
  assert(wd.data[2*240+9]==0&&wd.data[2*240+10]==0&&wd.data[2*240+11]==0xffff);
}
static void testManifest() {
  Theme t;std::string error;
  // Spec 1 has no package fonts, neither in the manifest nor in the package.
  assert(!parseTheme(manifest(1,textLayer),t,error)&&error=="layers[0].font: needs \"spec\": 2");
  Memory source;source.data=package(manifest(1,R"({"id":"t","type":"text","x":0,"y":0,"value":"A","size":8,"color":"#ffffff"})"),"fonts/test.stf",font());
  Package p(source);
  assert(!p.load(t,error)&&error=="fonts/test.stf: font needs \"spec\": 2");
  source.data=package(manifest(2,R"({"id":"t","type":"text","x":0,"y":0,"value":"A","font":"nope","color":"#ffffff"})"),"fonts/test.stf",font());
  assert(!p.load(t,error)&&error=="layers[0].font: missing font: fonts/nope.stf");
  // The font sets the size, so the layer neither declares nor binds one.
  assert(!parseTheme(manifest(2,R"({"id":"t","type":"text","x":0,"y":0,"value":"A","font":"a","size":8,"color":"#ffffff"})"),t,error)&&
         error=="layers[0].size: not allowed with a font, which sets the size");
  assert(!parseTheme(manifest(2,R"({"id":"t","type":"text","x":0,"y":0,"value":"A","font":"a/b","color":"#ffffff"})"),t,error)&&
         error=="layers[0].font: use ASCII letters, digits, '-' or '_'");
  std::string bound=manifest(2,R"({"id":"t","type":"text","x":0,"y":0,"value":"A","font":"a","color":"#ffffff","bind":{"size":{"source":"s.v","input":[0,1],"output":[8,9]}}})");
  bound.insert(bound.size()-1,R"(,"data":[{"id":"s","url":"http://example.com/","interval":60,"fields":[{"id":"v","path":"v"}]}])");
  assert(!parseTheme(bound,t,error));
  // At most four fonts; layers share one by name.
  std::string layers;
  for(int i=0;i<5;++i) layers+=std::string(i?",":"")+R"({"id":"t)"+std::to_string(i)+R"(","type":"text","x":0,"y":0,"value":"A","font":"f)"+std::to_string(i%(i==4?5:4))+R"(","color":"#ffffff"})";
  assert(!parseTheme(manifest(2,layers),t,error)&&error=="layers[4].font: expected at most 4 fonts per theme");
  layers.replace(layers.rfind("f4"),2,"f1");
  assert(parseTheme(manifest(2,layers),t,error)&&t.fonts.size()==4&&t.layers[4].font==2);
}
// The watchdog rule (CONTRIBUTING, #69 review): the largest font the format
// allows is read in 64-byte pieces with a pause after every glyph, and a
// package carries at most as many fonts as a manifest can use.
static void testWatchdog() {
  std::string error;
  auto count=[&](const std::string& stf,unsigned& reads,unsigned& pauses){
    Memory source;source.data=package(manifest(2,textLayer),"fonts/test.stf",stf);
    Package p(source);Theme t;
    assert(p.load(t,error));
    reads=source.reads;pauses=source.pauses;
  };
  unsigned smallReads,smallPauses,reads,pauses;
  count(font(),smallReads,smallPauses);
  count(largestFont(),reads,pauses);
  // 65,360 bytes of bitmaps are 1,022 windows, 760 bytes of records 12, read
  // once to check and once for the advances; one read per record or per
  // glyph row would be several thousand. A pause follows every glyph but the
  // first: 94 of them.
  if(reads-smallReads>1060||pauses<94) std::cerr<<"largest font: "<<reads-smallReads<<" more reads, "<<pauses<<" pauses\n";
  assert(reads-smallReads>=1022&&reads-smallReads<=1060&&pauses>=94);
  // A fifth .stf is refused before it is read, whatever the manifest uses.
  auto fonts=[&](int n){
    std::string s="STH1";u16(s,n+1);u16(s,0);
    entry(s,"theme.json",manifest(2,R"({"id":"t","type":"text","x":0,"y":0,"value":"A","size":8,"color":"#ffffff"})"));
    for(int i=0;i<n;++i) entry(s,"fonts/f"+std::to_string(i)+".stf",font());
    return s;
  };
  Memory source;Package p(source);Theme t;
  source.data=fonts(4);assert(p.load(t,error));
  const unsigned fourReads=source.reads;
  source.reads=0;source.data=fonts(5);
  assert(!p.load(t,error)&&error=="fonts/f4.stf: more than 4 fonts in the package, the most a theme can use");
  assert(source.reads<fourReads);
}
// The renderer's coverage row holds MaxGlyphWidth bytes (no glyph is wider:
// the load check keeps ink within an advance of at most 120). A record that
// changed after the load, in storage, must still not write past it.
static void testWideGlyphIsRefused() {
  assert(MaxGlyphWidth==120);
  Memory source;source.data=package(manifest(2,textLayer),"fonts/test.stf",font());
  Package p(source);Theme t;std::string error;
  assert(p.load(t,error));
  AssetHandle h=p.resolve("fonts/test.stf");assert(h!=InvalidAsset);
  const size_t at=source.data.find("STF1")+12;   // the record of 'A', its width at +5
  assert(source.data[at+5]==3);
  source.data[at+5]=char(200);
  source.data.append(300,'x');   // readable bytes after the font, so only the width check can refuse
  uint8_t coverage[240+8];
  memset(coverage,0x5a,sizeof coverage);
  int left=-1,width=-1;
  assert(!p.glyphRow(h,'A',2,coverage,left,width));
  for(size_t i=0;i<sizeof coverage;++i) assert(coverage[i]==0x5a);   // nothing was written
  // The widest glyph the check allows still works: ink of 120 in an advance of 120.
  std::string wide="STF1";wide+=char(8);wide+=char(6);wide+='A';wide+=char(1);wide+='A';wide.append(3,'\0');
  record(wide,0,120,0,0,120,1);
  wide.append(60,char(0xf0));   // 120 pixels: coverage 15, 0, 15, 0, ...
  Memory wideSource;wideSource.data=package(manifest(2,textLayer),"fonts/test.stf",wide);
  Package q(wideSource);Theme t2;
  assert(q.load(t2,error));
  uint8_t exact[MaxGlyphWidth+8];
  memset(exact,0x5a,sizeof exact);
  assert(q.glyphRow(q.resolve("fonts/test.stf"),'A',0,exact,left,width)&&left==0&&width==120);
  for(int i=0;i<120;++i) assert(exact[i]==(i%2?0:255));
  for(size_t i=MaxGlyphWidth;i<sizeof exact;++i) assert(exact[i]==0x5a);
}
// The index keeps one record per run of frames and one per font; a font
// keeps its first code point and glyph count in the record (no read when a
// glyph is asked for). Fonts between and after frames of one folder, every
// file still reads its own bytes.
static std::string image(unsigned colour) {
  std::string s="STI1";u16(s,1);u16(s,1);s+='\0';s.append(3,'\0');u16(s,colour);
  return s;
}
static void testFontsAmongFrames() {
  std::string s="STH1";u16(s,9);u16(s,0);
  entry(s,"theme.json",manifest(2,textLayer+","+R"({"id":"u","type":"text","x":0,"y":40,"value":"AQ","font":"aq","color":"#ffffff"})"));
  entry(s,"big/258.png.sti",image(3000));   // frame number 258: low byte 2, high byte 1
  entry(s,"anim/000.png.sti",image(1000));
  entry(s,"anim/001.png.sti",image(1001));
  entry(s,"fonts/test.stf",font());
  entry(s,"anim/002.png.sti",image(1002));
  entry(s,"fonts/aq.stf",fontAQ());
  entry(s,"anim/003.png.sti",image(1003));
  entry(s,"other.png.sti",image(2000));
  Memory source;source.data=s;
  Package p(source);Theme t;std::string error;
  assert(p.load(t,error)&&t.fonts.size()==2);
  assert(t.fonts[0].first=='A'&&t.fonts[0].advances.size()==3&&t.fonts[1].first=='A'&&t.fonts[1].advances.size()==17);
  uint16_t colour[1];uint8_t alpha[1],coverage[240];int left,width;
  const unsigned ids[]={1000,1001,1002,1003};
  for(unsigned n=0;n<4;++n) {
    const AssetHandle h=p.resolve("anim/00"+std::to_string(n)+".png.sti");
    assert(h!=InvalidAsset&&p.row(h,0,0,1,colour,alpha)&&colour[0]==ids[n]);
    assert(!p.glyphRow(h,'A',2,coverage,left,width));   // an image is no font
  }
  // A run's number fields must not read as a font's range: frame 258 and
  // the 1x1 image after the fonts (width 1, height 1) answer no glyph.
  const AssetHandle big=p.resolve("big/258.png.sti"),other=p.resolve("other.png.sti");
  assert(big!=InvalidAsset&&other!=InvalidAsset);
  assert(!p.glyphRow(big,2,0,coverage,left,width)&&!p.glyphRow(other,1,0,coverage,left,width));
  assert(p.row(big,0,0,1,colour,alpha)&&colour[0]==3000&&p.row(other,0,0,1,colour,alpha)&&colour[0]==2000);
  assert(p.resolve("anim/004.png.sti")==InvalidAsset&&p.resolve("anim/00.png.sti")==InvalidAsset);
  const AssetHandle test=p.resolve("fonts/test.stf"),aq=p.resolve("fonts/aq.stf");
  assert(test!=InvalidAsset&&aq!=InvalidAsset&&test!=aq&&p.resolve("fonts/none.stf")==InvalidAsset);
  assert(p.glyphRow(test,'A',2,coverage,left,width)&&left==1&&width==3&&coverage[0]==255);
  assert(p.glyphRow(aq,'Q',5,coverage,left,width)&&left==2&&width==1&&coverage[0]==170);
  assert(!p.glyphRow(test,'Q',5,coverage,left,width)&&!p.glyphRow(aq,'@',5,coverage,left,width));
  assert(!p.row(test,0,0,1,colour,alpha)&&!p.row(aq,0,0,1,colour,alpha));
  // The same files under a spec 1 manifest without layers: the first font
  // (not an image, not the last file) is named.
  std::string old="STH1";u16(old,8);u16(old,0);
  entry(old,"theme.json",manifest(1,""));
  entry(old,"anim/000.png.sti",image(1000));
  entry(old,"anim/001.png.sti",image(1001));
  entry(old,"fonts/test.stf",font());
  entry(old,"anim/002.png.sti",image(1002));
  entry(old,"fonts/aq.stf",fontAQ());
  entry(old,"anim/003.png.sti",image(1003));
  entry(old,"other.png.sti",image(2000));
  source.data=old;
  Package one(source);Theme t1;
  assert(!one.load(t1,error)&&error=="fonts/test.stf: font needs \"spec\": 2");
}
// The record holds the first code point and the glyph count in one byte
// each. What checkFont() lets through is code points 32 to 126, so both fit
// (at most 95 glyphs); anything else is refused, with the font's name.
static void testFontRange() {
  std::string error;
  Memory source;source.data=package(manifest(2,textLayer),"fonts/test.stf",largestFont());
  Package p(source);Theme t;
  assert(p.load(t,error));
  const AssetHandle h=p.resolve("fonts/test.stf");
  uint8_t coverage[240];int left,width;
  assert(h!=InvalidAsset&&t.fonts[0].first==' '&&t.fonts[0].advances.size()==95);
  assert(p.glyphRow(h,' ',0,coverage,left,width)&&width==15);
  assert(p.glyphRow(h,'~',85,coverage,left,width)&&width==15);
  assert(!p.glyphRow(h,31,0,coverage,left,width)&&!p.glyphRow(h,127,0,coverage,left,width));
  // 96 glyphs from 32, or a first code point of 127 or more, or none.
  for(const auto& c:{std::make_pair(32,96),std::make_pair(127,1),std::make_pair(200,1),std::make_pair(255,1),std::make_pair(126,2),std::make_pair(32,0),std::make_pair(31,1)}) {
    std::string f="STF1";f+=char(8);f+=char(6);f+=char(c.first);f+=char(c.second);f+=char(c.first);f.append(3,'\0');
    for(int i=0;i<c.second;++i) record(f,0,2,0,0,0,0);
    assert(!loads(f,error));
  }
}
// Dense advances and one 4-bit pixel per sparse record. Include the
// Cyrillic range used by the date names, then keys up to the last available slot.
static std::string sparseFont(unsigned count) {
  std::string f="STF2";
  f+=char(8); f+=char(6); f+=' '; f+=char(95); f+='?'; f+=char(count); f.append(2,0);
  for(unsigned i=0;i<95;++i) record(f,0,2,0,0,0,0);
  for(unsigned i=0;i<count;++i) {
    u16(f,i==127 ? 0x4e00 : 0x410+i);
    record(f,i,3,1,1,1,1);
  }
  f.append(count,char(0xf0));
  return f;
}

static void rejectedByBoth(const std::string& f) {
  std::string error;
  assert(!loads(f,error));
  Memory source; source.data=package(manifest(2,textLayer),"fonts/test.stf",f);
  Package p(source); ThemeSummary summary;
  assert(!p.validate(summary,error));
}

static void testSparseFont() {
  std::string error;
  const auto f=sparseFont(128);
  assert(loads(sparseFont(1),error));
  rejectedByBoth(sparseFont(0));
  rejectedByBoth(sparseFont(129));
  for (auto cut : {3,11,12,771,772,773,774,781,2051,2052,2179})
    rejectedByBoth(f.substr(0,cut));
  for (auto change : {std::make_pair(3,'1'), {6,33}, {7,94}, {10,1}, {11,1},
                      {772,17}, {772,18}, {773,0}, {773,0xd8}, {774,1},
                      {776,0}, {781,1}, {2052,1}}) {
    auto bad=f; bad[change.first]=char(change.second);
    rejectedByBoth(bad);
  }
  auto wide=f;
  wide[2042+4]=8; wide[2042+7]=4; // last glyph would need two bytes
  rejectedByBoth(wide);
  Memory source; source.data=package(manifest(2,textLayer),"fonts/test.stf",f);
  Package p(source); Theme t;
  assert(p.load(t,error));
  const ThemeFont& font=t.fonts[0];
  assert(font.sparseGlyph(0x410)==127 && font.sparseGlyph(0x4e00)==254);
  assert(!font.sparseGlyph(0x40f) && !font.sparseGlyph(0x4dff) && !font.sparseGlyph(0xffff));
  assert(font.advance(254)==3 && font.glyph(255)=='?');
  uint8_t coverage[120]; int left,width;
  assert(p.glyphRow(p.resolve("fonts/test.stf"),254,1,coverage,left,width));
  assert(left==1 && width==1 && coverage[0]==255);
}

static void testRussianDates() {
  const std::string layer=R"({"id":"t","type":"text","x":0,"y":0,"value":"{WEEKDAY} {WD} {DD} {MONTH} {MON}","font":"test","color":"#ffffff"})";
  const std::string month=R"({"id":"m","type":"text","x":0,"y":20,"value":"{MONTH}","font":"test","color":"#ffffff"})";
  const std::string reversed=R"({"id":"r","type":"text","x":0,"y":40,"value":"{MONTH} {DD}","font":"test","color":"#ffffff"})";
  for(unsigned n : {0, 40, 64}) {
    Memory source;
    source.data=package(manifest(2,layer+","+month+","+reversed),"fonts/test.stf",n ? sparseFont(n) : font());
    Package p(source); Theme theme; std::string error;
    assert(p.load(theme,error));
    Engine e; e.setTheme(theme,0);
    tm date{}; date.tm_mday=18; date.tm_mon=11; date.tm_wday=5;
    e.setLanguage(languageFromCode("ru"));
    e.update(0,&date);
    // Decode the synthetic contiguous slots independently of the lookup.
    auto read=[&](size_t index) {
      std::u32string text;
      for(unsigned char c : e.states()[index].text) text+=c<127 ? c : 0x410+c-127;
      return text;
    };
    if(n==64) {
      assert(read(0)==U"Пятница Пт 18 декабря Дек");
      const char32_t* standalone[]={U"Январь",U"Февраль",U"Март",U"Апрель",U"Май",U"Июнь",
          U"Июль",U"Август",U"Сентябрь",U"Октябрь",U"Ноябрь",U"Декабрь"};
      const char32_t* inDate[]={U"января",U"февраля",U"марта",U"апреля",U"мая",U"июня",
          U"июля",U"августа",U"сентября",U"октября",U"ноября",U"декабря"};
      const char32_t* weekdays[]={U"Воскресенье",U"Понедельник",U"Вторник",U"Среда",
          U"Четверг",U"Пятница",U"Суббота"};
      const char32_t* shortDays[]={U"Вс",U"Пн",U"Вт",U"Ср",U"Чт",U"Пт",U"Сб"};
      const char32_t* shortMonths[]={U"Янв",U"Фев",U"Мар",U"Апр",U"Май",U"Июн",
          U"Июл",U"Авг",U"Сен",U"Окт",U"Ноя",U"Дек"};
      for(int m=0;m<12;++m) {
        date.tm_mon=m; date.tm_wday=m%7;
        e.update(1+m,&date);
        assert(read(0)==std::u32string(weekdays[date.tm_wday])+U" "+shortDays[date.tm_wday]+
                        U" 18 "+inDate[m]+U" "+shortMonths[m]);
        assert(read(1)==standalone[m]);
        assert(read(2)==std::u32string(inDate[m])+U" 18");
      }
      date.tm_wday=5;
    } else {
      assert(read(0)==U"Friday Fri 18 December Dec");
      assert(read(1)==U"December");
    }
    e.setLanguage(0); e.update(100,&date);
    assert(read(0)==U"Friday Fri 18 December Dec");
    e.setLanguage(kRussian); e.update(200,nullptr);
    assert(read(0)==U"-- -- -- -- --");
  }
}

int main() {
  testSparseFont();
  testRussianDates();
  testFontsAmongFrames();
  testFontRange();
  testWideGlyphIsRefused();
  testLoad();
  testRejected();
  testGlyphCache();
  testMutations();
  testRender();
  testManifest();
  testWatchdog();
  std::cout<<"theme font tests passed\n";
}
