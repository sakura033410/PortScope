#include "app.hpp"
#include <iterator>

namespace {
// Read into a separate group: a single malformed row must not partially append.
vector<Command> readCommands(const wstring& path){
    auto json=J::parse(readFile(path,4000000),nullptr,false);
    if(json.is_discarded())throw runtime_error("指令文件格式不正确");
    const char* invalid="指令格式无效，请使用 PortScope 导出的 JSON 文件（最多 500 条）";
    if(!json.contains("items"))throw runtime_error(invalid);
    const auto& rows=json.at("items");
    if(!rows.is_array()||rows.empty()||rows.size()>500)throw runtime_error(invalid);
    vector<Command> group;
    group.reserve(rows.size());
    for(auto& row:rows){
        // Drafts allow missing names and delays. Imported commands require both,
        // and conversion to int alone would silently truncate fractional delays.
        try{
            if(!row.at("name").is_string())throw runtime_error(invalid);
            for(auto key:{"gap","form","eol"}){
                auto& n=row.at(key);
                if(!n.is_number()||n<0||n>86400000||std::trunc(n.get<double>())!=n.get<double>())
                    throw runtime_error(invalid);
            }
            group.emplace_back(Command::from(row));
            if(wide(group.back().name).size()>40)throw runtime_error(invalid);
        }catch(const J::exception&){throw runtime_error(invalid);}
        try{group.back().pack();}
        catch(const runtime_error& e){throw runtime_error("第 "+to_string(group.size())+" 条指令："+e.what());}
    }
    return group;
}
}

void App::commandDialog(int i,const Command& initial,bool back){
    editingCmd=i<0?initial:commands.at(i);
    open(Dialog::Edit);
    editIndex=i;returnMulti=back;deleteArmed=false;
    cmdGap=to_string(editingCmd.gap);
}

void App::drawCommandEditor(R r){
    auto& d=editingCmd;
    const float h=32, y=r.bottom()-h, gap=9;
    text({r.x,r.y,90,h},"名称",c.sub);
    edit({r.x+96,r.y,r.w-96,h},"cmd-name",d.name,"留空则显示指令内容");
    float middle=y-3*gap-2*h-20;
    edit({r.x,r.y+h+gap,r.w,middle-r.y-h-2*gap},"cmd-text",d.text,"输入文本或十六进制字节",true,true);
    float w=(r.w-3*gap)/4;
    auto cell=[&](int i){return R{r.x+i*(w+gap),middle,w,h};};
    int code=indexOf(codes,d.code),checkId=indexOf(checks,d.check);
    if(combo(cell(0),forms,d.form))d.eol=0;
    if(combo(cell(1),codes,code,!d.form))d.code=codes[code];
    combo(cell(2),eols,d.eol);
    if(combo(cell(3),checks,checkId))d.check=checks[checkId];
    middle+=h+gap;
    text({r.x,middle,96,h},"发送后等待",c.sub);
    edit({r.x+96,middle,108,h},"cmd-gap",cmdGap);
    text({r.x+212,middle,42,h},"ms",c.sub);
    text({r.x,y-gap-20,r.w,20},"多条发送使用此间隔。CRC16 采用 Modbus，低字节在前。",c.mute,12);

    auto finish=[&]{open(returnMulti?Dialog::Multi:Dialog::None);};
    if(editIndex>=0&&button({r.x,y,90,h},deleteArmed?"确认删除":"删除",4)){
        if(!deleteArmed){deleteArmed=true;redraw();return;}
        commands.erase(commands.begin()+editIndex);gapFields.clear();changed();finish();return;
    }
    if(button({r.right()-150,y,70,h},"取消")){finish();return;}
    if(button({r.right()-70,y,70,h},"保存",1)){
        auto name=wide(d.name);
        constexpr auto whitespace=L" \t\r\n\v\f\u00a0\u3000";
        auto first=name.find_first_not_of(whitespace);
        if(first==wstring::npos)name.clear();
        else name=name.substr(first,name.find_last_not_of(whitespace)-first+1);
        if(name.size()>40)throw runtime_error("名称最多 40 个字符");
        if(wide(d.text).size()>131072)throw runtime_error("发送内容最多 131072 个字符");
        d.gap=integer(cmdGap);
        d.pack();
        d.name=utf(name);
        if(editIndex<0)commands.push_back(d);
        else commands.at(editIndex)=d;
        gapFields.clear();changed();finish();
    }
}

