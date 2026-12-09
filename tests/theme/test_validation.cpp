#include "ThemeEngine.h"
#include <ArduinoJson.h>
#include <cassert>
#include <cmath>
#include <iostream>
using namespace smalltv;
// run.sh builds this file twice: with ArduinoJson's default doubles, and with
// -DARDUINOJSON_USE_DOUBLE=0 as the device builds it (floats). Each build names
// what it expects, so a build that lost its flag fails here instead of quietly
// testing the other number type.
#if defined(EXPECT_FLOAT_JSON)
static_assert(ARDUINOJSON_USE_DOUBLE == 0, "this build must parse numbers as floats, like the device");
#elif defined(EXPECT_DOUBLE_JSON)
static_assert(ARDUINOJSON_USE_DOUBLE == 1, "this build must parse numbers as doubles");
#endif
const char* base=R"({"spec":1,"theme":{"id":"test","name":"Test","author":"Me","version":"1"},"display":{"width":240,"height":240,"background":"#000000"},"layers":[{"id":"time","type":"text","x":120,"y":100,"anchor":"center","value":"{HH}:{MM}","size":48,"color":"#ffffff"}]})";
const char* dataBase=R"({"spec":1,"theme":{"id":"test","name":"Test","author":"Me","version":"1"},"display":{"width":240,"height":240,"background":"#000000"},"data":[{"id":"weather","url":"https://example.test/weather.json","interval":60,"fields":[{"id":"temp","path":"main.temp"}]}],"layers":[{"id":"value","type":"text","x":0,"y":0,"value":"{weather.temp}","size":16,"color":"#ffffff"}]})";
void rejected(JsonDocument& doc) {
  std::string json,error;serializeJson(doc,json);Theme t;t.id="untouched";
  assert(!parseTheme(json,t,error));assert(!error.empty());assert(t.id=="untouched");
}
void dataDocument(JsonDocument& doc) {
  deserializeJson(doc,dataBase);
  doc["data"][0]["insecureTls"]=true;
}
// `show` needs spec 2.
void showDocument(JsonDocument& doc) {
  dataDocument(doc);
  doc["spec"]=2;
}
void validScroll(JsonObject layer) {
  layer["scroll"]["width"]=120;
  layer["scroll"]["mode"]="loop";
  layer["scroll"]["speed"]=24;
}
void numericBinding(JsonObject layer,const char* property,const char* source="weather.temp") {
  JsonObject bind=layer["bind"].as<JsonObject>();
  if(bind.isNull()) bind=layer["bind"].to<JsonObject>();
  JsonObject entry=bind[property].to<JsonObject>();
  entry["source"]=source;
  entry["input"].add(0.0);entry["input"].add(40.0);
  entry["output"].add(0);entry["output"].add(200);
}
void colorBinding(JsonObject layer,const char* property,const char* source="weather.temp") {
  JsonObject bind=layer["bind"].as<JsonObject>();
  if(bind.isNull()) bind=layer["bind"].to<JsonObject>();
  JsonObject entry=bind[property].to<JsonObject>();
  entry["source"]=source;
  JsonObject cold=entry["stops"].add<JsonObject>();
  cold["at"]=0;cold["value"]="#00ff00";
  JsonObject hot=entry["stops"].add<JsonObject>();
  hot["at"]=30;hot["value"]="#ff0000";
}
void rectangle(JsonObject layer) {
  layer.clear();
  layer["id"]="rectangle";layer["type"]="shape";layer["shape"]="rectangle";
  layer["x"]=0;layer["y"]=0;layer["width"]=100;layer["height"]=20;layer["fill"]="#ffffff";
}
static std::string lastError;
// Parses a one-layer spec `spec` theme whose layer is {"id","type":"shape","x":120,"y":120,<layer>}.
bool rot(int spec,const std::string& layer,Theme* out=nullptr,const char* data="") {
  std::string m="{\"spec\":"+std::to_string(spec)+",\"theme\":{\"id\":\"t\",\"name\":\"T\",\"author\":\"A\",\"version\":\"1\"},\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"+data+"\"layers\":[{\"id\":\"s\",\"type\":\"shape\",\"x\":120,\"y\":120,"+layer+"}]}";
  Theme parsed;bool ok=parseTheme(m,parsed,lastError);
  if(out&&ok) *out=std::move(parsed);
  return ok;
}
int main() {
  JsonDocument d;
  for(const char* token:{"{foo}","{HH+1}","{HH", "HH}", "{js:alert(1)}", "\n", "\x01"}) {deserializeJson(d,base);d["layers"][0]["value"]=token;rejected(d);}
  for(const char* type:{"video","javascript","lua","group"}) {deserializeJson(d,base);d["layers"][0]["type"]=type;rejected(d);}
  for(const char* path:{"../x","/x","a//b","a/./b","a/../b","a\\b","http://x","a/"}) assert(!validPath(path));
  assert(validPath("animations/cat/000.png.sti"));
  deserializeJson(d,base);d["spec|theme"]=0;rejected(d);
  // Spec 2 (#31) is accepted and kept in the theme; it allows STI2 images
  // (see Package::load()). Other versions are refused.
  {
    std::string json,error;Theme t;
    assert(parseTheme(base,t,error) && t.spec==1);
    deserializeJson(d,base);d["spec"]=2;serializeJson(d,json);
    assert(parseTheme(json,t,error) && t.spec==2);
  }
  for(int spec:{0,3,-1}) {deserializeJson(d,base);d["spec"]=spec;rejected(d);}
  deserializeJson(d,base);d["spec"]=1.5;rejected(d);
  deserializeJson(d,base);d["display"]["width"]=320;rejected(d);
  deserializeJson(d,base);d["layers"][0]["x"]="50%";rejected(d);
  deserializeJson(d,base);d["layers"][0]["x"]=100000;rejected(d);
  deserializeJson(d,base);d["layers"][0]["size"]=0;rejected(d);
  deserializeJson(d,base);d["layers"][0]["color"]="#ghijkl";rejected(d);
  deserializeJson(d,base);d["layers"][0]["anchor"]="flex";rejected(d);
  deserializeJson(d,base);d["layers"][0]["script"]="alert(1)";rejected(d);
  deserializeJson(d,base);d["layers"].as<JsonArray>().add(d["layers"][0]);rejected(d);
  deserializeJson(d,base);d["theme"]["id"]="../config";rejected(d);
  deserializeJson(d,base);d["layers"][0]["value"]=std::string(129,'x');rejected(d);
  deserializeJson(d,base);d["layers"][0]["value"]=std::string("abc\0def",7);rejected(d);
  std::string json,error;Theme theme;
  assert(!parseTheme(std::string(base)+"junk",theme,error));
  assert(!parseTheme(std::string(base).insert(1,"\"spec\\u0000extra\":123,"),theme,error));
  assert(!parseTheme(std::string(16385,' '),theme,error));
  // Authoring diagnostics must identify the field rejected by the device.
  deserializeJson(d,base);d["layers"][0]["color"]="red";serializeJson(d,json);
  assert(!parseTheme(json,theme,error));assert(error.find("layers[0].color:")==0);
  json.clear();deserializeJson(d,base);d["theme"]["id"]="../bad";serializeJson(d,json);
  assert(!parseTheme(json,theme,error));assert(error.find("theme.id:")==0);
  json.clear();deserializeJson(d,base);d["layers"][0]["value"]="{UNKNOWN}";serializeJson(d,json);
  assert(!parseTheme(json,theme,error));assert(error.find("layers[0].value:")==0);
  deserializeJson(d,dataBase);serializeJson(d,json);assert(!parseTheme(json,theme,error));
  deserializeJson(d,dataBase);d["data"][0]["insecureTls"]=true;serializeJson(d,json);assert(parseTheme(json,theme,error));
  deserializeJson(d,dataBase);d["data"][0]["insecureTls"]="yes";serializeJson(d,json);assert(!parseTheme(json,theme,error));
  deserializeJson(d,dataBase);d["data"][0]["url"]="http://example.test/weather.json";serializeJson(d,json);assert(parseTheme(json,theme,error));
  deserializeJson(d,dataBase);d["layers"][0]["value"]="{unknown.temp}";serializeJson(d,json);assert(!parseTheme(json,theme,error));
  deserializeJson(d,dataBase);d["data"][0]["url"]="https://";serializeJson(d,json);assert(!parseTheme(json,theme,error));
  deserializeJson(d,dataBase);d["data"][0]["fields"][0]["path"]="main..temp";serializeJson(d,json);assert(!parseTheme(json,theme,error));
  // A number in a path part is accepted by the manifest at either spec; it
  // picks a list element only for a spec 2 theme, when the reply is read
  // (ThemeDataSource::listIndexes). The manifest rules are the same as before.
  for(int spec:{1,2}) {
    deserializeJson(d,dataBase);d["spec"]=spec;d["data"][0]["url"]="http://example.test/weather.json";
    d["data"][0]["fields"][0]["path"]="daily.temperature_2m_max.0";serializeJson(d,json);
    assert(parseTheme(json,theme,error));
    assert(theme.data[0].fields[0].path=="daily.temperature_2m_max.0");
    assert(theme.data[0].listIndexes==(spec==2));
    deserializeJson(d,dataBase);d["spec"]=spec;d["data"][0]["url"]="http://example.test/weather.json";
    d["data"][0]["fields"][0]["path"]="daily.0..1";serializeJson(d,json);
    assert(!parseTheme(json,theme,error));assert(error.find("non-empty")!=std::string::npos);
    deserializeJson(d,dataBase);d["spec"]=spec;d["data"][0]["url"]="http://example.test/weather.json";
    d["data"][0]["fields"][0]["path"]="daily. 0";serializeJson(d,json);
    assert(!parseTheme(json,theme,error));assert(error.find("dotted JSON object path")!=std::string::npos);
  }
  deserializeJson(d,dataBase);d["data"]=42;serializeJson(d,json);assert(!parseTheme(json,theme,error));
  // `decimals` is optional and spec 2 only: 0 to 3 places, and -1 (not set) when absent.
  dataDocument(d);d["spec"]=2;serializeJson(d,json);assert(parseTheme(json,theme,error));assert(theme.data[0].fields[0].decimals==-1);
  for(int places:{0,1,2,3}){
    dataDocument(d);d["spec"]=2;d["data"][0]["fields"][0]["decimals"]=places;serializeJson(d,json);
    assert(parseTheme(json,theme,error));assert(theme.data[0].fields[0].decimals==places);
  }
  for(const char* bad:{"4","-1","1.5","\"1\"","true","[0]","{}"}){
    dataDocument(d);d["spec"]=2;JsonDocument value;deserializeJson(value,bad);d["data"][0]["fields"][0]["decimals"]=value.as<JsonVariantConst>();
    serializeJson(d,json);
    assert(!parseTheme(json,theme,error));assert(error.find("data[0].fields[0].decimals:")==0);
  }
  // A spec 1 theme is refused, whatever the value, and the message says why.
  for(int places:{0,3}){
    dataDocument(d);d["data"][0]["fields"][0]["decimals"]=places;serializeJson(d,json);
    assert(!parseTheme(json,theme,error));assert(error.find("data[0].fields[0].decimals:")==0);
    assert(error.find("\"spec\": 2")!=std::string::npos);
    // The skill's validator (stheme.py) gives this very text; test_skill_parity.py holds it to that.
    assert(error=="data[0].fields[0].decimals: needs \"spec\": 2");
  }
  // The other keys of a field stay closed.
  dataDocument(d);d["spec"]=2;d["data"][0]["fields"][0]["round"]=1;serializeJson(d,json);
  assert(!parseTheme(json,theme,error));assert(error.find("data[0].fields[0].round:")==0);
  json.clear();deserializeJson(d,base);d["display"]["width"]=320;serializeJson(d,json);
  assert(!parseTheme(json,theme,error));assert(error.find("display.width:")==0);

  // Scroll and binding declarations remain static model data for later resolution.
  dataDocument(d);JsonObject text=d["layers"][0];
  text["scroll"]["width"]=120;text["scroll"]["mode"]="bounce";
  text["scroll"]["speed"]=24;text["scroll"]["pause"]=750;
  numericBinding(text,"x");colorBinding(text,"color");
  serializeJson(d,json);assert(parseTheme(json,theme,error));
  assert(theme.layers[0].scroll.enabled);
  assert(theme.layers[0].scroll.width==120);
  assert(theme.layers[0].scroll.mode==ScrollMode::Bounce);
  assert(theme.layers[0].scroll.speed==24&&theme.layers[0].scroll.pauseMs==750);
  assert(theme.layers[0].bindings.size()==2);
  assert(theme.layers[0].bindings[0].property==BoundProperty::X);
  assert(theme.layers[0].bindings[0].source=="weather.temp");
  assert(theme.layers[0].bindings[0].numeric.input0==0&&theme.layers[0].bindings[0].numeric.input1==40);
  assert(theme.layers[0].bindings[0].numeric.clamp);
  assert(theme.layers[0].bindings[1].property==BoundProperty::Color);
  assert(theme.layers[0].bindings[1].color&&theme.layers[0].bindings[1].colors.stops.size()==2);
  assert(theme.layers[0].bindings[1].colors.stops[0].value==0x07e0);
  dataDocument(d);rectangle(d["layers"][0]);d["layers"][0]["cornerRadius"]=8;
  text=d["layers"][0];numericBinding(text,"cornerRadius");text["bind"]["cornerRadius"]["output"][1]=120;serializeJson(d,json);
  assert(parseTheme(json,theme,error));
  assert(theme.layers[0].cornerRadius==8&&theme.layers[0].bindings.size()==1);
  assert(theme.layers[0].bindings[0].property==BoundProperty::CornerRadius);

  // Scroll is text-only and its closed schema requires all applicable fields.
  deserializeJson(d,base);d["layers"][0].clear();text=d["layers"][0];
  text["id"]="image";text["type"]="image";text["x"]=0;text["y"]=0;text["source"]="image.sti";validScroll(text);rejected(d);
  deserializeJson(d,base);text=d["layers"][0];text["scroll"]["width"]=120;rejected(d);
  deserializeJson(d,base);text=d["layers"][0];validScroll(text);text["scroll"]["width"]="120";rejected(d);
  deserializeJson(d,base);text=d["layers"][0];validScroll(text);text["scroll"]["speed"]=241;rejected(d);
  deserializeJson(d,base);text=d["layers"][0];validScroll(text);text["scroll"]["pause"]=-1;rejected(d);
  deserializeJson(d,base);text=d["layers"][0];validScroll(text);text["scroll"]["gap"]=241;rejected(d);
  deserializeJson(d,base);text=d["layers"][0];validScroll(text);text["scroll"]["unknown"]=1;rejected(d);
  deserializeJson(d,base);text=d["layers"][0];validScroll(text);text["scroll"]["mode"]="sideways";serializeJson(d,json);
  assert(!parseTheme(json,theme,error));assert(error.find("layers[0].scroll.mode:")==0);
  deserializeJson(d,base);text=d["layers"][0];validScroll(text);text["scroll"]["mode"]="bounce";text["scroll"]["gap"]=0;rejected(d);

  // Binding containers have a bounded, closed schema and declared data sources.
  deserializeJson(d,base);d["layers"][0]["bind"]=42;rejected(d);
  dataDocument(d);text=d["layers"][0];for(int i=0;i<9;++i) numericBinding(text,("unknown"+std::to_string(i)).c_str());rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"unknown");rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x","missing.temp");rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"].remove("source");rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"]["source"]=42;rejected(d);

  // Numeric bindings require exactly the declared mapping fields and endpoints.
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"]["extra"]=1;rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"]["input"].remove(1);rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"]["input"].add(60);rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"]["input"][0]="bad";rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"]["input"][1]=0;serializeJson(d,json);
  assert(!parseTheme(json,theme,error));assert(error.find("layers[0].bind.x.input:")==0);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"]["output"][0]=0.5;rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"]["output"][1]=480;rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"x");text["bind"]["x"]["clamp"]="yes";rejected(d);

  // Color bindings require ordered finite stops with no numeric-mapping fields.
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["input"].add(0);rejected(d);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["stops"].clear();rejected(d);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");for(int i=0;i<7;++i) {JsonObject stop=text["bind"]["color"]["stops"].add<JsonObject>();stop["at"]=31+i;stop["value"]="#ffffff";}rejected(d);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["stops"][0]["at"]="bad";rejected(d);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["stops"][0]=42;rejected(d);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["stops"][0]["unknown"]=1;rejected(d);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["stops"][0].remove("at");rejected(d);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["stops"][0].remove("value");rejected(d);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["stops"]=42;rejected(d);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["stops"][1]["at"]=0;serializeJson(d,json);
  assert(!parseTheme(json,theme,error));assert(error.find("layers[0].bind.color.stops[1].at:")==0);
  dataDocument(d);text=d["layers"][0];colorBinding(text,"color");text["bind"]["color"]["stops"][0]["value"]="red";rejected(d);

  // Bindings cannot enable properties that a layer did not declare or support.
  dataDocument(d);text=d["layers"][0];text.clear();text["id"]="image";text["type"]="image";text["x"]=0;text["y"]=0;text["source"]="image.sti";numericBinding(text,"width");rejected(d);
  dataDocument(d);rectangle(d["layers"][0]);text=d["layers"][0];colorBinding(text,"stroke");rejected(d);
  dataDocument(d);rectangle(d["layers"][0]);text=d["layers"][0];text.remove("fill");text["stroke"]="#ffffff";colorBinding(text,"fill");rejected(d);
  dataDocument(d);text=d["layers"][0];numericBinding(text,"scroll.width");rejected(d);

  // Object-member uniqueness must be enforced before ArduinoJson coalesces duplicate keys.
  const char* duplicateBinding=R"({"spec":1,"theme":{"id":"test","name":"Test","author":"Me","version":"1"},"display":{"width":240,"height":240,"background":"#000000"},"data":[{"id":"weather","url":"https://example.test/weather.json","interval":60,"insecureTls":true,"fields":[{"id":"temp","path":"main.temp"}]}],"layers":[{"id":"value","type":"text","x":0,"y":0,"value":"{weather.temp}","size":16,"color":"#ffffff","bind":{"x":{"source":"weather.temp","input":[0,40],"output":[0,200]},"x":{"source":"weather.temp","input":[0,40],"output":[20,220]}}}]})";
  assert(!parseTheme(duplicateBinding,theme,error));assert(error.find("layers[0].bind.x:")==0);
  json=duplicateBinding;json.replace(json.rfind("\"x\""),3,"\"\\u0078\"");
  assert(!parseTheme(json,theme,error));assert(error.find("layers[0].bind.x:")==0);
  json.replace(json.find("\"bind\""),6,"\"b\\u0069nd\"");
  json.replace(json.find("\"layers\""),8,"\"lay\\u0065rs\"");
  assert(!parseTheme(json,theme,error));assert(error.find("layers[0].bind.x:")==0);
  // ArduinoJson accepts single quotes; an unsupported scanner spelling must not bypass validation.
  json=duplicateBinding;json.replace(json.find("\"name\""),6,"'name'");
  assert(!parseTheme(json,theme,error));
  json=std::string("{\"ignored\":")+std::string(4000,'[')+"0"+std::string(4000,']')+"}";
  assert(!parseTheme(json,theme,error));
  // A regular escaped key remains accepted when it is unique.
  dataDocument(d);numericBinding(d["layers"][0],"x");serializeJson(d,json);
  json.replace(json.rfind("\"x\""),3,"\"\\u0078\"");
  assert(parseTheme(json,theme,error));assert(theme.layers[0].bindings.size()==1);

  // Behaviour that must survive reading layers one at a time (issue #30).
  // `data` may follow the layers that use it.
  json=R"({"spec":1,"layers":[{"id":"value","type":"text","x":0,"y":0,"value":"{weather.temp}","size":16,"color":"#ffffff"}],"theme":{"id":"test","name":"Test","author":"Me","version":"1"},"display":{"width":240,"height":240,"background":"#000000"},"data":[{"id":"weather","url":"http://example.test/w.json","interval":60,"fields":[{"id":"temp","path":"main.temp"}]}]})";
  assert(parseTheme(json,theme,error));assert(theme.layers.size()==1 && theme.data.size()==1);
  // A repeated `layers` key keeps the last list, as ArduinoJson does for any repeated key.
  json=std::string(base);json.insert(json.find("\"layers\""),R"("layers":[{"id":"a","type":"text","x":0,"y":0,"value":"A","size":8,"color":"#ffffff"},{"id":"b","type":"text","x":0,"y":0,"value":"B","size":8,"color":"#ffffff"}],)");
  assert(parseTheme(json,theme,error));assert(theme.layers.size()==1 && theme.layers[0].content=="{HH}:{MM}");
  // Syntax errors inside a layer name the absolute byte.
  json=base;json.insert(json.find("\"size\":48")+9,",}");
  assert(!parseTheme(json,theme,error));
  assert(error==std::string("theme.json: InvalidInput at byte ")+std::to_string(json.find(",}")+2));
  // Unknown top-level fields are still named.
  json=base;json.insert(1,R"("extra":1,)");
  assert(!parseTheme(json,theme,error));assert(error=="extra: unknown field");
  // Non-object layers and too many layers are still rejected with the same messages.
  json=base;json.insert(json.find("[{")+1,"7,");
  assert(!parseTheme(json,theme,error));assert(error=="layers[0]: expected an object");
  // The limit is 40 layers, unless the build sets THEME_MAX_LAYERS: exactly the
  // limit loads, one more is refused with a message that names the limit. The
  // expected limit comes from the test build (EXPECTED_MAX_LAYERS), not from
  // THEME_MAX_LAYERS, which the header itself defines when the build does not.
  // A build with no flag must have 40; run.sh also builds this test with the
  // flag at 32 (-DTHEME_MAX_LAYERS=32 -DEXPECTED_MAX_LAYERS=32).
#ifndef EXPECTED_MAX_LAYERS
#define EXPECTED_MAX_LAYERS 40
#endif
  assert(MaxLayers==EXPECTED_MAX_LAYERS);
  const std::string tooMany="layers: expected an array of at most "+std::to_string(EXPECTED_MAX_LAYERS)+" layers";
  {deserializeJson(d,base);JsonObject first=d["layers"][0];JsonDocument copy;copy.set(first);
   for(size_t i=1;i<MaxLayers;++i){JsonObject l=d["layers"].add<JsonObject>();l.set(copy.as<JsonObjectConst>());l["id"]=std::string("t")+std::to_string(i);}
   json.clear();serializeJson(d,json);assert(parseTheme(json,theme,error));assert(theme.layers.size()==MaxLayers);
   JsonObject l=d["layers"].add<JsonObject>();l.set(copy.as<JsonObjectConst>());l["id"]="one-more";
   json.clear();serializeJson(d,json);assert(!parseTheme(json,theme,error));assert(error==tooMany);}
  json=base;json.replace(json.find("[{"),1,"{\"x\":");json.replace(json.rfind("]"),1,"}");
  assert(!parseTheme(json,theme,error));assert(error==tooMany);
  json=base;json+=" x";assert(!parseTheme(json,theme,error));assert(error=="theme.json: trailing content after manifest");
  // Nesting still stops at eight levels in all, counting the root object and the layers array.
  json=base;json.insert(json.find("\"size\":48"),"\"deep\":"+std::string(6,'[')+std::string(6,']')+",");
  assert(!parseTheme(json,theme,error));assert(error.find("theme.json: TooDeep at byte ")==0);
  json=base;json.insert(json.find("\"size\":48"),"\"deep\":"+std::string(5,'[')+std::string(5,']')+",");
  assert(!parseTheme(json,theme,error));assert(error=="layers[0].deep: unknown field");

  // Rotation shapes (#31 item 2) exist only under spec 2, with closed schemas and fixed limits.
  {
    const std::string arc="\"shape\":\"arc\",\"radius\":100,\"start\":0,\"sweep\":90,\"stroke\":\"#ffffff\"";
    const std::string hand="\"shape\":\"hand\",\"length\":90,\"tail\":10,\"angle\":45,\"stroke\":\"#ffffff\",\"strokeWidth\":3";
    const std::string ticks="\"shape\":\"ticks\",\"radius\":110,\"count\":12,\"length\":10,\"stroke\":\"#ffffff\"";
    Theme t2;
    // Spec 1 refuses all three, with a reason that names the spec.
    for(const std::string& s:{arc,hand,ticks}) {assert(!rot(1,s));assert(lastError.find("need \"spec\": 2")!=std::string::npos);}
    // Spec 2 accepts them and keeps every field.
    assert(rot(2,arc,&t2));assert(t2.layers[0].shape==Shape::Arc&&t2.layers[0].radius==100&&t2.layers[0].x2==0&&t2.layers[0].y2==90&&t2.layers[0].strokeWidth==1);
    assert(rot(2,hand,&t2));assert(t2.layers[0].shape==Shape::Hand&&t2.layers[0].radius==90&&t2.layers[0].cornerRadius==10&&t2.layers[0].x2==45&&t2.layers[0].strokeWidth==3);
    assert(rot(2,ticks,&t2));assert(t2.layers[0].shape==Shape::Ticks&&t2.layers[0].radius==110&&t2.layers[0].x2==12&&t2.layers[0].y2==10);
    // A hand's tail is optional and defaults to 0; the other fields are required.
    assert(rot(2,"\"shape\":\"hand\",\"length\":50,\"angle\":0,\"stroke\":\"#ffffff\"",&t2)&&t2.layers[0].cornerRadius==0);
    assert(!rot(2,"\"shape\":\"hand\",\"angle\":0,\"stroke\":\"#ffffff\""));
    assert(!rot(2,"\"shape\":\"hand\",\"length\":50,\"stroke\":\"#ffffff\""));
    assert(!rot(2,"\"shape\":\"arc\",\"radius\":50,\"sweep\":10,\"stroke\":\"#ffffff\""));
    assert(!rot(2,"\"shape\":\"arc\",\"radius\":50,\"start\":10,\"stroke\":\"#ffffff\""));
    assert(!rot(2,"\"shape\":\"ticks\",\"radius\":50,\"count\":4,\"stroke\":\"#ffffff\""));
    assert(!rot(2,"\"shape\":\"arc\",\"radius\":50,\"start\":0,\"sweep\":10"));
    assert(rot(2,"\"shape\":\"rectangle\",\"width\":4,\"height\":4,\"fill\":\"#ffffff\""));
    // Fixed limits: radius 1-240, start/sweep/angle -360..360, count 1-60, length 1-240, strokeWidth 1-32.
    auto with=[&](const std::string& base,const char* key,const std::string& value) {
      size_t at=base.find(std::string("\"")+key+"\":");size_t end=base.find(',',at);if(end==std::string::npos) end=base.size();
      return base.substr(0,at)+"\""+key+"\":"+value+base.substr(end);
    };
    assert(rot(2,with(arc,"radius","240"))&&!rot(2,with(arc,"radius","241"))&&!rot(2,with(arc,"radius","0")));
    assert(rot(2,with(arc,"start","-360"))&&!rot(2,with(arc,"start","-361"))&&!rot(2,with(arc,"start","361")));
    assert(rot(2,with(arc,"sweep","360"))&&!rot(2,with(arc,"sweep","361"))&&rot(2,with(arc,"sweep","-360")));
    assert(!rot(2,with(arc,"sweep","12.5"))&&!rot(2,with(arc,"sweep","\"90\"")));
    assert(rot(2,with(hand,"angle","360"))&&!rot(2,with(hand,"angle","361")));
    assert(rot(2,with(hand,"length","240"))&&!rot(2,with(hand,"length","241"))&&!rot(2,with(hand,"length","0")));
    assert(rot(2,with(hand,"tail","240"))&&!rot(2,with(hand,"tail","241"))&&!rot(2,with(hand,"tail","-1")));
    assert(rot(2,with(ticks,"count","60"))&&!rot(2,with(ticks,"count","61"))&&!rot(2,with(ticks,"count","0")));
    assert(rot(2,with(ticks,"length","240"))&&!rot(2,with(ticks,"length","241"))&&!rot(2,with(ticks,"length","0")));
    assert(rot(2,with(hand,"strokeWidth","32"))&&!rot(2,with(hand,"strokeWidth","33"))&&!rot(2,with(hand,"strokeWidth","0")));
    // Closed schema: keys of another shape, a fill, scroll and unknown keys are refused.
    assert(!rot(2,arc+",\"length\":5")&&!rot(2,hand+",\"radius\":5")&&!rot(2,ticks+",\"sweep\":5"));
    assert(!rot(2,arc+",\"fill\":\"#ffffff\"")&&!rot(2,ticks+",\"scroll\":{}")&&!rot(2,hand+",\"x2\":5"));
    assert(!rot(2,"\"shape\":\"dial\",\"stroke\":\"#ffffff\"")&&lastError.find("arc, hand or ticks")!=std::string::npos);
    // Bindings: sweep on arc, angle on hand, radius on arc/ticks; nowhere else.
    const char* data="\"data\":[{\"id\":\"d\",\"url\":\"http://example.test/d.json\",\"interval\":60,\"fields\":[{\"id\":\"v\",\"path\":\"v\"}]}],";
    auto bind3=[&](const std::string& shape,const char* property,const char* output) {
      return rot(2,shape+",\"bind\":{\""+property+"\":{\"source\":\"d.v\",\"input\":[0,60],\"output\":"+output+"}}",&t2,data);
    };
    auto bind=[&](const std::string& shape,const char* property) {return bind3(shape,property,"[0,360]");};
    assert(bind(arc,"sweep")&&t2.layers[0].bindings[0].property==BoundProperty::Sweep);
    assert(bind(hand,"angle")&&t2.layers[0].bindings[0].property==BoundProperty::Angle);
    assert(!bind(arc,"angle")&&!bind(hand,"sweep")&&!bind(ticks,"sweep")&&!bind(ticks,"angle"));
    assert(!bind(arc,"x2")&&!bind(hand,"radius")&&!bind3(hand,"x2","[0,9]")&&!bind3(ticks,"width","[0,9]"));
    assert(bind3(ticks,"strokeWidth","[1,10]")&&bind(hand,"x")&&bind(arc,"y"));
    // The output range of the new properties is -360..360.
    assert(!rot(2,arc+",\"bind\":{\"sweep\":{\"source\":\"d.v\",\"input\":[0,60],\"output\":[0,361]}}",&t2,data));
    assert(rot(2,arc+",\"bind\":{\"stroke\":{\"source\":\"d.v\",\"stops\":[{\"at\":0,\"value\":\"#ff0000\"}]}}",&t2,data));
    // Existing shapes keep refusing the new properties.
    assert(!rot(2,"\"shape\":\"line\",\"x2\":5,\"y2\":5,\"stroke\":\"#ffffff\",\"bind\":{\"sweep\":{\"source\":\"d.v\",\"input\":[0,60],\"output\":[0,90]}}",&t2,data));
    assert(!rot(2,"\"shape\":\"circle\",\"radius\":5,\"stroke\":\"#ffffff\",\"bind\":{\"angle\":{\"source\":\"d.v\",\"input\":[0,60],\"output\":[0,90]}}",&t2,data));
  }
  // Rounded corners are rectangle-only, integral, and bounded.
  deserializeJson(d,base);d["layers"][0]["cornerRadius"]=8;rejected(d);
  dataDocument(d);rectangle(d["layers"][0]);d["layers"][0]["cornerRadius"]="8";rejected(d);
  dataDocument(d);rectangle(d["layers"][0]);d["layers"][0]["cornerRadius"]=121;rejected(d);
  // `pause`: 0 to 60,000 ms, only on looping animations.
  {
    Theme theme;std::string error;
    const std::string animation = R"({"spec":1,"theme":{"id":"p","name":"P","author":"Me","version":"1"},"display":{"width":240,"height":240,"background":"#000000"},)"
      R"("layers":[{"id":"rain","type":"animation","x":0,"y":0,"width":8,"height":8,"source":"rain","frames":4,"fps":2,"loop":LOOP,"pause":PAUSE}]})";
    auto withPause = [&](const char* loop, const char* pause) {
      std::string json = animation;
      json.replace(json.find("LOOP"), 4, loop);
      json.replace(json.find("PAUSE"), 5, pause);
      return json;
    };
    assert(parseTheme(withPause("true", "0"), theme, error) && theme.layers[0].pauseFrames == 0);
    assert(parseTheme(withPause("true", "60000"), theme, error) && theme.layers[0].pauseFrames == 120);
    assert(parseTheme(withPause("true", "1"), theme, error) && theme.layers[0].pauseFrames == 1);
    for (const char* bad : {"60001", "-1", "1.5", "\"500\""}) {
      assert(!parseTheme(withPause("true", bad), theme, error) && error.find("layers[0].pause:") == 0);
    }
    // The reason text is the same one the skill's validator gives (the parity test compares them).
    assert(!parseTheme(withPause("false", "500"), theme, error) && error == "layers[0].pause: only for looping animations");
    assert(parseTheme(withPause("false", "0"), theme, error));   // asks for nothing
    std::string image = R"({"spec":1,"theme":{"id":"p","name":"P","author":"Me","version":"1"},"display":{"width":240,"height":240,"background":"#000000"},)"
      R"("layers":[{"id":"sun","type":"image","x":0,"y":0,"source":"sun","pause":500}]})";
    assert(!parseTheme(image, theme, error) && error.find("layers[0].pause:") == 0);
    // Only a `pause` sets the field: an image, and an animation without the key, stay at 0.
    image.replace(image.find(",\"pause\":500"), 12, "");
    assert(parseTheme(image, theme, error) && theme.layers[0].pauseFrames == 0);
    std::string plain = animation;
    plain.replace(plain.find(",\"pause\":PAUSE"), 14, "");
    plain.replace(plain.find("LOOP"), 4, "true");
    assert(parseTheme(plain, theme, error) && theme.layers[0].pauseFrames == 0);
  }
  tm t{};t.tm_hour=12;t.tm_year=100;t.tm_mon=0;t.tm_mday=1;t.tm_wday=6;
  assert(expandText("{hh} {HH} {DD} {MONTH} {WEEKDAY} {YYYY}",&t)=="12 12 01 January Saturday 2000");
  t.tm_hour=23;assert(expandText("{hh}",&t)=="11");assert(expandText("{HH}:{MM}",nullptr)=="--:--");
  // `show`: up to 4 rules per layer, each a declared field and up to 4
  // inclusive ranges; null is an open end. Rules are kept with their layer.
  {
    showDocument(d);
    JsonObject rule=d["layers"][0]["show"].add<JsonObject>();
    rule["source"]="weather.temp";
    JsonArray in=rule["in"].to<JsonArray>();
    JsonArray first=in.add<JsonArray>();first.add(-5);first.add(4.5);
    JsonArray second=in.add<JsonArray>();second.add(20);second.add(nullptr);
    JsonObject other=d["layers"][0]["show"].add<JsonObject>();
    other["source"]="weather.temp";other["missing"]=true;
    JsonArray low=other["in"].to<JsonArray>().add<JsonArray>();low.add(nullptr);low.add(30);
    serializeJson(d,json);
    assert(parseTheme(json,theme,error));
    assert(theme.show.size()==2);
    const ShowRule& a=theme.show[0];
    // weather is data source 0 and temp its field 0.
    assert(a.layer==0&&a.source==0&&a.field==0&&!a.missing&&a.count==2);
    assert(a.low[0]==-5&&a.high[0]==4.5f&&a.low[1]==20);
    assert(std::isinf(a.high[1])&&a.high[1]>0);
    const ShowRule& b=theme.show[1];
    assert(b.missing&&b.count==1&&std::isinf(b.low[0])&&b.low[0]<0&&b.high[0]==30);
    // No `show`: no rules.
    showDocument(d);serializeJson(d,json);assert(parseTheme(json,theme,error)&&theme.show.size()==0);
    // Spec 1 refuses it, like fonts, arcs and localized text do.
    dataDocument(d);
    JsonObject old=d["layers"][0]["show"].add<JsonObject>();
    old["source"]="weather.temp";old["in"].add<JsonArray>().add(1);old["in"][0].add(2);
    serializeJson(d,json);
    assert(!parseTheme(json,theme,error)&&error=="layers[0].show: needs \"spec\": 2");
    // Both ends of a bound infinite or too big for a float: the message says so, not "null".
    for(const char* in:{"[[-1e999,1e999]]","[[0,1e999]]","[[-1e999,0]]","[[1e39,2e39]]","[[0,4e38]]"}){
      // The bound goes into the text itself: a document would write an infinity back as null.
      showDocument(d);d["layers"][0]["show"]="@@SHOW@@";serializeJson(d,json);
      const std::string marker="\"@@SHOW@@\"";
      json.replace(json.find(marker),marker.size(),std::string("[{\"source\":\"weather.temp\",\"in\":")+in+"}]");
      const bool ok=!parseTheme(json,theme,error)&&error=="layers[0].show[0].in[0]: expected numbers from -3.4e38 to 3.4e38, or null";
      if(!ok){std::cerr<<in<<" -> "<<error<<"\n";assert(false);}
    }
    // A data source's age is accepted as a source (spec 2): hide a layer once its data is stale.
    showDocument(d);JsonDocument ageDoc;assert(!deserializeJson(ageDoc,"[{\"source\":\"weather.age\",\"in\":[[null,30]],\"missing\":true}]"));
    d["layers"][0]["show"]=ageDoc.as<JsonVariantConst>();serializeJson(d,json);
    assert(parseTheme(json,theme,error)&&theme.show.size()==1&&theme.show[0].source==0&&theme.show[0].field==ShowAgeField);
    // Two sources: a rule keeps the index of the one it names, and of the field in it.
    showDocument(d);
    JsonObject rainSrc=d["data"].add<JsonObject>();
    rainSrc["id"]="rain";rainSrc["url"]="https://example.test/rain.json";rainSrc["interval"]=60;rainSrc["insecureTls"]=true;
    rainSrc["fields"].add<JsonObject>()["id"]="mm";rainSrc["fields"][0]["path"]="mm";
    JsonObject extra=rainSrc["fields"].add<JsonObject>();extra["id"]="prob";extra["path"]="prob";
    JsonDocument twoDoc;assert(!deserializeJson(twoDoc,"[{\"source\":\"rain.prob\",\"in\":[[0,1]]},{\"source\":\"rain.age\",\"in\":[[0,1]]},{\"source\":\"weather.temp\",\"in\":[[0,1]]}]"));
    d["layers"][0]["show"]=twoDoc.as<JsonVariantConst>();serializeJson(d,json);
    assert(parseTheme(json,theme,error)&&theme.show.size()==3);
    assert(theme.show[0].source==1&&theme.show[0].field==1);
    assert(theme.show[1].source==1&&theme.show[1].field==ShowAgeField);
    assert(theme.show[2].source==0&&theme.show[2].field==0);
    // The biggest a float holds is still accepted.
    showDocument(d);d["layers"][0]["show"]="@@SHOW@@";serializeJson(d,json);
    json.replace(json.find("\"@@SHOW@@\""),10,"[{\"source\":\"weather.temp\",\"in\":[[-3.4e38,3.4e38]]}]");
    const bool bigOk=parseTheme(json,theme,error);
    if(!bigOk) std::cerr<<"float-sized bound refused: "<<error<<"\n";
    // (ArduinoJson reads the number as a float, which may be an ulp off the literal's.)
    assert(bigOk&&std::fabs(theme.show[0].low[0]/-3.4e38-1)<1e-5&&std::fabs(theme.show[0].high[0]/3.4e38-1)<1e-5);
  }
  // Each malformed rule is refused, with the error pointing at it.
  // `message` is the exact reason after the location (nullptr: not checked). The
  // messages sit in flash on the ESP8266, so a lost or garbled one must show here.
  struct BadShow { const char* show; const char* where; const char* message; };
  const BadShow badShows[]={
    {"{}","layers[0].show:","expected 1 to 4 rules"},
    {"[]","layers[0].show:","expected 1 to 4 rules"},
    {"[1]","layers[0].show[0]:","expected an object"},
    {"[{\"source\":\"weather.temp\",\"in\":[[0,1]],\"x\":1}]","layers[0].show[0].x:","unknown field"},
    {"[{\"source\":\"weather.wind\",\"in\":[[0,1]]}]","layers[0].show[0].source:","expected a declared data field or a time.* source"},
    {"[{\"source\":\"time.nope\",\"in\":[[0,1]]}]","layers[0].show[0].source:","unknown time.* name"},
    {"[{\"source\":\"device.humidity\",\"in\":[[0,1]]}]","layers[0].show[0].source:","expected a declared data field or a time.* source"},
    {"[{\"in\":[[0,1]]}]","layers[0].show[0].source:",nullptr},
    {"[{\"source\":\"weather.temp\"}]","layers[0].show[0].in:","expected 1 to 4 ranges"},
    {"[{\"source\":\"weather.temp\",\"in\":[]}]","layers[0].show[0].in:","expected 1 to 4 ranges"},
    {"[{\"source\":\"weather.temp\",\"in\":[[0,1],[2,3],[4,5],[6,7],[8,9]]}]","layers[0].show[0].in:","expected 1 to 4 ranges"},
    {"[{\"source\":\"weather.temp\",\"in\":[[0]]}]","layers[0].show[0].in[0]:","expected [low, high]"},
    {"[{\"source\":\"weather.temp\",\"in\":[[0,1,2]]}]","layers[0].show[0].in[0]:","expected [low, high]"},
    {"[{\"source\":\"weather.temp\",\"in\":[[2,1]]}]","layers[0].show[0].in[0]:","low must not be above high"},
    {"[{\"source\":\"weather.temp\",\"in\":[[null,null]]}]","layers[0].show[0].in[0]:","at most one end may be null"},
    {"[{\"source\":\"weather.temp\",\"in\":[[\"0\",1]]}]","layers[0].show[0].in[0]:","expected numbers or null"},
    {"[{\"source\":\"weather.temp\",\"in\":[[0,1]],\"missing\":1}]","layers[0].show[0].missing:",nullptr},
    {"[{\"source\":\"weather.temp\",\"in\":[[0,1]]},{\"source\":\"weather.temp\",\"in\":[[0,1]]},"
     "{\"source\":\"weather.temp\",\"in\":[[0,1]]},{\"source\":\"weather.temp\",\"in\":[[0,1]]},"
     "{\"source\":\"weather.temp\",\"in\":[[0,1]]}]","layers[0].show:","expected 1 to 4 rules"},
  };
  for(const BadShow& bad:badShows){
    showDocument(d);JsonDocument value;assert(!deserializeJson(value,bad.show));
    d["layers"][0]["show"]=value.as<JsonVariantConst>();serializeJson(d,json);
    const bool refused=!parseTheme(json,theme,error);
    const bool where=error.find(bad.where)==0;
    const bool message=!bad.message||error==std::string(bad.where)+" "+bad.message;
    if(!refused||!where||!message){std::cerr<<bad.show<<" -> "<<error<<"\n";assert(false);}
  }
  // A misspelled key is listed by name; the key list sits in flash too.
  {
    showDocument(d);JsonDocument value;assert(!deserializeJson(value,"[{\"source\":\"weather.temp\",\"in\":[[0,1]],\"missing\":true,\"sources\":1}]"));
    d["layers"][0]["show"]=value.as<JsonVariantConst>();serializeJson(d,json);
    assert(!parseTheme(json,theme,error)&&error=="layers[0].show[0].sources: unknown field");
    // All three keys of a rule are still accepted (the key list is intact).
    showDocument(d);JsonDocument v2;assert(!deserializeJson(v2,"[{\"source\":\"weather.temp\",\"in\":[[0,1]],\"missing\":true}]"));
    d["layers"][0]["show"]=v2.as<JsonVariantConst>();serializeJson(d,json);
    assert(parseTheme(json,theme,error));
  }
  // Image and animation layers take `show` too (their key lists are in flash).
  for(const char* type:{"image","animation"}){
    showDocument(d);JsonObject layer=d["layers"][0];layer.clear();
    layer["id"]="pic";layer["type"]=type;layer["x"]=0;layer["y"]=0;layer["source"]="pic.sti";
    if(std::string(type)=="animation"){layer["width"]=10;layer["height"]=10;layer["frames"]=2;layer["fps"]=2;layer["loop"]=true;}
    JsonObject rule=layer["show"].add<JsonObject>();
    rule["source"]="weather.temp";rule["in"].add<JsonArray>().add(1);
    rule["in"][0].add(2);
    serializeJson(d,json);
    if(!parseTheme(json,theme,error)||theme.show.size()!=1){std::cerr<<type<<" -> "<<error<<"\n";assert(false);}
    layer["bogus"]=1;serializeJson(d,json);
    assert(!parseTheme(json,theme,error)&&error=="layers[0].bogus: unknown field");
  }
  std::cout<<"theme validation tests passed\n";
}
