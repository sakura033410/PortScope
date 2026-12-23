#include "plot.hpp"
#include <windows.h>
#include <commdlg.h>
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace {
using std::string;
using std::string_view;
using std::vector;
using std::to_string;
using std::clamp;
constexpr size_t maxChannels = 32, maxRows = 20000, maxRaw = 1024*1024;
constexpr double missing = std::numeric_limits<double>::quiet_NaN();
const vector<string> formats{"text","fire","float","binary"};
const vector<string> formatsCN{"分隔符文本","FireWater","JustFloat","自定义二进制"};
const vector<string> splits{"auto","comma","space","tab","semi","bar"};
const vector<string> endings{"both","lf","cr"};
const vector<string> types{"Uint8","Int8","Uint16","Int16","Uint32","Int32","Float32","Float64"};
constexpr int widths[]{1,1,2,2,4,4,4,8};
const vector<string> ranges{"2000","10000","30000","60000","-100","-1000","0"};
const vector<string> rangeNames{"近 2 秒","近 10 秒","近 30 秒","近 60 秒","近 100 点","近 1000 点","全部点"};
constexpr Color colors[]{0x5edcba,0x82b4ff,0xffc576,0xe5a2ff,0xff879d,0x80dfef,0xd2eb71,0xbac1ff};
constexpr Color light[]{0x008367,0x305fe2,0xb76400,0x9145cf,0xcd3658,0x007f9c,0x63820c,0x6063c8};

int indexOf(const vector<string>& choices, const string& key) {
    auto it = std::find(choices.begin(), choices.end(), key);
    if (it == choices.end()) throw std::runtime_error("数据格式无效");
    return int(it - choices.begin());
}
string number(double n, int digits=0) {
    if (!std::isfinite(n)) return "—";
    if (n == 0) return "0";
    char b[64];
    auto res = digits ? std::to_chars(b,b+sizeof b,n,std::chars_format::general,digits)
                      : std::to_chars(b,b+sizeof b,n,std::chars_format::general);
    return string(b,res.ptr);
}
string timestamp(int64_t ms) {
    std::time_t sec=ms/1000;
    std::tm t{};
    localtime_s(&t,&sec);
    char s[32];
    std::snprintf(s,sizeof s,"%02d:%02d:%02d.%03d",t.tm_hour,t.tm_min,t.tm_sec,int(ms%1000));
    return s;
}
string_view trim(string_view s) {
    constexpr string_view spaces = " \t\r\n\v\f";
    auto start = s.find_first_not_of(spaces);
    if (start == string_view::npos) return {};
    return s.substr(start,s.find_last_not_of(spaces)-start+1);
}
bool decimal(string_view s, double& value) {
    s=trim(s);
    if (s.empty()) return false;
    if (s.front()=='+') {
        s.remove_prefix(1);
        if (s.empty() || s.front()=='-') return false;
    }
    auto res=std::from_chars(s.data(),s.data()+s.size(),value,std::chars_format::general);
    return res.ec==std::errc{} && res.ptr==s.data()+s.size() && std::isfinite(value);
}
int integer(double v, int lo, int hi, const string& error) {
    if (!(v>=lo && v<=hi) || std::floor(v)!=v) throw std::runtime_error(error);
    return int(v);
}
Bytes delimiters(const string& text) {
    Bytes bytes;
    int high=-1;
    for (unsigned char c : text) {
        if (std::isspace(c)) continue;
        int digit=std::isdigit(c) ? c-'0' : std::tolower(c)-'a'+10;
        if (!std::isxdigit(c)) throw std::runtime_error("帧头和帧尾请填写 HEX 字节，如 AA 55");
        if (high==-1) high=digit;
        else { bytes.push_back(uint8_t(high*16+digit)); high=-1; }
    }
    if (high!=-1) throw std::runtime_error("请填写完整的 HEX 字节，如 AA 55");
    return bytes;
}
struct Field {
    int at=0, type=3;
    bool le=true;
    double factor=1, bias=0;
    double read(const uint8_t* p) const {
        uint64_t raw=0;
        int size=widths[type];
        for (int i=0;i<size;i++) raw=raw<<8 | p[at+(le ? size-i-1 : i)];
        double value;
        switch (type) {
            case 1: value=int8_t(raw); break;
            case 3: value=int16_t(raw); break;
            case 5: value=int32_t(raw); break;
            case 6: value=std::bit_cast<float>(uint32_t(raw)); break;
            case 7: value=std::bit_cast<double>(raw); break;
            default:value=double(raw);
        }
        return value*factor + bias;
    }
};

struct Source {
    enum { Text, Fire, Float, Binary };
    int format=Text, split=0, line=0, length=2;
    bool tx=false;
    string prefix, headText, tailText;
    Bytes head,tail;
    vector<Field> fields{Field{}};

    static Source from(const J& j) {
        Source s;
        s.tx=j.value("tx",false);
        s.format=indexOf(formats,j.value("format","text"));
        s.split=indexOf(splits,j.value("split","auto"));
        s.line=indexOf(endings,j.value("line","both"));
        s.prefix=j.value("prefix","");
        s.headText=j.value("head",""); s.tailText=j.value("tail","");
        s.head=delimiters(s.headText); s.tail=delimiters(s.tailText);
        s.length=integer(j.value("length",2.),1,65536,"帧长须在 1–65536 字节之间");
        if (s.head.size()+s.tail.size()>size_t(s.length)) throw std::runtime_error("帧长需包含帧头和帧尾");
        if (j.contains("fields")) {
            const auto& input=j.at("fields");
            if (!input.is_array() || input.empty() || input.size()>maxChannels)
                throw std::runtime_error("请设置 1–32 个字段");
            s.fields.clear();
            for (const J& item:input) {
                Field f;
                f.type=indexOf(types,item.at("type").get<string>());
                f.at=integer(item.at("at").get<double>(),0,s.length-widths[f.type],
                    "CH"+to_string(s.fields.size()+1)+" 超出帧长，偏移从 0 开始计算");
                f.le=item.value("le",true); f.factor=item.value("factor",1.); f.bias=item.value("bias",0.);
                if (!std::isfinite(f.factor) || !std::isfinite(f.bias)) throw std::runtime_error("请填写数值倍率和偏置");
                s.fields.push_back(f);
            }
        } else if (s.length<2) throw std::runtime_error("默认 Int16 需要两字节");
        return s;
    }
    J json() const {
        J rows=J::array();
        for (const auto& f:fields)
            rows.push_back({{"at",f.at},{"type",types[f.type]},{"le",f.le},{"factor",f.factor},{"bias",f.bias}});
        return {{"format",formats[format]},{"tx",tx},{"split",splits[split]},{"line",endings[line]},
                {"prefix",prefix},{"length",length},{"head",headText},{"tail",tailText},{"fields",std::move(rows)}};
    }
};
struct Sample {
    int64_t seq,ms,axis;
    vector<double> values;
    double value(size_t i) const { return i<values.size() ? values[i] : missing; }
};
struct Samples {
    std::deque<Sample> rows;
    int64_t total=0,rejected=0;
    size_t channels=0;
    void add(int64_t ms, vector<double> values) {
        for (auto v:values) if (!std::isfinite(v)) { ++rejected;return; }
        auto axis=rows.empty()? ms : std::max(rows.back().axis,ms);
        channels=std::max(channels,values.size());
        rows.push_back({++total,ms,axis,std::move(values)});
        if (rows.size()>maxRows) rows.pop_front();
    }
};

// Decoders accept arbitrary serial read boundaries; only the terminating read
// determines a sample's timestamp. Bad delimited frames drain to the next mark.
struct Decoder {
    Bytes carry;
    uint32_t mark=0;
    bool overrun=false;
    void line(const Source& s, Samples& out, int64_t ms) {
        string_view text(reinterpret_cast<const char*>(carry.data()),carry.size());
        if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
        text=trim(text);
        if (text.empty()) return;
        int sep=s.split;
        if (s.format==Source::Fire) {
            auto i=text.rfind(':');
            if (!s.prefix.empty() && (i==text.npos || trim(text.substr(0,i))!=s.prefix)) return;
            if (i!=text.npos) text=trim(text.substr(i+1));
            sep=1;
        }
        constexpr string_view delimiters[]{" \t\r\n\v\f,;|",","," \t\r\n\v\f","\t",";","|"};
        vector<double> values;
        for (;;) {
            auto next=text.find_first_of(delimiters[sep]);
            double value;
            if (values.size()==maxChannels || !decimal(text.substr(0,next),value)) {++out.rejected;return;}
            values.push_back(value);
            if (next==text.npos) break;
            if (sep==0 || sep==2) {
                text=trim(text.substr(next));
                if (sep==0 && !text.empty() && string_view(",;|").find(text.front())!=text.npos)
                    text=trim(text.substr(1));
            } else text.remove_prefix(next+1);
        }
        out.add(ms,std::move(values));
    }
    void binary(const Source& s,Samples& out,const Packet& p) {
        carry.insert(carry.end(),p.bytes.begin(),p.bytes.end());
        size_t i=0;
        while (i<carry.size()) {
            if (!s.head.empty()) {
                i=std::find(carry.begin()+i,carry.end(),s.head[0])-carry.begin();
                if (i+s.head.size()>carry.size()) break;
                if (!std::equal(s.head.begin(),s.head.end(),carry.begin()+i)) { ++i; continue; }
            }
            if (i+s.length>carry.size()) break;
            if (!std::equal(s.tail.begin(),s.tail.end(),carry.begin()+i+s.length-s.tail.size())) {
                ++out.rejected; ++i; continue;
            }
            vector<double> values;values.reserve(s.fields.size());
            for (const auto& f:s.fields) values.push_back(f.read(carry.data()+i));
            out.add(p.ms,std::move(values)); i+=s.length;
        }
        carry.erase(carry.begin(),carry.begin()+i);
    }
    void feed(const Source& s,Samples& out,const Packet& p) {
        if (p.tx!=s.tx) return;
        if (s.format==Source::Binary) return binary(s,out,p);
        for (uint8_t b:p.bytes) {
            if (s.format==Source::Float) {
                if (carry.size()<maxChannels*4+4) carry.push_back(b); else overrun=true;
                mark=mark<<8 | b;
                if (mark!=0x0000807f || carry.size()<4) continue;
                if (overrun || carry.size()<8 || carry.size()%4) ++out.rejected;
                else {
                    vector<double> values;
                    for (size_t i=0;i<carry.size()-4;i+=4) values.push_back(Field{0,6}.read(carry.data()+i));
                    out.add(p.ms,std::move(values));
                }
                mark=0;
            } else {
                // FireWater in legacy profiles inherits the text line ending.
                bool end=(b==10 && s.line!=2)||(b==13 && s.line!=1);
                if (!end) {
                    if (carry.size()<4095) carry.push_back(b); else overrun=true;
                    continue;
                }
                if (overrun) ++out.rejected;
                else if (!carry.empty()) line(s,out,p.ms);
            }
            carry.clear();overrun=false;
        }
    }
};
struct Channel {
    string name,unit;
    Color color;
    bool visible=true;
};
string colorHex(Color c) {
    char buf[10];
    std::snprintf(buf,sizeof buf,"#%06x",unsigned(c));
    return buf;
}
string safeTitle(const Channel& c) {
    string s=c.name;
    if (!c.unit.empty()) s+=" ("+c.unit+")";
    string q="\"";
    if (!s.empty() && string_view("=+-@").find(s.front())!=string_view::npos) q+="'";
    for (char ch:s) { if (ch=='"') q+='"'; q+=ch; }
    return q+'"';
}
struct TextField {
    string at="0",factor="1",bias="0";
    int type=3,endian=0;
};
struct SourceForm {
    int format=0,dir=0,split=0,line=0,scroll=0;
    string prefix,head,tail,length,error;
    vector<TextField> fields;
    explicit SourceForm(const Source& s) :
        format(s.format),dir(s.tx),split(s.split),line(s.line),prefix(s.prefix),
        head(s.headText),tail(s.tailText),length(to_string(s.length)) {
        for (const auto& f:s.fields) fields.push_back({to_string(f.at),number(f.factor),number(f.bias),f.type,!f.le});
    }
    Source value(const Source& original) const {
        J j=original.json(); j["tx"]=bool(dir); j["format"]=formats[format];
        if (format==Source::Text) {j["split"]=splits[split]; j["line"]=endings[line];}
        if (format==Source::Fire) j["prefix"]=string(trim(prefix));
        if (format==Source::Binary) {
            double n;
            if (!decimal(length,n)) throw std::runtime_error("请填写帧长");
            j["length"]=n; j["head"]=string(trim(head)); j["tail"]=string(trim(tail)); j["fields"]=J::array();
            for (const auto& f:fields) {
                double at,factor,bias;
                if (!decimal(f.at,at) || !decimal(f.factor,factor) || !decimal(f.bias,bias))
                    throw std::runtime_error("请填写数值偏移、倍率和偏置");
                j["fields"].push_back({{"type",types[f.type]},{"le",!f.endian},{"at",at},{"factor",factor},{"bias",bias}});
            }
        }
        return Source::from(j);
    }
};

struct Stats {
    double lo=0,hi=0;
    long double avg=0;
    size_t n=0;
    void add(double v) {
        if (!n) lo=hi=v;
        else {lo=std::min(lo,v);hi=std::max(hi,v);}
        avg+=(v-avg)/++n;
    }
};
double fraction(long double n,long double lo,long double hi) {
    return lo==hi?.5:double((n-lo)/(hi-lo));
}
struct Tick { string label; double pos; };
vector<Tick> makeTicks(long double lo,long double hi,int count,bool unlabeled) {
    vector<Tick> ticks;
    if (unlabeled || hi<=lo) {
        for (int i=0;i<=count;++i) ticks.push_back({"",double(i)/count});
        return ticks;
    }
    long double target=(hi-lo)/count, scale=std::pow(10.L,std::floor(std::log10(target)));
    long double step=10*scale;
    for (double k:{1.,2.,2.5,5.,10.}) {
        if (k*scale>=target*.85) {step=k*scale;break;}
    }
    long double start=std::ceil(lo/step)*step;
    for (int i=0;i<count+2;++i) {
        long double v=start+step*i;
        if (v>hi) break;
        ticks.push_back({std::abs(v)<step*1e-9?"0":number(double(v),12),1-fraction(v,lo,hi)});
    }
    return ticks;
}
void dashed(UI& u,float x,float y,float length,bool vertical,Color c) {
    for (float d=0;d<length;d+=7) {
        float end=std::min(length,d+3);
        if (vertical) u.line(x,y+d,x,y+end,c);
        else u.line(x+d,y,x+end,y,c);
    }
}
bool tool(UI& u,R r,const string& icon,const string& label,const string& tip="",bool active=false) {
    bool hit=u.button(r,"",active?3:2,true,tip);
    auto color=active?u.c.action:u.c.sub;
    float x=r.x+(label.empty()?0:4);
    u.icon({x,r.y,label.empty()?r.w:20,r.h},icon,color);
    if (!label.empty()) u.text({x+23,r.y,r.w-28,r.h},label,color);
    return hit;
}
// Scrolling is row-based: even the first and last editable rows are never cropped.
void rowScroll(UI& u,R rect,int& start,int n,int fit) {
    int limit=std::max(0,n-fit);
    if (u.over(rect) && u.wheel) {start-=u.wheel;u.wheel=0;}
    start=clamp(start,0,limit);
    if (!limit) return;
    R track{rect.right()-9,rect.y,9,rect.h};
    float h=std::max(17.f,track.h*fit/n);
    if (u.over(track)) {
        u.hand();
        if (u.down || u.hit(track))
            start=clamp(int(std::round((u.my-track.y-h*.5f)/(track.h-h)*limit)),0,limit);
    }
    u.fill({track.x+2,track.y+(track.h-h)*start/limit,5,h},u.c.edge,2.5f);
}
bool pickColor(Color initial,Color& out) {
    static COLORREF swatches[16]{};
    CHOOSECOLORW cc{};
    cc.lStructSize=sizeof cc;cc.hwndOwner=GetActiveWindow();cc.lpCustColors=swatches;
    cc.rgbResult=RGB(initial>>16,initial>>8,initial);
    cc.Flags=CC_RGBINIT|CC_FULLOPEN;
    if (!ChooseColorW(&cc)) return false;
    out=(GetRValue(cc.rgbResult)<<16)|(GetGValue(cc.rgbResult)<<8)|GetBValue(cc.rgbResult);
    return true;
}
// Name and unit edits are UTF-8; never clip inside a multi-byte character.
void limitText(string& text,size_t maxChars) {
    size_t count=0;
    for (size_t i=0;i<text.size();++i) {
        if ((text[i]&0xc0)!=0x80 && ++count>maxChars) {text.resize(i);break;}
    }
}
} // namespace