void App::batch(){
    auto& s=tab();
    int count=integer(s.repeat,0,1000000);
    SerialTransport::Rows items;
    for(const auto& d:commands)if(d.enabled)items.emplace_back(d.pack(),d.gap);
    if(items.empty())throw runtime_error("至少勾选一条指令");
    if(!s.canSend())throw runtime_error("请先打开串口或停止当前任务");
    io.sequence(s.id,std::move(items),count);
    s.running=true;s.jobType="sequence";s.job={};
    redraw();
}

void App::drawCommands(R r){
    auto& s=tab();
    constexpr float h=34, pitch=52;
    auto sync=[&]{
        for(auto& [i,value]:gapFields)if(i<commands.size()){
            try{commands[i].gap=integer(value);}
            catch(const runtime_error&){throw runtime_error("第 "+to_string(i+1)+" 条指令的间隔应为 0 至 86400000 之间的整数");}
        }
        integer(s.repeat,0,1000000);
    };
    if(button({r.x,r.y,76,h},"＋ 新增")){sync();commandDialog(-1,Command{},true);return;}
    if(button({r.x+86,r.y,96,h},"导入 JSON")){
        auto file=pick("commands.json",false);
        if(!file.empty()){
            auto group=readCommands(file);
            auto count=group.size();
            commands.insert(commands.end(),std::make_move_iterator(group.begin()),std::make_move_iterator(group.end()));
            changed();toast("已追加 "+to_string(count)+" 条指令");
        }
    }
    if(button({r.x+192,r.y,96,h},"导出 JSON")){
        sync();
        J items=J::array();for(auto& d:commands)items.push_back(d.json());
        save("commands.json",J{{"format","PortScope/1"},{"items",std::move(items)}}.dump(2));
    }
    text({r.x+299,r.y,r.w-299,h},"按顺序发送已勾选项，间隔单位为 ms。",c.mute,12);
    R list{r.x,r.y+h+12,r.w,r.h-2*h-24};
    if(commands.empty())text(list,"请先添加指令。",c.mute,13,false,1);
    scrollBar(list,dialogScroll,pitch*commands.size(),Grip::DialogScroll);
    // A child EDIT window cannot be clipped by Direct2D. Paint partial rows
    // as labels only until their input box has scrolled fully into the list.
    int move=-1,modify=-1;
    const float mouseX=mx;
    if(!over(list))mx=-100;
    clip(list);
    for(size_t i=size_t(dialogScroll/pitch);i<commands.size();++i){
        float top=list.y+i*pitch-dialogScroll;
        if(top>=list.bottom())break;
        auto& d=commands[i];
        float y=top+(pitch-h)/2, right=list.right()-14;
        float nameWidth=(list.w-228)/3;
        R box{r.x+7,y,22,h},name{r.x+34,y,nameWidth,h};
        R value{name.right()+7,y,right-181-name.right(),h},delay{right-166,y,90,h};
        bool visible=y>=list.y&&y+h<=list.bottom();
        if(over(list)&&my>=top&&my<top+pitch)fill({r.x,top,r.w-9,pitch-1},c.low,6);
        if(check(box,"",d.enabled))changed();
        text(name,d.name.empty()?"指令 "+to_string(i+1):d.name,c.text);
        text(value,d.text.substr(0,480),c.sub,13,false,0,true);
        if(over(value))tooltip(d.text.substr(0,800));
        if(over(name))tooltip(d.name);
        auto& gap=gapFields.try_emplace(i,to_string(d.gap)).first->second;
        if(visible){
            edit(delay,"seq-gap-"+to_string(i),gap);
            try{
                int next=integer(gap);
                if(next!=d.gap){d.gap=next;changed();}
            }catch(const runtime_error&){stroke(delay,c.red,7);}
        }else text(inset(delay,8,0),gap,c.sub);
        if(tool({right-68,y,30,h},"arrow-up","上移",i>0))move=int(i);
        if(tool({right-32,y,30,h},"pencil","编辑"))modify=int(i);
        line(r.x,top+pitch-1,right,top+pitch-1,c.edge);
    }
    unclip();mx=mouseX;
    if(move>0){
        sync();blur();
        std::swap(commands[move],commands[move-1]);gapFields.clear();
        dialogScroll=min(dialogScroll,(move-1)*pitch);
        changed();return;
    }
    if(modify>=0){sync();commandDialog(modify,commands.at(modify),true);return;}

    float y=r.bottom()-h;
    text({r.x,y,64,h},"循环次数",c.sub);
    edit({r.x+66,y,108,h},"seq-repeat",s.repeat);
    text({r.x+184,y,r.w-300,h},"0 表示连续循环",c.mute,12);
    if(button({r.right()-100,y,100,h},"开始发送",1,s.canSend(),s.canSend()?"":"请先打开串口或停止当前任务")){
        sync();batch();open(Dialog::None);
    }
}
