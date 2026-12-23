#include "tools.hpp"

#include <bit>
#include <charconv>
#include <stdexcept>

namespace {
using std::string;
const std::vector<string> encodings{"UTF-8","ASCII","GBK","UTF-16LE"};
const std::vector<string> algorithms{"SUM8","XOR","CRC16","LRC"};

bool offset(const string& value, size_t& result) {
    auto end = value.data()+value.size();
    auto parsed = std::from_chars(value.data(), end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}
template<class T> string number(T value) {
    char buf[48];
    auto end = std::to_chars(buf, buf+sizeof(buf), value);
    return string(buf,end.ptr);
}
template<class T> string interpreted(const uint8_t* src, bool little) {
    using UInt = std::conditional_t<sizeof(T)==8,uint64_t,
                 std::conditional_t<sizeof(T)==4,uint32_t,uint16_t>>;
    UInt bits = 0;
    for (size_t i=0; i<sizeof(T); ++i)
        bits = UInt((bits << 8) | src[little ? sizeof(T)-i-1 : i]);
    return number(std::bit_cast<T>(bits));
}
} // namespace

void Tools::init(int tool, const Bytes& selected, const std::string& code) {
    mode = tool;
    algorithm = 2;
    auto enc = std::find(encodings.begin(),encodings.end(),code);
    encoding = enc == encodings.end() ? 0 : int(enc-encodings.begin());
    sums.clear();
    parsed = selected;
    raw = hex(selected);
    first = "0";
    last = number(parsed.empty() ? 0 : parsed.size()-1);
    error.clear();
    plain = mode==2 ? decode(selected,encodings[encoding]) : "";
}

void Tools::parse() {
    error.clear();
    parsed.clear();
    if (raw.empty()) return;
    try { parsed = parseHex(raw); }
    catch (const std::runtime_error& e) { error = e.what(); }
}

bool Tools::draw(UI& u, R r) {
    if (mode==0) return inspect(u,r);
    if (mode==1) return calculate(u,r);
    return convert(u,r);
}

bool Tools::inspect(UI& u, R r) {
    auto& c = u.c;
    float x=r.x, y=r.y, w=r.w;
    if (u.edit({x,y,w,70},"tool.bytes",raw,"选择一条报文或输入 HEX，例如 00 00 80 3F",true,true)) parse();
    u.text({x,y+80,46,32},"偏移",c.sub);
    u.edit({x+46,y+80,88,32},"tool.index",first,"0");
    size_t i=0;
    bool valid=offset(first,i) && i<parsed.size();
    if (u.button({x+146,y+80,86,32},"上一字节",0,valid && i)) {
        first=number(--i);u.redraw();
    }
    if (u.button({x+240,y+80,86,32},"下一字节",0,valid && i+1<parsed.size())) {
        first=number(++i);u.redraw();
    }
    u.text({x+332,y+80,w-332,32},number(parsed.size())+" B",c.mute,13,false,2,true);
    R panel{x,y+124,w,r.h-172};
    u.fill(panel,c.low,8);
    if (!valid) {
        string message=!error.empty()?error:parsed.empty()?"请输入十六进制数据":"偏移超出了字节数";
        u.text(panel,message,raw.empty()?c.mute:c.red,13,false,1);
    } else {
        const uint8_t* value=parsed.data()+i;
        auto b=*value;
        string bin;
        for(int bit=7;bit>=0;--bit)bin+=char('0'+((b>>bit)&1));
        const string summary="0x"+hex({b})+"     BIN "+bin+"     UINT8 "+number(b)+
                             "     INT8 "+number(std::bit_cast<int8_t>(b));
        u.text({x+14,panel.y+3,w-28,29},summary,c.action,13,true,0,true);
        u.line(x+12,panel.y+33,r.right()-12,panel.y+33,c.edge);
        float rowY=panel.y+36, column=(w-116)/2;
        const auto row=[&](const string& name,const string& le,const string& be,bool header=false) {
            u.text({x+14,rowY,84,23},name,header?c.mute:c.sub,13,false,0,!header);
            u.text({x+98,rowY,column,23},le,header?c.mute:c.text,13,false,0,!header);
            u.text({x+102+column,rowY,column,23},be,header?c.mute:c.text,13,false,0,!header);
            rowY+=23;
        };
        row("类型","小端 · LE","大端 · BE",true);
        const auto values=[&]<class T>(const char* name,T) {
            if (sizeof(T)<=parsed.size()-i)
                row(name,interpreted<T>(value,true),interpreted<T>(value,false));
            else row(name,"—","—");
        };
        values("Uint16",uint16_t{}); values("Int16",int16_t{});
        values("Uint32",uint32_t{}); values("Int32",int32_t{});
        values("Float32",float{}); values("Float64",double{});
    }
    if (!u.button({x,r.bottom()-35,w,35},"填入发送区",1,!parsed.empty())) return false;
    u.fillBytes(parsed);
    return true;
}

bool Tools::calculate(UI& u, R r) {
    auto& c = u.c;
    float x=r.x,y=r.y,w=r.w;
    if (u.edit({x,y,w,80},"tool.checksum",raw,"输入待校验的 HEX",true,true)) {
        parse();
        sums.clear();
        last=number(parsed.empty()?0:parsed.size()-1);
    }
    u.text({x,y+92,50,32},"从偏移",c.sub);
    if (u.edit({x+54,y+92,80,32},"tool.first",first,"0")) sums.clear();
    u.text({x+160,y+92,50,32},"到偏移",c.sub);
    if (u.edit({x+214,y+92,80,32},"tool.last",last,"0")) sums.clear();
    u.text({x+298,y+92,w-298,32},number(parsed.size())+" B",c.mute,13,false,2,true);
    u.text({x,y+132,w,24},"从 0 开始，包含起止字节。CRC16/Modbus 按低字节在前输出。",c.sub,12.5f);
    size_t begin=0,end=0;
    bool valid=offset(first,begin)&&offset(last,end)&&begin<=end&&end<parsed.size();
    R panel{x,y+166,w,r.h-214};
    u.fill(panel,c.low,8);
    if (u.combo({x,r.bottom()-35,132,35},algorithms,algorithm)) u.redraw();
    if (valid) {
        if (sums.empty()) {
            Bytes range(parsed.begin()+begin,parsed.begin()+end+1);
            for (const auto& kind : algorithms) sums.push_back(checksum(range,kind));
        }
        for (int i=0;i<int(algorithms.size());++i) {
            R row{x+6,panel.y+6+i*37.f,w-12,37};
            bool active=i==algorithm;
            if (active || u.over(row)) u.fill(row,active?c.selected:c.soft,6);
            if (u.over(row)) u.hand();
            if (u.hit(row)) {algorithm=i;u.redraw();}
            u.text({row.x+10,row.y,184,row.h},i==2?"CRC16 / Modbus":algorithms[i],active?c.action:c.sub,13,active);
            u.text({row.x+198,row.y,148,row.h},hex(sums[i]),c.text,15,true,0,true);
            if (active) u.icon({row.right()-36,row.y,28,row.h},"check",c.action,16);
        }
    } else {
        string message=!error.empty()?error:parsed.empty()?"输入待校验的数据":"请选择有效的字节范围";
        u.text(panel,message,raw.empty()?c.mute:c.red,13,false,1);
    }
    if (!u.button({r.right()-164,r.bottom()-35,164,35},"追加后填入发送区",1,valid)) return false;
    const auto& chosen=sums[algorithm];
    Bytes out=parsed;
    out.insert(out.end(),chosen.begin(),chosen.end());
    u.fillBytes(out);
    return true;
}

bool Tools::convert(UI& u, R r) {
    auto& c = u.c;
    float x=r.x,y=r.y,w=r.w;
    u.text({x,y,66,32},"文本编码",c.sub);
    if (u.combo({x+76,y,132,32},encodings,encoding)) u.redraw();
    u.edit({x,y+44,w,104},"tool.plain",plain,"输入文本",true,false);
    if (u.button({x,y+159,138,34},"↓ 转换为 HEX")) {
        parsed=encode(plain,encodings[encoding]);
        raw=hex(parsed);error.clear();u.redraw();
    }
    if (u.button({x+148,y+159,138,34},"↑ 解码为文本",0,!parsed.empty())) {
        plain=decode(parsed,encodings[encoding]);u.redraw();
    }
    if (u.edit({x,y+204,w,106},"tool.hex",raw,"输入 HEX",true,true)) parse();
    if (!error.empty()) u.text({x,y+310,w,26},error,c.red,12);
    else u.text({x+296,y+159,w-296,34},number(parsed.size())+" B",c.mute,13,false,2,true);
    if (u.button({x,r.bottom()-35,112,35},"复制 HEX",0,!parsed.empty())) {
        u.copy(raw);u.toast("已复制");
    }
    if (!u.button({r.right()-136,r.bottom()-35,136,35},"填入发送区",1,!parsed.empty())) return false;
    u.fillBytes(parsed);
    return true;
}