struct Plot::State {
    Source source;
    Decoder decoder;
    std::deque<Packet> history;
    size_t rawBytes=0;
    Samples data;
    std::optional<Samples> frozen;
    std::array<Channel,maxChannels> channels;
    int range=1,scroll=0;
    bool separate=false;
    double zoom=0,offset=0;
    int64_t locked=0;
    struct Drag {float x;double offset;bool moved=false;};
    std::optional<Drag> drag;
    std::optional<SourceForm> form;
    string editing;

    explicit State(const J& saved) {
        for (size_t i=0;i<maxChannels;i++) channels[i]={"CH"+to_string(i+1),"",colors[i%8]};
        if (!saved.is_object()) return;
        try { if (saved.contains("source")) source=Source::from(saved.at("source")); }
        catch(const std::exception&){source=Source{};}
        if (saved.contains("range")) {
            const auto& r=saved.at("range");
            auto v=r.is_string()?r.get<string>():r.dump();
            auto it=std::find(ranges.begin(),ranges.end(),v);
            if (it!=ranges.end()) range=int(it-ranges.begin());
        }
        separate=saved.contains("separate") && saved["separate"]==true;
        if (!saved.contains("channels") || !saved["channels"].is_array()) return;
        const auto& arr=saved["channels"];
        for (size_t i=0;i<std::min(maxChannels,arr.size());++i) {
            const J& a=arr[i]; Channel& c=channels[i];
            if (!a.is_object()) continue;
            if (a.contains("name") && a["name"].is_string() && a["name"]!="") c.name=a["name"].get<string>();
            if (a.contains("unit") && a["unit"].is_string()) c.unit=a["unit"].get<string>();
            limitText(c.name,24);limitText(c.unit,12);
            c.visible=!a.contains("visible") || a["visible"]!=false;
            if (a.contains("color") && a["color"].is_string()) {
                string hex=a["color"];
                if (hex.size()!=7 || hex[0]!='#') continue;
                Color v;
                auto res=std::from_chars(hex.data()+1,hex.data()+7,v,16);
                if (res.ec==std::errc{} && res.ptr==hex.data()+7) c.color=v;
            }
        }
    }
    const Samples& shown() const {return frozen?*frozen:data;}
    Color ink(size_t i, bool dark) const {
        const Color c=channels[i].color;
        return !dark && c==colors[i%8] ? light[i%8] : c;
    }
    void resetView() {zoom=offset=0;locked=0;drag.reset();}
    void resetRead() {
        data={};frozen.reset();decoder={};scroll=0;resetView();
    }
    void configure(Source next) {
        if (source.json()==next.json()) return;
        source=std::move(next);resetRead();
        for (const auto& p:history) decoder.feed(source,data,p);
    }
    void pause() {
        if (frozen) frozen.reset();
        else frozen=data;
        offset=0;locked=0;
    }
    void drawChart(UI&,R,R,int,bool);
    void drawForm(UI&,R);
};

