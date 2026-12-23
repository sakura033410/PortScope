#include "protocol.hpp"
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <optional>
#include <span>
#include <stdexcept>
#include <unordered_map>

namespace proto {
using std::string;
using std::vector;
using std::to_string;
using Span = std::span<const uint8_t>;
constexpr size_t limit = 65536;
enum Mode {Raw, Custom, Modbus, AT};
enum Split {PacketMode, Idle, Fixed, Delimiter, Marks, RTU, Line};
const vector<string> modeKeys{"raw","custom","modbus","at"};
const vector<string> modeNames{"无 · 原始字节","自定义字段","Modbus RTU","AT 指令"};
const vector<string> splitKeys{"packet","idle","fixed","delimiter","marks","rtu","line"};
const vector<string> splitNames{"不分包","接收超时","固定长度","分隔符","帧头与帧尾","RTU 自动","AT 自动换行"};
const vector<string> types{"UINT8","INT8","UINT16","INT16","UINT32","INT32","FLOAT32","FLOAT64"};
const int widths[]{1,1,2,2,4,4,4,8};
const char* operation(int c) {
    switch(c){
        case 1:return "读线圈"; case 2:return "读离散输入";
        case 3:return "读保持寄存器"; case 4:return "读输入寄存器";
        case 5:return "写单个线圈"; case 6:return "写单个寄存器";
        case 15:return "写多个线圈"; case 16:return "写多个寄存器";
        default:return "未知功能";
    }
}
const char* exceptionText(int code) {
    switch(code){
        case 1:return "非法功能";case 2:return "非法地址";case 3:return "非法数据值";
        case 4:return "设备故障";case 5:return "已确认";case 6:return "设备忙";
        case 8:return "存储校验错误";case 10:return "网关路径不可用";case 11:return "目标设备无响应";
        default:return "未定义";
    }
}
int64_t now(){
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
string stamp(int64_t ms,bool date=false){
    std::time_t t=ms/1000;
    std::tm d{};
    localtime_s(&d,&t);
    char buf[50];
    auto n=std::strftime(buf,sizeof(buf),date?"%Y-%m-%d %H:%M:%S":"%H:%M:%S",&d);
    std::snprintf(buf+n,sizeof(buf)-n,".%03d",int(ms%1000));
    return buf;
}
string digits(int n,int width=4){
    char buf[16];std::snprintf(buf,sizeof(buf),"%0*X",width,n);return buf;
}
string address(int n){return "0x"+digits(n);}
int u16(Span b,int pos){return b[pos]*256+b[pos+1];}
string toHex(Span b){return hex(Bytes(b.begin(),b.end()));}
int indexOf(const vector<string>& a,const string& key){
    const auto it=std::find(a.begin(),a.end(),key);
    return it==a.end()?-1:int(it-a.begin());
}
string trim(const string& s){
    auto a=s.find_first_not_of(" \t\r\n\v\f");
    if(a==string::npos)return {};
    return s.substr(a,s.find_last_not_of(" \t\r\n\v\f")-a+1);
}
// Do not split a UTF-8 code point when enforcing the editor's character limits.
string prefix(const string& s,size_t count){
    for(size_t i=0;i<s.size();++i)
        if((s[i]&0xc0)!=0x80 && count--==0)return s.substr(0,i);
    return s;
}
string readText(const Bytes& bytes){
    string out;
    for(unsigned char c:decode(bytes,"UTF-8")){
        if((c<32 && c!=9 && c!=10 && c!=13)||c==127)out+="·";
        else out+=char(c);
    }
    return out;
}
string decimal(double v){
    char out[64];
    auto result=std::to_chars(out,out+sizeof out,v,std::chars_format::general,
                               std::trunc(v)==v?16:10);
    return string(out,result.ptr);
}
double number(const string& input,const string& label,double min,double max,bool whole=true){
    auto s=trim(input);
    char* end=nullptr;
    auto v=std::strtod(s.c_str(),&end);
    if(s.empty()||end!=s.data()+s.size()||!std::isfinite(v)||v<min||v>max||(whole&&std::trunc(v)!=v))
        throw std::runtime_error(label+"应为 "+decimal(min)+"–"+decimal(max)+(whole?" 的整数":" 的数值"));
    return v;
}
string attr(const J& obj,const char* key,const string& fallback={}){
    auto it=obj.find(key);
    if(it==obj.end())return fallback;
    if(it->is_string())return it->get<string>();
    return it->is_number()?it->dump():fallback;
}
Bytes marker(const string& text){
    try{
        auto data=parseHex(text);
        if(!data.empty()&&data.size()<=32)return data;
    }catch(const std::exception&){}
    throw std::runtime_error("请填写 1–32 字节的 HEX 值，例如 0D 0A。");
}

struct Framing {
    int method=PacketMode,ms=50,length=8;
    bool slave=false;
    Bytes delimiter{10},header{170,85},tail{13,10};
    explicit Framing(int mode=Raw):method(mode==Modbus?RTU:mode==AT?Line:PacketMode){}
    void read(const J& j,int mode){
        method=indexOf(splitKeys,attr(j,"method",splitKeys[method]));
        if(method<0||(method==RTU&&mode!=Modbus)||(method==Line&&mode!=AT))
            throw std::runtime_error("请选择分包方式");
        ms=int(number(attr(j,"ms","50"),"静默时间",1,60000));
        length=int(number(attr(j,"length","8"),"帧长度",1,limit));
        delimiter=marker(attr(j,"delimiter","0A"));
        header=marker(attr(j,"header","AA 55"));
        tail=marker(attr(j,"tail","0D 0A"));
        slave=j.value("slave",false);
    }
    J json()const{
        return {{"method",splitKeys[method]},{"ms",ms},{"length",length},{"delimiter",hex(delimiter)},
                {"header",hex(header)},{"tail",hex(tail)},{"slave",slave}};
    }
};
struct Field {
    string name="字段 1",unit;
    int offset=0,type=2;
    bool big=false;
    double scale=1,bias=0;
    J json()const{
        return {{"name",name},{"offset",offset},{"unit",unit},{"type",types[type]},
                {"endian",big?"BE":"LE"},{"scale",scale},{"bias",bias}};
    }
    static Field parse(const J& j,int index){
        Field f;
        f.name=prefix(trim(attr(j,"name")),30);
        f.unit=prefix(trim(attr(j,"unit")),16);
        f.type=indexOf(types,attr(j,"type"));
        if(f.name.empty()||f.type<0)throw std::runtime_error("请检查第 "+to_string(index+1)+" 个字段的名称和类型");
        f.offset=int(number(attr(j,"offset"),"字节偏移",0,limit-widths[f.type]));
        f.scale=number(attr(j,"scale"),"倍率",-1e20,1e20,false);
        f.bias=number(attr(j,"bias"),"偏置",-1e20,1e20,false);
        f.big=attr(j,"endian")=="BE";
        return f;
    }
    double value(Span bytes)const{
        uint64_t raw=0;
        for(size_t i=0;i<bytes.size();++i)
            raw=(raw<<8)|bytes[big?i:bytes.size()-i-1];
        switch(type){
            case 1:return int8_t(raw);
            case 3:return int16_t(raw);
            case 5:return int32_t(raw);
            case 6:return std::bit_cast<float>(uint32_t(raw));
            case 7:return std::bit_cast<double>(raw);
            default:return double(raw);
        }
    }
};
struct Config {
    int mode=Raw;
    std::array<Framing,4> methods;
    vector<Field> fields;
    explicit Config(const J& saved=J()){
        mode=std::max(0,indexOf(modeKeys,attr(saved,"mode")));
        for(int i=0;i<4;i++){
            methods[i]=Framing(i);
            if(saved.contains("byMode")&&saved["byMode"].contains(modeKeys[i])){
                try{methods[i].read(saved["byMode"][modeKeys[i]],i);}
                catch(const std::exception&){methods[i]=Framing(i);}
            }
        }
        if(saved.contains("fields")&&saved["fields"].is_array()&&saved["fields"].size()<=64){
            try{for(auto& row:saved["fields"])fields.push_back(Field::parse(row,int(fields.size())));}
            catch(const std::exception&){fields.clear();}
        }
        if(fields.empty())fields.emplace_back();
    }
    J json()const{
        J out;
        out["mode"]=modeKeys[mode];
        for(int i=0;i<4;++i)out["byMode"][modeKeys[i]]=methods[i].json();
        for(auto& field:fields)out["fields"].push_back(field.json());
        return out;
    }
};
Bytes makeQuery(int id,int fn,int start,int count){
    if(id<1||id>247)throw std::runtime_error("从站地址应为 1–247 的整数");
    if(fn<1||fn>4)throw std::runtime_error("功能码应为 1–4 的整数");
    if(start<0||start>65535)throw std::runtime_error("起始地址应为 0–65535 的整数");
    if(count<1||count>(fn<=2?2000:125))throw std::runtime_error(fn<=2?"读取数量应为 1–2000 的整数":"读取数量应为 1–125 的整数");
    if(start+count>65536)throw std::runtime_error("最后一个地址不能超过 65535");
    Bytes b={uint8_t(id),uint8_t(fn),uint8_t(start>>8),uint8_t(start),uint8_t(count>>8),uint8_t(count)};
    auto sum=crc16(b);
    b.push_back(uint8_t(sum));b.push_back(uint8_t(sum>>8));
    return b;
}
size_t expected(Span b,bool request){
    if(b.size()<2)return 0;
    auto f=b[1];
    if(f&128)return 5;
    if(f>=1&&f<=4)return request?8:b.size()>=3?5+b[2]:0;
    if(f==5||f==6)return 8;
    if(f==15||f==16)return !request?8:b.size()>=7?9+b[6]:0;
    return 0;
}
bool validPrefix(Span b,size_t n){
    return n>=4&&b.size()>=n&&crc16(Bytes(b.begin(),b.begin()+n))==0;
}
size_t rtuLength(Span b,bool request,bool idle){
    size_t n=expected(b,request);
    if(validPrefix(b,n))return n;
    const auto alt=expected(b,!request);
    if(n!=alt&&validPrefix(b,alt))return alt;
    // Preserve malformed bytes without swallowing the following valid frame.
    if(idle||(n&&n<=b.size())||b.size()>256){
        for(size_t i=1;i<=256&&i+5<=b.size();++i){
            auto rest=b.subspan(i);
            if(validPrefix(rest,expected(rest,request)))return i;
        }
    }
    if(n&&n<=b.size()&&(idle||n>=8||b.size()>=8))return n;
    if(b.size()>256)return 256;
    return idle?b.size():0;
}
struct Query { int start,count; int64_t ms; bool tx; };
struct Frame {
    int64_t id=0,ms=0;
    bool tx=false,good=false,request=false;
    Bytes bytes;
    string note;
    std::optional<Query> query;
};
struct Stream {
    Bytes bytes;
    int64_t first=0,last=0;
};
template<class T> struct Cache {
    std::deque<T> rows;
    size_t size=0;
    bool trimmed=false;
    void add(T row){
        size+=row.bytes.size();
        rows.emplace_back(std::move(row));
        while(rows.size()>1&&(rows.size()>4096||size>1048576)){
            size-=rows.front().bytes.size();
            rows.pop_front();
            trimmed=true;
        }
    }
};
struct Decoder {
    Config cfg;
    Cache<Packet> input;
    Cache<Frame> output;
    std::array<Stream,2> streams;
    std::unordered_map<int,Query> pending;
    int64_t seq=0;
    const Framing& rule()const{return cfg.methods[cfg.mode];}
    size_t waiting()const{return streams[0].bytes.size()+streams[1].bytes.size();}
    void complete(bool tx,int64_t ms,Span b,string note={}){
        Frame frame;
        frame.id=++seq;frame.ms=ms;frame.tx=tx;frame.note=std::move(note);
        frame.bytes.assign(b.begin(),b.end());
        if(cfg.mode==Modbus&&b.size()>=2){
            const int f=b[1], key=(b[0]<<8)|(f&127);
            frame.good=b.size()>=4&&crc16(frame.bytes)==0;
            frame.request=!(f&128)&&(tx!=rule().slave);
            if(!(f&128)&&frame.good&&b.size()!=expected(b,frame.request)&&b.size()==expected(b,!frame.request))
                frame.request=!frame.request;
            if(frame.request&&frame.good&&f>=1&&f<=4&&b.size()==8){
                pending[key]={u16(b,2),u16(b,4),ms,tx};
            }else if(!frame.request){
                auto it=pending.find(key);
                if(it!=pending.end()){
                    const auto& prev=it->second;
                    if(tx!=prev.tx&&ms>=prev.ms&&ms-prev.ms<60000){
                        frame.query=prev;
                        if(frame.good)pending.erase(it);
                    }
                }
            }
        }
        output.add(std::move(frame));
    }
    void drain(bool tx,bool timedOut,size_t prior=0){
        auto& stream=streams[tx];
        const Framing& c=rule();
        Span b(stream.bytes);
        while(!b.empty()){
            size_t n=0;
            string note;
            if(c.method==Idle&&timedOut)n=b.size();
            if(c.method==Fixed&&b.size()>=size_t(c.length))n=c.length;
            if(c.method==RTU)n=rtuLength(b,tx!=c.slave,timedOut);
            if(c.method==Line){
                size_t i=prior?prior-1:0;
                while(i<b.size()&&b[i]!=10&&b[i]!=13)++i;
                if(i<b.size()&&b[i]==10)n=i+1;
                else if(i+1<b.size())n=i+(b[i+1]==10?2:1);
                else if(timedOut)n=b.size();
            }
            if(c.method==Marks||c.method==Delimiter){
                if(c.method==Marks){
                    const auto& head=c.header;
                    auto pos=std::search(b.begin(),b.end(),head.begin(),head.end());
                    if(pos==b.end()){
                        size_t keep=std::min(b.size(),head.size()-1);
                        while(keep&&!std::equal(b.end()-keep,b.end(),head.begin()))--keep;
                        b=b.last(keep);
                        break;
                    }
                    if(pos!=b.begin()){
                        b=b.subspan(pos-b.begin());stream.first=stream.last;prior=0;
                    }
                }
                auto& stop=c.method==Marks?c.tail:c.delimiter;
                size_t from=prior>=stop.size()?prior-stop.size()+1:0;
                if(c.method==Marks)from=std::max(from,c.header.size());
                auto pos=std::search(b.begin()+from,b.end(),stop.begin(),stop.end());
                if(pos!=b.end())n=pos-b.begin()+stop.size();
            }
            if(b.size()>=limit&&(!n||n>limit)){n=limit;note="帧超过上限，已截断";}
            if(!n)break;
            complete(tx,stream.first,b.first(n),std::move(note));
            b=b.subspan(n);
            stream.first=stream.last;
            prior=0;
        }
        stream.bytes.erase(stream.bytes.begin(),stream.bytes.end()-b.size());
    }
    void idle(int64_t ms){
        auto& c=rule();
        if(c.method!=Idle&&c.method!=RTU&&c.method!=Line)return;
        const bool first=streams[1].first<streams[0].first;
        for(bool tx:{first,!first}){
            const auto& s=streams[tx];
            if(!s.bytes.empty()&&ms-s.last>=c.ms)drain(tx,true);
        }
    }
    void consume(const Packet& p){
        if(rule().method==PacketMode){complete(p.tx,p.ms,p.bytes);return;}
        idle(p.ms);
        auto& s=streams[p.tx];
        const size_t prior=s.bytes.size();
        if(!prior)s.first=p.ms;
        s.last=p.ms;
        s.bytes.insert(s.bytes.end(),p.bytes.begin(),p.bytes.end());
        drain(p.tx,false,prior);
    }
    void push(const Packet& p){
        if(p.bytes.empty())return;
        input.add(p);
        consume(p);
    }
    void replay(){
        output={};streams={};pending.clear();seq=0;
        for(const auto& p:input.rows)consume(p);
        idle(now());
    }
};

struct Detail {
    string summary,issue,ok;
    vector<std::pair<string,string>> fields;
};
Detail inspect(const Frame& r,const Config& cfg,bool full=true){
    Detail d;
    d.issue=r.note;
    auto warn=[&](const string& s){if(d.issue.empty())d.issue=s;};
    auto field=[&](const string& key,const string& value){if(full)d.fields.emplace_back(key,value);};
    const Span b(r.bytes);
    if(cfg.mode==Raw){
        d.summary=toHex(b.first(std::min<size_t>(b.size(),40)))+(b.size()>40?" …":"");
        if(full)field("文本 · UTF-8",readText(r.bytes));
        return d;
    }
    if(cfg.mode==AT){
        const auto line=trim(readText(r.bytes));
        auto head=line.substr(0,16);
        for(auto& c:head)if(c>='a'&&c<='z')c-=32;
        auto starts=[&](const char* prefix){return head.starts_with(prefix);};
        bool bad=starts("ERROR")||starts("+CME ERROR:")||starts("+CMS ERROR:")||starts("NO CARRIER")
              ||starts("NO ANSWER")||starts("BUSY")||starts("NO DIALTONE");
        bool success=(starts("OK")&&(head.size()==2||isspace((unsigned char)head[2])))||
                     (starts("CONNECT")&&(head.size()==7||isspace((unsigned char)head[7])));
        d.summary=line.empty()?"（空行）":line;
        field("类型",bad?"错误应答":starts("AT")?(r.tx?"命令":"命令 / 回显"):
                     success?"成功应答":starts("+")?"应答 / 主动上报":line.empty()?"空行":"数据");
        if(bad)warn("AT 错误");
        if(success)d.ok="成功";
        const size_t colon=line.find(':'),equals=line.find('=');
        if(starts("+")&&colon!=string::npos&&colon>1){
            field("前缀",line.substr(0,colon));field("内容",trim(line.substr(colon+1)));
        }else if(starts("AT")&&equals!=string::npos&&equals>2){
            field("命令",line.substr(0,equals));field("参数",line.substr(equals+1));
        }else field("文本",line.empty()?"—":line);
        return d;
    }
    if(cfg.mode==Custom){
        int preview=0;
        for(const auto& f:cfg.fields){
            int width=widths[f.type];
            string name=f.name+" · +"+to_string(f.offset);
            string shown="越界";
            if(f.offset+width>int(b.size())){
                warn("字段越界");field(name,"至少需要 "+to_string(f.offset+width)+" B");
            }else{
                auto sub=b.subspan(f.offset,width);
                double n=f.value(sub)*f.scale+f.bias;
                if(!std::isfinite(n))warn("无效数值");
                shown=decimal(n)+(f.unit.empty()?"":" "+f.unit);
                if(full)field(name,shown+"  ·  "+types[f.type]+(width==1?"":f.big?" BE":" LE")+"  ["+toHex(sub)+"]");
            }
            if(preview++<4)d.summary+=(d.summary.empty()?"":"  ")+f.name+"="+shown;
        }
        return d;
    }
    if(b.size()<4){warn("帧过短");d.summary=hex(r.bytes);return d;}
    int f=b[1];
    auto op=operation(f&127);
    const char* kind=f&128?"异常":r.request?"请求":"应答";
    d.summary=to_string(b[0])+" 号 · "+digits(f,2)+" "+op+" · "+kind;
    if(!r.good)warn("CRC 错误");
    size_t len=expected(b,r.request);
    if(len&&len!=b.size())warn("长度错误");
    if(b.size()>256||b[0]>247)warn("帧格式错误");
    field("站号",to_string(b[0]));field("功能码",digits(f,2)+" · "+op+" · "+kind);
    if(r.query)field("应答间隔",to_string(r.ms-r.query->ms)+" ms");
    if(full){
        uint16_t crc=crc16(Bytes(b.begin(),b.end()-2));
        field("CRC16",toHex(b.last(2))+(r.good?"  ✓":"  ·  应为 "+hex({uint8_t(crc),uint8_t(crc>>8)})));
    }
    if(!r.good||(len&&len!=b.size()))return d;
    d.ok="CRC 正确";
    if(f&128){warn("异常应答");field("异常码",digits(b[2],2)+" · "+exceptionText(b[2]));return d;}
    if((f>=1&&f<=4&&r.request)||f==5||f==6||f==15||f==16){
        int start=u16(b,2),n=u16(b,4);
        field("起始地址",address(start)+" · "+to_string(start));
        if(f==5||f==6){
            if(f==5&&n!=0&&n!=0xff00)warn("线圈值无效");
            field(f==5?"线圈值":"寄存器值",address(n)+" · "+to_string(n));
        }else{
            int max=f<=2?2000:f<=4?125:f==15?1968:123;
            if(n<1||n>max||start+n>65536)warn("数量或地址越界");
            field("数量",to_string(n));
            if((f==15||f==16)&&r.request){
                if(b[6]!=(f==15?(n+7)/8:n*2))warn("长度错误");
                field("数据区",toHex(b.subspan(7,b.size()-9)));
            }
        }
    }else if(f>=1&&f<=4){
        const auto& q=r.query;
        int n=b[2];
        if(n==0||n>250||(f>=3&&n%2))warn("长度错误");
        if(q&&n!=(f<3?(q->count+7)/8:q->count*2))warn("数量不匹配");
        field("数据长度",to_string(n)+" 字节");
        if(q)field("请求地址",address(q->start)+" · "+to_string(q->count)+" 项");
        if(f<=2){
            int count=q?std::min(q->count,n*8):n*8;
            for(int i=0;full&&i<count;i+=8){
                string bits;
                for(int j=0;j<std::min(8,count-i);++j){
                    if(j)bits+=' ';
                    bits+=char('0'+((b[3+i/8]>>j)&1));
                }
                field(q?address(q->start+i):"位 +"+to_string(i),bits);
            }
        }else for(int i=0;full&&i+1<n;i+=2){
            int value=u16(b,3+i);
            field(q?address(q->start+i/2):"寄存器 +"+to_string(i/2),address(value)+" · "+to_string(value));
        }
    }else field("数据区",toHex(b.subspan(2,b.size()-4)));
    return d;
}

string csv(const Decoder& decoder){
    string out;
    auto row=[&](const vector<string>& values){
        if(!out.empty())out+="\r\n";
        bool first=true;
        for(auto& v:values){
            if(!first)out+=',';
            first=false;
            out+='"';
            // Treat device strings as data rather than spreadsheet formulas.
            size_t i=0;
            while(i<v.size()&&isspace((unsigned char)v[i])&&v[i]!='\t'&&v[i]!='\r')++i;
            if(i<v.size()&&string("=+-@\t\r").find(v[i])!=string::npos)out+='\'';
            for(char c:v){if(c=='"')out+='"';out+=c;}
            out+='"';
        }
    };
    row({"序号","时间","方向","字节数","原始 HEX","协议","摘要","状态","字段"});
    for(auto& r:decoder.output.rows){
        auto d=inspect(r,decoder.cfg);
        string fields;
        for(auto& [name,value]:d.fields){
            if(!fields.empty())fields+="; ";
            fields+=name+'='+value;
        }
        row({to_string(r.id),stamp(r.ms,true),r.tx?"TX":"RX",to_string(r.bytes.size()),hex(r.bytes),
             modeNames[decoder.cfg.mode],d.summary,d.issue.empty()?d.ok:d.issue,fields});
    }
    return out;
}
} // namespace proto

namespace proto {
// The label and hit rectangle share the same responsive geometry.
bool action(UI& ui,R r,const string& icon,const string& label,Color color,
            bool enabled=true,const string& hint="",bool outlined=false){
    bool hover=enabled&&ui.over(r);
    if(outlined||hover){
        ui.fill(r,hover?ui.c.selected:ui.c.bg,5);
        if(outlined)ui.stroke(r,ui.c.edge,5);
    }
    if(hover){ui.hand();if(!hint.empty())ui.tooltip(hint);}
    if(!enabled)color=ui.c.mute;
    else if(hover)color=ui.c.action;
    if(label.empty())ui.icon(r,icon,color,15);
    else{
        float x=r.x+std::max(5.f,(r.w-21-ui.measure(label,13))*.5f);
        ui.icon({x,r.y,15,r.h},icon,color,15);
        ui.text({x+21,r.y,r.right()-x-22,r.h},label,color,13);
    }
    return enabled&&ui.hit(r);
}

struct Scroll {
    float pos=0,grab=-1;
    void apply(UI& ui,R box,float height,bool follow=false,float step=58){
        float maxPos=std::max(0.f,height-box.h);
        if(maxPos<=0){pos=0;grab=-1;return;}
        pos=follow?maxPos:std::clamp(pos,0.f,maxPos);
        if(ui.wheel&&ui.over(box))pos=std::clamp(pos-ui.wheel*step,0.f,maxPos);
        float h=std::max(17.f,box.h*box.h/height);
        float travel=box.h-h;
        const R strip{box.right()-9,box.y,9,box.h};
        if(ui.pressed&&ui.over(strip)){
            float y=ui.my-strip.y-travel*pos/maxPos;
            grab=(y>=0&&y<h)?y:h/2;
        }
        if(!ui.down)grab=-1;
        if(grab>=0&&travel>0)pos=std::clamp((ui.my-strip.y-grab)/travel,0.f,1.f)*maxPos;
        if(ui.over(strip)){ui.hand();ui.hit(strip);}
        ui.fill({box.right()-7,box.y+travel*pos/maxPos,5,h},
                grab>=0||ui.over(strip)?ui.c.mute:ui.c.edge,2.5f);
    }
};

// Fixed-width values use a monospace face. Count East Asian glyphs as two
// cells; binary payloads can contain thousands of printable code points.
vector<string> wrap(const string& text,float width,float cell){
    vector<string> out;
    size_t first=0;
    float used=0;
    for(size_t i=0;i<text.size();){
        unsigned char c=text[i];
        size_t length=c<128?1:c<224?2:c<240?3:4;
        if(c==10||c==13){
            out.push_back(text.substr(first,i-first));
            if(c==13&&i+1<text.size()&&text[i+1]==10)++i;
            first=++i;used=0;
        }else{
            float advance=c==9?4*cell:c>=224?2*cell:cell;
            if(i>first&&used+advance>width){
                out.push_back(text.substr(first,i-first));
                first=i;used=0;
            }
            used+=advance;i+=length;
        }
    }
    out.push_back(text.substr(first));
    return out;
}
struct Inspector {
    struct Row {vector<string> name,value;float height;};
    int64_t id=0;
    float width=0,tableHeight=0;
    Detail data;
    vector<Row> rows;
    Scroll body,dump;
    void layout(UI& ui,const Config& cfg,const Frame& r,float size,float key,float val){
        if(id==r.id&&width==size)return;
        if(id!=r.id){
            body={};dump={};id=r.id;
            data=inspect(r,cfg);
        }
        width=size;
        tableHeight=0;
        rows.clear();
        const float cell=std::max(7.1f,ui.measure("0000000000",13,false,true)*.10f);
        for(auto& [label,value]:data.fields){
            Row row{wrap(label,key,7.45f),wrap(value,val,cell),0};
            row.height=16+19*std::max(row.name.size(),row.value.size());
            tableHeight+=row.height;rows.emplace_back(std::move(row));
        }
    }
    void draw(UI& ui,R box,const Config& cfg,const Frame& r,float pad){
        const Palette& c=ui.c;
        const float x=box.x+pad, w=box.w-2*pad,key=std::max(62.f,w*.32f),val=w-key-8;
        layout(ui,cfg,r,w,key,val);
        const float rawHeight=14+22*((r.bytes.size()+7)/8);
        const float blockH=std::min(137.f,rawHeight);
        auto rawRect=[&]{return R{x,box.y+39-body.pos,w,blockH};};
        const bool rawHover=ui.over(box)&&ui.over(rawRect())&&rawHeight>blockH;
        int wheel=ui.wheel;
        if(rawHover&&((wheel>0&&dump.pos>0)||(wheel<0&&dump.pos<rawHeight-blockH)))ui.wheel=0;
        body.apply(ui,box,39+blockH+6+tableHeight+12);
        ui.wheel=wheel;
        R bytes=rawRect();
        ui.clip(box);
        const float y=box.y-body.pos;
        ui.text({x,y,58,39},"#"+to_string(r.id),c.sub,13,false,0,true);
        ui.text({x+57,y,30,39},r.tx?"TX":"RX",r.tx?c.action:c.green,13,true,0,true);
        ui.text({x+88,y,w-88,39},stamp(r.ms),c.sub,13,false,0,true);
        ui.fill(bytes,c.low,6);ui.stroke(bytes,c.edge,6);
        ui.clip(bytes.inset(2));
        if(!ui.over(box))ui.wheel=0;
        dump.apply(ui,bytes,rawHeight,false,44);
        ui.wheel=wheel;
        const float lineTop=bytes.y+7-dump.pos;
        const float size=w<250?12:13;
        for(int i=std::max(0,int((dump.pos-7)/22));size_t(i)*8<r.bytes.size()&&lineTop+22*i<bytes.bottom();++i){
            auto chunk=Span(r.bytes).subspan(i*8);
            ui.text({x+9,lineTop+i*22,36,22},digits(i*8),c.mute,size,false,0,true);
            ui.text({x+49,lineTop+i*22,w-57,22},toHex(chunk.first(std::min<size_t>(8,chunk.size()))),c.text,size,false,0,true);
        }
        ui.unclip();
        const bool clickable=ui.over(box)&&ui.mx<box.right()-9;
        if(clickable&&ui.over(bytes)&&ui.mx<bytes.right()-9){
            ui.hand();ui.tooltip("点击复制原始 HEX");
            if(ui.hit(bytes)){ui.copy(hex(r.bytes));ui.toast("已复制 HEX");}
        }
        float top=bytes.bottom()+6;
        for(size_t index=0;index<rows.size()&&top<box.bottom();++index){
            auto& row=rows[index];
            if(top+row.height>box.y){
                R hit{x,top,w,row.height};
                if(clickable&&ui.over(hit)){
                    ui.hand();ui.tooltip("点击复制字段值");
                    if(ui.hit(hit)){ui.copy(data.fields[index].second);ui.toast("已复制字段值");}
                }
                auto lines=[&](const vector<string>& all,float left,float width,Color color,bool mono){
                    for(size_t i=size_t(std::max(0,int((box.y-top-8)/19)));i<all.size()&&top+8+19*i<box.bottom();++i)
                        ui.text({left,top+8+19*i,width,19},all[i],color,13,false,0,mono);
                };
                lines(row.name,x,key,c.sub,false);
                lines(row.value,x+key+8,val,c.text,true);
                ui.line(x,top+row.height,x+w,top+row.height,c.soft);
            }
            top+=row.height;
        }
        ui.unclip();
    }
};
enum Popup {None,SplitForm,FieldForm,QueryForm,ConfirmClear};
struct EditField {
    string name,offset,scale,bias,unit;
    int type=0,big=0;
    EditField(const Field& f):name(f.name),offset(to_string(f.offset)),scale(J(f.scale).dump()),
        bias(J(f.bias).dump()),unit(f.unit),type(f.type),big(f.big){}
    Field read(int index)const{
        return Field::parse({{"name",name},{"offset",offset},{"type",types[type]},{"endian",big?"BE":"LE"},
                            {"scale",scale},{"bias",bias},{"unit",unit}},index);
    }
};
struct QueryInput {
    int fn=2;
    string id="1",start="0",count="1";
    Bytes build()const{
        int station=int(number(id,"从站地址",1,247));
        int first=int(number(start,"起始地址",0,65535));
        int length=int(number(count,"读取数量",1,fn<2?2000:125));
        return makeQuery(station,fn+1,first,length);
    }
};
struct Page : Decoder {
    int filter=0,anchor=-1;
    int64_t selected=0;
    bool follow=true;
    Inspector inspector;
    Scroll history;
    Popup popup=None;
    string error;
    QueryInput query,draft;
    vector<EditField> fieldRows;
    Scroll fieldScroll;
    int method=0,role=0;
    string ms,length,delimiter,header,tail;
    void rebuild(){
        replay();selected=0;inspector={};history={};follow=true;anchor=-1;
    }
    void open(Popup value){
        popup=value;error.clear();
        if(value==SplitForm){
            auto& c=rule();
            method=c.method;role=c.slave;ms=to_string(c.ms);length=to_string(c.length);
            delimiter=hex(c.delimiter);header=hex(c.header);tail=hex(c.tail);
        }else if(value==FieldForm){
            fieldRows.clear();fieldScroll={};
            for(auto& f:cfg.fields)fieldRows.emplace_back(f);
        }else if(value==QueryForm)draft=query;
    }
    void toolbar(UI&,R);
    void records(UI&,R);
    void modal(UI&,R);
    void splitDialog(UI&,R);
    void fieldDialog(UI&,R);
    void queryDialog(UI&,R);
    void apply(UI&);
};

void Page::toolbar(UI& ui,R rect){
    auto& c=ui.c;
    const bool compact=rect.w<=760;
    const float gap=compact?4:7,pad=compact?9:14;
    float x=rect.x+pad;
    ui.fill(rect,c.low);ui.line(rect.x,rect.bottom(),rect.right(),rect.bottom(),c.edge);
    auto next=[&](float width){
        R item{x,rect.y+(rect.h-31)*.5f,width,31};x+=width+gap;return item;
    };
    if(!compact)ui.text(next(52),"解析方式",c.sub);
    if(ui.combo(next(126),modeNames,cfg.mode)){rebuild();ui.changed();}
    const auto& split=rule();
    string name=splitNames[split.method];
    if(split.method==Fixed)name+=" · "+to_string(split.length)+" B";
    if(split.method==Idle)name+=" · "+to_string(split.ms)+" ms";
    if(split.method==RTU)name+=split.slave?" · 从站":" · 主站";
    if(action(ui,next(std::clamp(ui.measure(name)+37,90.f,163.f)),"split",name,c.sub,true,"分包设置",true))open(SplitForm);
    if(cfg.mode==Custom&&action(ui,next(100),"list-filter","字段设置",c.action,true,"",true))open(FieldForm);
    if(cfg.mode==Modbus&&action(ui,next(96),"plus","生成请求",c.action,true,"",true))open(QueryForm);
    x=rect.right()-pad-138;
    if(action(ui,next(98),"download","导出 CSV",c.sub,!output.rows.empty(),"导出保留的所有帧，包括未通过校验的帧")){
        try{
            if(ui.save("PortScope_"+modeKeys[cfg.mode]+"_"+to_string(now())+".csv",csv(*this)))
                ui.toast("已导出解析记录");
        }catch(const std::exception& e){ui.toast(e.what(),true);}
    }
    if(action(ui,next(32),"trash-2","",c.sub,true,"清空解析记录"))open(ConfirmClear);
}
void Page::records(UI& ui,R rect){
    const bool compact=rect.w<=760;
    const float pad=compact?9:14;
    auto& c=ui.c;
    const float right=std::clamp(rect.w*.38f,compact?266.f:278.f,600.f);
    const float left=rect.w-right;
    const float mid=rect.x+left,bottom=rect.bottom()-40,top=rect.y+43;
    const R list{rect.x,top,left,bottom-top},detail{mid,top,right,bottom-top};
    ui.fill({rect.x,rect.y,left,rect.h},c.top);
    ui.fill(list,c.term);
    ui.line(mid,rect.y,mid,rect.bottom(),c.edge);
    for(float y:{top,bottom})ui.line(rect.x,y,rect.right(),y,c.edge);
    ui.text({rect.x+pad,rect.y,51,43},"帧记录",c.data,14,true);
    ui.text({mid+pad,rect.y,60,43},"帧详情",c.text,14,true);
    if(ui.combo({rect.x+pad+51,rect.y+8,66,27},{"全部","RX","TX"},filter))follow=true;
    ui.check({mid-pad-85,rect.y+6,85,31},"跟随最新",follow);
    vector<const Frame*> rows;
    rows.reserve(output.rows.size());
    int selectedIndex=0;
    for(auto& frame:output.rows){
        if(filter&&frame.tx!=(filter==2))continue;
        if(frame.id==selected)selectedIndex=int(rows.size());
        rows.push_back(&frame);
    }
    constexpr int pageSize=100;
    int total=int(rows.size()),pageCount=std::max(1,(total+pageSize-1)/pageSize);
    if(follow&&total)selectedIndex=total-1;
    int page=selectedIndex/pageSize;
    if(page!=anchor){anchor=page;history.pos=0;}
    selected=total?rows[selectedIndex]->id:0;
    const int first=page*pageSize,last=std::min(total,first+pageSize);
    size_t pendingSize=waiting();
    if(total){
        if((ui.over(list)&&ui.wheel>0&&history.pos>0)||
           (ui.over(list)&&ui.pressed&&ui.mx>list.right()-9))follow=false;
        history.apply(ui,list,(last-first)*35+8,follow,70);
        ui.clip(list);
        for(int i=first;i<last;i++){
            float y=top+4+(i-first)*35-history.pos;
            if(y+35<=top||y>=bottom)continue;
            auto& frame=*rows[i];
            R row{rect.x,y,left-9,35};
            if(ui.over(list)&&ui.over(row)){
                ui.hand();
                if(ui.hit(row)){selectedIndex=i;selected=frame.id;follow=false;ui.redraw();}
                else ui.fill(row,c.hover);
            }
            if(i==selectedIndex){ui.fill(row,c.highlight);ui.fill({rect.x,y,3,35},c.action);}
            float x=rect.x+pad;
            ui.text({x,y,compact?83.f:99.f,35},stamp(frame.ms),c.faded,compact?11.5f:12.f,false,0,true);
            x+=compact?86:106;
            ui.text({x,y,23,35},frame.tx?"TX":"RX",frame.tx?c.tx:c.rx,13,true,0,true);
            x+=compact?26:32;
            auto d=inspect(frame,cfg,false);
            string title=d.issue.empty()?d.summary:d.issue+" · "+d.summary;
            float lenWidth=compact?46.f:51.f;
            ui.text({x,y,row.right()-x-pad-lenWidth-4,35},prefix(title,130),d.issue.empty()?c.data:c.red,13,false,0,true);
            ui.text({row.right()-pad-lenWidth,y,lenWidth,35},to_string(frame.bytes.size())+" B",c.faded,12,false,2,true);
        }
        ui.unclip();
    }else{
        ui.text(list,pendingSize?"正在拼接 · "+to_string(pendingSize)+" B":filter?"暂无匹配帧":"等待串口数据",c.faded,13,false,1);
    }
    R stats{rect.x+pad,bottom,left-pad-132,40};
    string status=(input.trimmed||output.trimmed?"最近 ":"共 ")+to_string(total)+" 帧";
    if(pendingSize)status+=" · 待拼 "+to_string(pendingSize)+" B";
    ui.text(stats,status,c.faded,12);
    if(ui.over(stats))ui.tooltip("每个端口保留最近 4096 包 / 1 MiB，重新设置后从保留的原始数据重算。");
    auto go=[&](int dir){follow=false;selected=rows[(page+dir)*pageSize]->id;ui.redraw();};
    if(action(ui,{mid-126,bottom+6,28,28},"chevron-left","",c.faded,page>0,"上一页"))go(-1);
    ui.text({mid-98,bottom,60,40},to_string(page+1)+" / "+to_string(pageCount),c.faded,12,false,1);
    if(action(ui,{mid-38,bottom+6,28,28},"chevron-right","",c.faded,page+1<pageCount,"下一页"))go(1);
    if(total){
        auto& frame=*rows[selectedIndex];
        inspector.draw(ui,detail,cfg,frame,pad);
        auto& d=inspector.data;
        ui.text({mid+pad+65,rect.y,right-pad*2-65,43},!d.issue.empty()?d.issue:!d.ok.empty()?d.ok:modeNames[cfg.mode],
            !d.issue.empty()?c.red:!d.ok.empty()?c.green:c.sub,12,true,2);
        ui.text({mid+pad,bottom,90,40},to_string(frame.bytes.size())+" B",c.sub,12);
    }else ui.text(detail,"选择一帧查看原始字节和字段",c.mute,13,false,1);
    if(action(ui,{rect.right()-pad-107,bottom+5,107,30},"corner-down-left","填入发送区",c.action,total!=0,
              "原始字节填入 HEX 编辑框，不自动发送"))ui.fillBytes(rows[selectedIndex]->bytes);
}

void hint(UI& ui,R box,const string& text){
    for(auto& line:wrap(text,box.w,6.55f)){
        ui.text({box.x,box.y,box.w,19},line,ui.c.mute,12);
        box.y+=19;
    }
}
void Page::splitDialog(UI& ui,R body){
    static const vector<string> hints{
        "每次收到或发送的数据作为一条记录，保留原始边界。",
        "同方向相邻数据间隔达到设定时长后结束本帧。",
        "连续拼接数据，达到设定长度即输出一帧。",
        "填写 HEX 字节。分隔符保留在帧末，换行符 LF 为 0A。",
        "填写 HEX 字节。帧头之前的数据会被忽略，输出包含帧头和帧尾。",
        "按常用功能码、长度和 CRC 分帧。无法识别的残帧在静默超时后显示。",
        "识别 CR、LF 和 CRLF。只有 CR 或没有行尾时，静默超时后输出该行。"
    };
    auto next=[&](const string& label){
        ui.text({body.x,body.y,113,31},label,ui.c.sub);
        R r{body.x+117,body.y,body.w-117,31};
        body.y+=42;
        return r;
    };
    vector<string> options(splitNames.begin(),splitNames.begin()+5);
    if(cfg.mode==Modbus)options.push_back(splitNames[RTU]);
    if(cfg.mode==AT)options.push_back(splitNames[Line]);
    int index=method==Line?5:method;
    if(ui.combo(next("分包条件"),options,index)){
        method=index==5&&cfg.mode==AT?Line:index;
        error.clear();
    }
    if(cfg.mode==Modbus)ui.combo(next("本机角色"),{"主站 · TX 请求","从站 · RX 请求"},role);
    if(method==RTU||method==Line||method==Idle)ui.edit(next("静默时间 (ms)"),"p.ms",ms);
    if(method==Fixed)ui.edit(next("帧长度 (B)"),"p.length",length);
    if(method==Delimiter)ui.edit(next("分隔符 (HEX)"),"p.delimiter",delimiter);
    if(method==Marks){
        ui.edit(next("帧头 (HEX)"),"p.header",header);
        ui.edit(next("帧尾 (HEX)"),"p.tail",tail);
    }
    hint(ui,body,hints[method]);
}
void Page::fieldDialog(UI& ui,R body){
    const auto& c=ui.c;
    hint(ui,body,"偏移从第 0 字节起，含帧头。结果 = 原始值 × 倍率 + 偏置。");
    const float w=body.w-10;
    float extra=(w-520)/6;
    const float widthsUI[]={94+2*extra,52+extra*.6f,92+extra*.4f,72+extra*.3f,57+extra,57+extra,40+extra*.7f,21};
    static const char* titles[]={"名称","偏移","类型","字节序","倍率","偏置","单位"};
    for(int i=0;i<7;++i){
        float x=body.x;
        for(int k=0;k<i;++k)x+=widthsUI[k]+5;
        ui.text({x,body.y+25,widthsUI[i],24},titles[i],c.mute,12);
    }
    const int capacity=std::max(1,int((body.h-87)/38));
    R list{body.x,body.y+52,body.w,float(capacity*38)};
    fieldScroll.apply(ui,list,38.f*fieldRows.size(),false,38);
    int first=int(std::round(fieldScroll.pos/38));
    int remove=-1;
    for(int i=first;i<first+capacity&&i<int(fieldRows.size());++i){
        auto& row=fieldRows[i];
        float x=body.x;
        auto col=[&](int k){
            R r{x,list.y+38*(i-first),widthsUI[k],31};
            x+=widthsUI[k]+5;
            return r;
        };
        const string id="p.field."+to_string(i)+".";
        ui.edit(col(0),id+"name",row.name);
        ui.edit(col(1),id+"offset",row.offset);
        ui.combo(col(2),types,row.type);
        ui.combo(col(3),{"小端","大端"},row.big);
        ui.edit(col(4),id+"scale",row.scale);
        ui.edit(col(5),id+"bias",row.bias);
        ui.edit(col(6),id+"unit",row.unit);
        if(action(ui,col(7),"x","",c.red,fieldRows.size()>1,"删除字段"))remove=i;
    }
    if(remove>=0){fieldRows.erase(fieldRows.begin()+remove);ui.redraw();}
    if(action(ui,{body.x,body.bottom()-30,98,30},"plus","添加字段",c.action,fieldRows.size()<64)){
        Field f;
        auto& last=fieldRows.back();
        f.name="字段 "+to_string(fieldRows.size()+1);
        try{f.offset=int(number(last.offset,"字节偏移",0,limit))+widths[last.type];}
        catch(const std::exception& e){error=e.what();return;}
        if(f.offset+widths[f.type]>int(limit)){error="新字段超出帧上限";return;}
        fieldRows.emplace_back(f);
        fieldScroll.pos=38.f*fieldRows.size();ui.redraw();
    }
    ui.text({body.right()-112,body.bottom()-30,112,30},to_string(fieldRows.size())+" / 64",c.mute,12,false,2);
}
void Page::queryDialog(UI& ui,R body){
    static const vector<string> functions{"01 · 读线圈","02 · 读离散输入","03 · 读保持寄存器","04 · 读输入寄存器"};
    bool narrow=body.h<249;
    int n=0;
    auto next=[&](const string& label){
        float w=narrow?(body.w-14)/2:body.w;
        float x=body.x+(narrow?n%2*(w+14):0);
        float y=body.y+42*(narrow?n/2:n);
        float cap=narrow?68:117;
        ++n;
        ui.text({x,y,cap,31},label,ui.c.sub);
        return R{x+cap,y,w-cap,31};
    };
    ui.combo(next("功能码"),functions,draft.fn);
    ui.edit(next("从站地址"),"p.id",draft.id);
    ui.edit(next("起始地址"),"p.start",draft.start);
    ui.edit(next("读取数量"),"p.count",draft.count);
    hint(ui,{body.x,body.y+(narrow?86.f:170.f),body.w,42},
         "使用零基地址，可输入十进制或 0x 开头的十六进制。已附加 CRC16，填入后请在发送区确认。");
    string preview;
    try{preview=hex(draft.build());error.clear();}
    catch(const std::exception& e){preview="—";error=e.what();}
    R line{body.x,body.bottom()-42,body.w,42};
    ui.fill(line,ui.c.low,6);ui.text(line.inset(8),preview,ui.c.action,15,false,0,true);
    if(ui.hit(line)&&error.empty()){ui.copy(preview);ui.toast("已复制请求");}
}
void Page::apply(UI& ui){
    if(popup==QueryForm){
        Bytes data=draft.build();
        query=draft;
        ui.fillBytes(data);
    }else if(popup==ConfirmClear){
        input={};rebuild();
    }else{
        if(popup==SplitForm){
            Framing c=rule();
            c.method=method;c.slave=role;
            if(method==Idle||method==RTU||method==Line)c.ms=int(number(ms,"静默时间",1,60000));
            if(method==Fixed)c.length=int(number(length,"帧长度",1,limit));
            if(method==Delimiter)c.delimiter=marker(delimiter);
            if(method==Marks){c.header=marker(header);c.tail=marker(tail);}
            cfg.methods[cfg.mode]=std::move(c);
        }else if(popup==FieldForm){
            vector<Field> next;
            for(auto& row:fieldRows)next.push_back(row.read(int(next.size())));
            cfg.fields=std::move(next);
        }
        rebuild();ui.changed();
    }
    popup=None;ui.redraw();
}
void Page::modal(UI& ui,R rect){
    const auto& c=ui.c;
    const bool compact=rect.h<411;
    string caption,confirm;
    float w=440,h=0;
    switch(popup){
        case FieldForm:caption="自定义字段 · 按完整帧解析";w=834;
            h=std::clamp(230+38.f*fieldRows.size(),268.f,540.f);break;
        case QueryForm:caption="Modbus RTU · 生成查询请求";w=compact?566:440;h=compact?311:391;break;
        case SplitForm:caption="分包设置";
            h=210+42*(int(cfg.mode==Modbus)+(method==PacketMode?0:method==Marks?2:1));break;
        case ConfirmClear:caption="清空协议记录";h=180;break;
        default:return;
    }
    confirm=popup==QueryForm?"填入发送区":popup==ConfirmClear?"清空":"应用并重算";
    w=std::min(rect.w-20,w);h=std::min(rect.h-18,h);
    R box{rect.x+(rect.w-w)/2,rect.y+(rect.h-h)/2,w,h};
    ui.fill(rect,0x07132f,0,.34f);
    ui.fill(box,c.bg,10);ui.stroke(box,c.edge,10);
    ui.text({box.x+15,box.y,w-65,45},caption,c.text,14,true);
    ui.line(box.x,box.y+45,box.right(),box.y+45,c.edge);
    ui.line(box.x,box.bottom()-51,box.right(),box.bottom()-51,c.edge);
    if(ui.esc||(ui.clicked&&!ui.over(box))||action(ui,{box.right()-42,box.y+7,31,31},"x","",c.sub,true,"关闭")){
        popup=None;ui.clicked=false;ui.redraw();return;
    }
    R body{box.x+16,box.y+60,w-32,h-126};
    if(popup==FieldForm)fieldDialog(ui,body);
    if(popup==SplitForm)splitDialog(ui,body);
    if(popup==QueryForm)queryDialog(ui,body);
    if(popup==ConfirmClear)hint(ui,body,"仅清空当前端口的解析帧与分包缓存，原始收发监视记录不受影响。");
    if(ui.button({box.right()-123,box.bottom()-42,108,32},confirm,1,popup!=QueryForm||error.empty())){
        try{apply(ui);}
        catch(const std::exception& e){error=e.what();}
    }
    ui.text({box.x+15,box.bottom()-51,box.w-145,51},error,c.red,12);
}
} // namespace proto

struct Protocol::Impl:proto::Page {};
Protocol::Protocol():p(std::make_unique<Impl>()){}
Protocol::~Protocol()=default;
Protocol::Protocol(Protocol&&) noexcept=default;
Protocol& Protocol::operator=(Protocol&&) noexcept=default;
void Protocol::init(const J& saved){
    p=std::make_unique<Impl>();
    p->cfg=proto::Config(saved);
}
void Protocol::push(const Packet& packet){p->push(packet);}
void Protocol::clear(){p->input={};p->rebuild();}
bool Protocol::waiting()const{return p->waiting()>0;}
size_t Protocol::frameCount()const{return p->output.rows.size();}
std::string Protocol::csv()const{return proto::csv(*p);}
void Protocol::dismiss(){p->popup=proto::None;}
J Protocol::settings()const{return p->cfg.json();}
Bytes Protocol::buildQuery(int id,int fn,int start,int count){return proto::makeQuery(id,fn,start,count);}
void Protocol::draw(UI& ui,R rect){
    p->idle(proto::now());
    bool modal=p->popup!=proto::None;
    float x=ui.mx,y=ui.my;
    bool down=ui.down,click=ui.clicked;
    if(modal){ui.mx=ui.my=-100;ui.down=ui.clicked=false;}
    const float h=rect.w<=760?45:52;
    ui.fill(rect,ui.c.bg);
    p->toolbar(ui,{rect.x,rect.y,rect.w,h});
    p->records(ui,{rect.x,rect.y+h,rect.w,rect.h-h});
    if(modal){ui.mx=x;ui.my=y;ui.down=down;ui.clicked=click;}
    if(p->popup!=proto::None)p->modal(ui,rect);
}