Plot::Plot():state(std::make_unique<State>(J{})){}
Plot::~Plot()=default;
Plot::Plot(Plot&&) noexcept=default;
Plot& Plot::operator=(Plot&&) noexcept=default;
void Plot::init(const J& saved) {state=std::make_unique<State>(saved);}
void Plot::push(const Packet& p) {
    if (p.bytes.empty()) return;
    auto& s=*state;
    s.history.push_back({p.ms,p.tx,Bytes(p.bytes.end()-std::min(maxRaw,p.bytes.size()),p.bytes.end())});
    s.rawBytes+=s.history.back().bytes.size();
    while (s.rawBytes>maxRaw || s.history.size()>4096) {
        s.rawBytes-=s.history.front().bytes.size();s.history.pop_front();
    }
    s.decoder.feed(s.source,s.data,p);
}
void Plot::clear() {
    state->history.clear();state->rawBytes=0;state->resetRead();
}
size_t Plot::sampleCount() const {return state->shown().rows.size();}
size_t Plot::channelCount() const {return state->shown().channels;}
J Plot::settings() const {
    J channels=J::array();
    for (const auto& c:state->channels) channels.push_back({
        {"name",c.name},{"unit",c.unit},{"color",colorHex(c.color)},{"visible",c.visible}});
    return {{"source",state->source.json()},{"channels",std::move(channels)},
            {"range",ranges[state->range]},{"separate",state->separate}};
}
std::string Plot::csv() const {
    if (!sampleCount()) return {};
    string out="序号,接收或发送时间 (Unix ms)";
    auto count=channelCount();
    for (size_t i=0;i<count;i++) out+=","+safeTitle(state->channels[i]);
    out+="\r\n";
    for (const auto& row:state->shown().rows) {
        out+=to_string(row.seq)+","+to_string(row.ms);
        for (size_t i=0;i<count;i++) {
            out+=',';
            if (i<row.values.size()) out+=number(row.values[i]);
        }
        out+="\r\n";
    }
    return out;
}

void Plot::State::drawChart(UI& u,R stage,R table,int fit,bool shortRows) {
    const auto& c=u.c;
    const bool compact=stage.w<=750;
    const float leftPad=compact?11:17;
    float topH=compact?35:37,infoH=shortRows?25:32;
    R canvas{stage.x,stage.y+topH,stage.w,stage.h-topH-infoH};
    R info{stage.x,canvas.bottom(),stage.w,infoH};
    u.fill(stage,c.term);
    u.line(stage.x,stage.y,stage.right(),stage.y,c.rule);
    u.line(info.x,info.y,info.right(),info.y,c.rule);
    u.line(table.x,table.y,table.right(),table.y,c.rule);
    float tx=stage.right()-leftPad-284,ty=stage.y+7;
    if (u.check({tx,ty,84,27},"独立纵轴",separate)) u.changed();
    if (u.combo({tx+88,ty,101,27},rangeNames,range)) { resetView();u.changed(); }
    bool minus=tool(u,{tx+195,ty,27,27},"zoom-out","","缩小");
    bool plus=tool(u,{tx+226,ty,27,27},"zoom-in","","放大");
    if (tool(u,{tx+257,ty,27,27},"scan","","重置视图")) resetView();
    if (u.dbl && u.over(canvas)) {resetView();u.clicked=false;u.redraw();}

    // Read the geometry before any pause can replace the current data source.
    const auto& all=shown().rows;
    const int preset=std::stoi(ranges[range]);
    const bool clockMode=preset>0 && (all.empty() || all.front().axis!=all.back().axis);
    auto axis=[clockMode](const Sample& item){return clockMode?item.axis:item.seq;};
    double distance=all.empty()?0:double(axis(all.back())-axis(all.front()));
    double span=zoom>0 ? zoom : (clockMode?preset:(preset<0?-preset-1:std::max(1.,distance)));
    float left=canvas.x+45, right=canvas.right()-17;
    float top=canvas.y+12,bottom=canvas.bottom()-27;
    if (u.over(canvas)) {
        u.hand();
        if (u.pressed && !u.dbl) drag=Drag{u.mx,offset};
    }
    if (drag && (drag->moved || std::abs(u.mx-drag->x)>3)) {
        drag->moved=true;
        if (!frozen) pause();
        offset=clamp(drag->offset+(u.mx-drag->x)*span/(right-left),0.,std::max(0.,distance-span));
        locked=0;
    }
    bool click=u.hit(canvas);
    if (drag && drag->moved) click=false;
    if (u.released || !u.down) drag.reset();
    if (distance>0 && (plus || minus || (u.wheel && u.over(canvas)))) {
        double factor=plus?.65:minus?1.5:(u.wheel>0?.7:1.45);
        double center=plus||minus?1:clamp((u.mx-left)/(right-left),0.f,1.f);
        double limit=std::max(distance,clockMode?double(preset):1000.);
        zoom=clamp(std::round(span*factor),std::min(10.,distance),limit);
        double shift=clamp(offset+(span-zoom)*(1-center),0.,std::max(0.,distance-zoom));
        if (shift && !frozen) pause();
        offset=shift;span=zoom;u.wheel=0;
    }
    string flag=string(frozen?"已暂停":"跟随")+" · "+to_string(all.size())+" 点";
    u.text({stage.x+leftPad,ty,135,27},flag,c.sub,12);
    if (shown().rejected) u.text({stage.x+leftPad+126,ty,tx-stage.x-leftPad-130,27},
        "忽略 "+to_string(shown().rejected)+" 帧",c.cr,12);

    // The statistics, rendered lines and cursor all refer to exactly this viewport.
    const double end=(all.empty()?0:axis(all.back()))-offset,start=end-span;
    auto first=std::lower_bound(all.begin(),all.end(),start,[&](const Sample& p,double v){return axis(p)<v;});
    auto finish=std::upper_bound(first,all.end(),end,[&](double v,const Sample& p){return v<axis(p);});
    auto count=std::max({size_t(1),shown().channels,source.format==Source::Binary?source.fields.size():size_t(0)});
    std::array<Stats,maxChannels> stats{};
    for(auto it=first;it!=finish;++it)
        for(size_t i=0;i<it->values.size();++i) stats[i].add(it->values[i]);
    vector<size_t> active;
    long double lo=0,hi=1;
    for(size_t i=0;i<count;i++) if (channels[i].visible && stats[i].n) {
        if(active.empty()) {lo=stats[i].lo;hi=stats[i].hi;}
        else {lo=std::min(lo,(long double)stats[i].lo);hi=std::max(hi,(long double)stats[i].hi);}
        active.push_back(i);
    }
    auto margin=hi==lo?std::max(.5L,std::abs(lo)*.1L):(hi-lo)*.08L;
    lo-=margin;hi+=margin;
    auto labels=makeTicks(lo,hi,clamp(int(canvas.h/49),2,9),separate||active.empty());
    if (separate || active.empty()) left=canvas.x+17;
    else for (const auto& t:labels) left=std::max(left,canvas.x+u.measure(t.label,12,false,true)+21);
    auto x=[&](const Sample& row) {return float(left+(right-left)*(axis(row)-start)/span);};
    auto y=[&](double v,size_t i){
        auto k=separate?.07+.86*fraction(v,stats[i].lo,stats[i].hi):fraction(v,lo,hi);
        return float(bottom-(bottom-top)*k);
    };
    auto grid=u.dark?0x30415au:0xccd7e6u;
    auto tick=u.dark?0xa6b7ceu:0x526683u;
    u.clip(canvas);
    for(const auto& t:labels) {
        float yy=top+(bottom-top)*float(t.pos);
        dashed(u,left,yy,right-left,false,grid);
        if (!t.label.empty()) u.text({canvas.x,yy-9,left-canvas.x-8,18},t.label,tick,12,false,2,true);
    }
    int divs=std::max(2,int((right-left)/(clockMode?156:104)));
    for(int i=0;i<=divs;++i) {
        float xx=left+(right-left)*i/divs;
        dashed(u,xx,top,bottom-top,true,grid);
        int64_t value=std::llround(start+span*i/divs);
        if(!all.empty() && (clockMode||value>0)) {
            int align=i==0?0:i==divs?2:1;
            u.text({xx-align*52,bottom+4,104,20},clockMode?timestamp(value):"#"+to_string(value),tick,12,false,align,true);
        }
    }
    for (size_t i:active) {
        Color color=ink(i,u.dark);
        float prevX=0,prevY=0;
        bool connected=false;
        for (auto it=first;it!=finish;) {
            if (i>=it->values.size()) {connected=false;++it;continue;}
            float xx=x(*it),yy=y(it->values[i],i);
            if(connected) u.line(prevX,prevY,xx,yy,color,1.8f);
            else u.circle(xx,yy,.9f,color);
            // Keep extrema when a narrow spike and its neighbours share a pixel.
            float minY=yy,maxY=yy,finalY=yy;
            ++it;
            while(it!=finish && i<it->values.size() && std::floor(x(*it))==std::floor(xx)) {
                finalY=y(it->values[i],i);
                minY=std::min(minY,finalY); maxY=std::max(maxY,finalY);++it;
            }
            if(minY!=maxY) u.line(xx,minY,xx,maxY,color,1.8f);
            connected=true;prevX=xx;prevY=finalY;
        }
        if (connected) u.circle(prevX,prevY,3,color);
    }
    const Sample* point=nullptr;
    if (click && locked) {locked=0;click=false;}
    if (!active.empty() && (locked || (u.over(canvas) && !(drag && drag->moved)))) {
        float at=clamp(u.mx,left,right);
        for(auto it=first;it!=finish;++it) {
            if(locked) {
                if(it->seq==locked) {point=&*it;break;}
            } else if(!point || std::abs(x(*it)-at)<=std::abs(x(*point)-at)) point=&*it;
        }
        if(point) {
            if(click) locked=point->seq;
            float xx=x(*point);
            dashed(u,xx,top,bottom-top,true,u.dark?0xd7e5fa:0x465878);
            for (size_t i:active) if (i<point->values.size()) {
                float yy=y(point->values[i],i);
                u.circle(xx,yy,5,c.term);u.circle(xx,yy,4,ink(i,u.dark));
            }
        } else locked=0;
    }
    if(active.empty()) {
        static const string hints[]{"每行一组数字，例如 1,2,3，末尾加换行",
            "逗号分隔的数值行，例如 data:1,2,3，末尾加 LF","小端 Float32 数组，帧尾 00 00 80 7F",
            "按设定的帧头、帧长和字段偏移解析数据"};
        string headline=all.empty() ? (source.tx?"等待发送数据":"等待接收数据") :
            (first==finish?"当前范围内没有采样点":"通道已隐藏");
        string hint=all.empty()? hints[source.format] : (first==finish?"双击图表重置视图":"勾选下方通道即可显示");
        float mid=(top+bottom)*.5f;
        u.fill({canvas.x+canvas.w*.5f-178,mid-29,356,58},c.term,8,.87f);
        u.text({canvas.x,mid-25,canvas.w,23},headline,c.data,16,true,1);
        u.text({canvas.x,mid+2,canvas.w,22},hint,c.faded,13,false,1);
    }
    u.unclip();
    string caption=point ? string(locked?"锁定 #":"游标 #")+to_string(point->seq)+"　"+timestamp(point->ms) :
        (zoom>0?(clockMode?number(span/1000,7)+" 秒":to_string(int(span)+1)+" 点")+" · ":"")+"统计当前视窗";
    u.text({info.x+leftPad,info.y,info.w-295,info.h},caption,c.sub,12);
    u.text({info.right()-296,info.y,296-leftPad,info.h},"滚轮缩放 · 拖动平移 · 单击锁定游标",c.faded,12,false,2);

    float headH=shortRows?28:32, rowH=shortRows?32:36;
    rowScroll(u,table,scroll,int(count),fit);
    R head{table.x,table.y,table.w,headH};
    u.fill(head,c.low);
    u.line(head.x,head.bottom(),head.right(),head.bottom(),c.edge);
    string names[]{"通道","单位","游标值","最新值","最小值","最大值","平均值"};
    float gap=compact?3:5, pad=compact?10:15;
    float usable=table.w-2*pad-gap*6;
    float nameW=std::max(106.f,usable*1.5f/7.2f),unitW=std::max(55.f,usable*.7f/7.2f);
    float valW=(usable-nameW-unitW)/5;
    auto cell=[&](int col,int line) {
        float x=table.x+pad;
        if (col>0) x+=nameW+gap;
        if (col>1) x+=unitW+gap+(valW+gap)*(col-2);
        return R{x,table.y+(line<0?0:headH+line*rowH),col==0?nameW:col==1?unitW:valW,line<0?headH:rowH};
    };
    for (int k=0;k<7;k++) u.text(cell(k,-1),names[k],c.sub,12,false,k<2?0:2);
    if (u.pressed || u.wheel || form) editing.clear();
    for(int line=0;line<fit && line+scroll<int(count);++line) {
        size_t i=line+scroll;
        Channel& ch=channels[i];
        R name=cell(0,line),unit=cell(1,line);
        u.line(table.x,name.bottom(),table.right(),name.bottom(),c.soft);
        if (u.check({name.x,name.y,17,name.h},"",ch.visible)) u.changed();
        R picker{name.x+18,name.y,20,rowH};
        u.fill({picker.x+1,name.y+(rowH-12)/2,17,12},ink(i,u.dark),3);
        if (u.over(picker)) {u.hand();u.tooltip("选择通道颜色");}
        if (u.hit(picker) && pickColor(ink(i,u.dark),ch.color)) u.changed();
        auto editCell=[&](R box,string id,string& value,bool isName) {
            if (u.over(box) && (u.clicked||u.pressed)) editing=id;
            string placeholder=isName?"CH"+to_string(i+1):"—";
            if (!form && (editing==id || u.over(box))) {
                if (u.edit({box.x,box.y+(rowH-27)/2,box.w,27},id,value,placeholder)) {
                    limitText(value,isName?24:12); u.changed();
                }
            } else {
                value=string(trim(value));
                if (isName && value.empty()) value=placeholder;
                u.text({box.x+4,box.y,box.w-4,box.h},value.empty()?placeholder:value,isName?c.text:c.mute,13);
            }
        };
        string id="plot-channel-"+to_string(i);
        editCell({name.x+40,name.y,name.w-40,name.h},id+"-name",ch.name,true);
        editCell(unit,id+"-unit",ch.unit,false);
        auto& s=stats[i];
        double values[]{point?point->value(i):missing,first!=finish?(finish-1)->value(i):missing,
                        s.n?s.lo:missing,s.n?s.hi:missing,s.n?double(s.avg):missing};
        for(int k=0;k<5;k++) {
            R box=cell(k+2,line);
            u.text(box,number(values[k],7),k?c.text:c.action,compact?12:14,false,2,true);
            if (u.over(box) && std::isfinite(values[k])) u.tooltip(number(values[k]));
        }
    }
}

void Plot::State::drawForm(UI& u,R area) {
    auto& f=*form;
    const auto& c=u.c;
    bool compact=area.h<460;
    float w=std::min(615.f,area.w-16),pad=compact?14:18,gap=compact?7:12;
    float heading=compact?37:46,footer=compact?46:56,fieldH=compact?31:50,rowH=compact?31:36;
    float fixed=heading+gap+fieldH+gap+fieldH+5+21+22+30+22+footer+gap;
    int fit=clamp(int((area.h-12-fixed)/rowH),1,8);
    int shown=clamp(int(f.fields.size()),1,fit);
    float h=f.format==Source::Binary ? fixed+shown*rowH :
        heading+gap+fieldH+gap+(f.format==Source::Float?0:fieldH+gap)+51+footer+gap;
    R box{area.x+(area.w-w)/2,area.y+(area.h-h)/2,w,h};
    float x=box.x+pad, y=box.y+heading+gap, usable=box.w-2*pad;
    u.fill(area,0x0d1729,8,.32f);
    u.fill(box,c.bg,10);u.stroke(box,c.edge,10);
    u.text({x,box.y,usable-40,heading},"波形数据源",c.text,15,true);
    R close{box.right()-40,box.y+(heading-28)/2,28,28};
    if (u.esc || (!u.over(box) && u.hit(area)) || tool(u,close,"x","","关闭")) {
        form.reset();u.redraw();return;
    }
    u.line(box.x,box.y+heading,box.right(),box.y+heading,c.edge);
    auto labeled=[&](const string& label,float at,float width,float labelWidth=62) {
        R caption{at,y,compact?labelWidth:width,compact?fieldH:18.f};
        u.text(caption,label,c.sub,12.5f);
        return compact?R{at+labelWidth,y,width-labelWidth,29}:R{at,y+20,width,30};
    };
    float half=(usable-gap)/2;
    if (u.combo(labeled("数据方向",x,half),{"RX · 接收","TX · 发送"},f.dir)) f.error.clear();
    if (u.combo(labeled("数据格式",x+half+gap,half),formatsCN,f.format)) {
        f.error.clear();u.redraw();return;
    }
    y+=fieldH+gap;
    if (f.format==Source::Text) {
        u.combo(labeled("分隔符",x,half),{"自动识别","逗号","空格","制表符","分号","竖线"},f.split);
        u.combo(labeled("行结束符",x+half+gap,half),{"CR、LF 或 CRLF","LF","CR"},f.line);
        y+=fieldH+gap;
    }
    if (f.format==Source::Fire) {
        u.edit(labeled("前缀过滤",x,usable),"plot-prefix",f.prefix,"留空接收全部；无需输入冒号");
        y+=fieldH+gap;
    }
    if (f.format==Source::Binary) {
        float third=(usable-2*gap)/3;
        u.edit(labeled("总帧长（字节）",x,third,88),"plot-length",f.length,"字节");
        u.edit(labeled("帧头（HEX）",x+third+gap,third,78),"plot-head",f.head,compact&&third<174?"可选":"可选，AA 55");
        u.edit(labeled("帧尾（HEX）",x+2*(third+gap),third,78),"plot-tail",f.tail,compact&&third<174?"可选":"可选，0D 0A");
        y+=fieldH+5;
        u.text({x,y,usable,21},"偏移从帧头第 0 字节算起。显示值 = 解析值 × 倍率 + 偏置。",c.mute,12);
        y+=21;
        float base=(usable-42-29-6*5)/5.25f;
        float widthsUI[]{42,base,base*1.25f,base,base,base,29};
        auto fieldBox=[&](int k,int row) {
            float pos=x;
            for(int i=0;i<k;++i) pos+=widthsUI[i]+5;
            float size=row<0?22.f:rowH-4;
            return R{pos,row<0?y:y+24+rowH*row,widthsUI[k],size};
        };
        string labels[]{"通道","偏移","类型","字节序","倍率","偏置"};
        for (int k=0;k<6;k++) u.text(fieldBox(k,-1),labels[k],c.sub,12);
        rowScroll(u,{x,y+22,usable+12,shown*rowH},f.scroll,int(f.fields.size()),fit);
        for(int i=0;i<shown && f.scroll+i<int(f.fields.size());i++) {
            int idx=f.scroll+i;
            auto& field=f.fields[idx];
            string prefix="plot-field-"+to_string(idx);
            u.text(fieldBox(0,i),"CH"+to_string(idx+1),c.sub,12);
            u.edit(fieldBox(1,i),prefix+"-at",field.at,"0");
            u.combo(fieldBox(2,i),types,field.type);
            u.combo(fieldBox(3,i),{"小端","大端"},field.endian);
            u.edit(fieldBox(4,i),prefix+"-factor",field.factor,"1");
            u.edit(fieldBox(5,i),prefix+"-bias",field.bias,"0");
            if(tool(u,fieldBox(6,i),"x","","删除字段")) {
                f.fields.erase(f.fields.begin()+idx);f.error.clear();u.redraw();return;
            }
        }
        y+=22+shown*rowH;
        if (u.button({x,y,103,29},"＋ 添加字段",2)) {
            if(f.fields.size()>=maxChannels) f.error="最多 32 个字段";
            else {
                TextField next;
                if(!f.fields.empty()) {
                    const auto& last=f.fields.back();
                    double at=0;
                    if(decimal(last.at,at) && at>=0 && at<65536) next.at=to_string(int(at)+widths[last.type]);
                    next.type=last.type;
                }
                f.fields.push_back(next);f.scroll=std::max(0,int(f.fields.size())-fit);f.error.clear();u.redraw();
            }
        }
        y+=30;
    } else {
        static const string hints[]{"每行一组数值，按列分配通道。最多 32 个通道。",
            "每行一组数值，例如 data:1,2,3 或 1,2,3。沿用文本行结束符。",
            "小端 Float32 数组，以 00 00 80 7F 结束。每帧最多 32 个数值。"};
        u.text({x,y,usable,24},hints[f.format],c.sub,12.5f);y+=29;
    }
    u.text({x,y,usable,22},"修改后重算最近的原始数据（最多 1 MiB、4096 个数据块），保留最近 20,000 个采样点。",c.mute,12);
    y=box.bottom()-footer;
    u.line(box.x,y,box.right(),y,c.edge);
    u.text({x,y,usable-151,footer},f.error,c.red,12.5f);
    if (u.button({x+usable-144,y+(footer-32)/2,65,32},"取消",2)) {
        form.reset();u.redraw();return;
    }
    if (u.button({x+usable-71,y+(footer-32)/2,71,32},"应用",1)) {
        try {
            configure(f.value(source));
            form.reset();u.changed();
        } catch(const std::exception& e) {f.error=e.what();u.redraw();}
    }
}

void Plot::draw(UI& u,R area) {
    auto& s=*state;
    auto& c=u.c;
    bool compact=area.w<=750,shortBox=area.h<=420;
    float pad=compact?11:15,barH=shortBox?43:compact?49:53;
    R bar{area.x,area.y,area.w,barH};
    R select{bar.x+pad,bar.y+(barH-32)/2,180,32};
    // Only the form consumes pointer/keyboard input while it covers the chart.
    const auto mx=u.mx,my=u.my;
    if (s.form) u.mx=u.my=-1000;
    u.fill(area,c.bg,8);
    u.line(area.x,area.y,area.right(),area.y,c.soft);
    if (u.button(select,"",0)) {s.drag.reset();s.form.emplace(s.source);u.redraw();}
    u.icon({select.x+8,select.y,20,select.h},"sliders-horizontal",c.action,16);
    u.text({select.x+35,select.y,select.w-56,select.h},
        string(s.source.tx?"TX":"RX")+" · "+formatsCN[s.source.format],c.text,13);
    u.icon({select.right()-24,select.y,20,select.h},"chevron-down",c.sub,13);
    float x=bar.right()-pad-240,y=bar.y+(barH-30)/2;
    if(tool(u,{x,y,69,30},s.frozen?"play":"pause",s.frozen?"继续":"暂停","",s.frozen.has_value())) {
        s.pause();u.redraw();
    }
    if(tool(u,{x+74,y,94,30},"download","导出 CSV")) {
        if(!sampleCount()) u.toast("暂无可导出的波形数据");
        else {
            auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            if(u.save("PortScope-wave-"+to_string(ms)+".csv",csv()))
                u.toast("已导出 "+to_string(sampleCount())+" 个采样点");
        }
    }
    if(tool(u,{x+174,y,66,30},"trash-2","清空")) {clear();u.redraw();}
    int count=int(std::max({size_t(1),channelCount(),s.source.format==Source::Binary?s.source.fields.size():size_t(0)}));
    float rowH=shortBox?32:36,headH=shortBox?28:32;
    float maxTable=shortBox?93:clamp(.30f*area.h,104.f,230.f);
    int fit=clamp(int((maxTable-headH+1)/rowH),1,count);
    float tableH=headH+fit*rowH;
    R table{area.x,area.bottom()-tableH,area.w,tableH};
    R stage{area.x,bar.bottom(),area.w,table.y-bar.bottom()};
    s.drawChart(u,stage,table,fit,shortBox);
    if (s.form) {u.mx=mx;u.my=my;s.drawForm(u,area);}
}
