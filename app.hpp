#pragma once
#include "canvas.hpp"
#include "plot.hpp"
#include "protocol.hpp"
#include <array>

inline const vector<string> codes={"UTF-8","ASCII","GBK","UTF-16LE"},checks={"无","SUM8","XOR","CRC16","LRC"},eols={"无换行","CR","LF","CRLF"},forms={"文本","HEX"};
struct Command {
    string text; int form=0,eol=0;
    string code="UTF-8",check="无",name;
    int gap=500;
    bool enabled=true;
    J extra;
    Bytes pack(Bytes* tail=nullptr)const{return packCommand(text,form,eol,code,check,tail);}
    J json()const;
    bool same(const Command& d)const;
    static Command from(const J&);
};
// A driver read is not a message. Keep its timestamp and bytes intact for
// protocol / plot replay, independently of the monitor's presentation.
struct ReadBlock:Packet { bool streamStart=false; };
enum class Split { Auto, Lines, Raw, Idle };
struct RxRule { const char* id; const char* label; int gapMs; Split kind=Split::Idle; };
inline constexpr RxRule rxRules[]={
    {"auto","自动分行",30,Split::Auto},{"lines","按换行符",0,Split::Lines},
    {"gap5","间隔 5 ms",5},{"gap20","间隔 20 ms",20},
    {"gap50","间隔 50 ms",50},{"gap100","间隔 100 ms",100},
    {"raw","原始分块",0,Split::Raw}
};
struct Row:Packet {
    string time,decoded;
    uint64_t offset=0;
    bool binary=false;
    int key=-1;
    float height=0;
    bool match=true;
};
using RowRef=std::shared_ptr<Row>;
using Log=std::deque<RowRef>;
struct Tab {
    string id,state="closed",decoder="UTF-8",period="1000",query,jobType,repeat="1",lineGap="100";
    int view=2,page=0,dir=0,transfer=0;
    bool time=true,follow=true,paused=false,find=false,running=false;
    int64_t started=0;
    SerialConfig cfg;
    SerialEvent pins,job;
    Command draft;
    vector<Command> history;
    Bytes carry[2];
    std::deque<ReadBlock> blocks;
    bool streamStart=true;
    int rxMode=0;
    uint64_t baseOffset=0;
    Log log,held;
    RowRef selected;
    uint64_t rx=0,tx=0,dropped=0;
    size_t total=0;
    float scroll=0;
    int layoutKey=0;
    bool capture=false;
    wstring path;
    std::unique_ptr<Plot> plot;
    std::unique_ptr<Protocol> protocol;
    void init(const string&,const J&);
    void persist(J&);
    void append(SerialEvent&);
    void display(const ReadBlock&,const ReadBlock* previous,uint64_t offset);
    void restoreSelection();
    void recode();
    void clear();
    void remember(const Command&);
    void filter();
    void pause(bool);
    bool canSend()const{return state=="open"&&!running;}
    string summary()const;
};
struct Tools;
enum class Dialog {None,Ports,Close,Clear,Baud,History,Edit,Multi,File,Logs,Settings,Tool,Licenses};
enum class Grip {None,Side,Send,Split,SidebarScroll,LogScroll,DialogScroll};
struct App final:Canvas {
    J prefs=J::object();
    string active;
    std::map<string,Tab> sessions;
    vector<string> tabs;
    vector<PortInfo> ports;
    vector<Command> commands;
    SerialTransport io;
    Tab& tab(){return sessions.at(active);}
    bool collapsed=false,pinned=false,dense=false,closing=false,readonly=false;
    float sideWidth=0,sendHeight=0,ratio=.65f,sideScroll=0,tabsOffset=0;
    bool revealTab=true;
    uint64_t nextTick=0,nextScan=0,nextTimer=0;
    int idle=0;
    R caption,brand,readArea,entry,sideGrip,txGrip,splitGrip,rxSelector;
    Grip drag=Grip::None,focusGrip=Grip::None;
    int nudge=0;
    float dragX=0,dragY=0,dragBase=0;
    Dialog modal=Dialog::None;
    string closingId,number,cmdGap;
    Command editingCmd;
    int editIndex=-1,logFormat=0,logDir=0,toolId=0;
    bool deleteArmed=false,returnMulti=false;
    float dialogScroll=0;
    std::map<size_t,string> gapFields;
    std::shared_ptr<Tools> tools;
    bool blocked=false;
    string cmdError;
    int exitStatus=0;
    void load();
    void persist();
    void refresh(bool notify=false);
    void switchTo(const string&);
    void removeTab(const string&);
    void page(int);
    void power();
    void poll(size_t limit=4096);
    void tick();
    void send(const Command&);
    void batch();
    void timer(bool);
    void fillBytes(const Bytes&)override;
    void setDraft(const Command&);
    void exportLog();
    void capture();
    void open(Dialog);
    void commandDialog(int,const Command&,bool back=false);
    void openTool(int);
    void drawDialog();
    void drawCommands(R);
    void drawCommandEditor(R);
    void drawSettings(R);
    void drawTools(R);
    void render();
    void drawBody();
    void bar();
    void bottom();
    void sidebar(R);
    void mainPanel(R);
    void monitor(R);
    void rows(R,float,float,float,float,float);
    void sender(R);
    void restoreLayout();
    void pin(bool);
    bool grip(R,Grip,float& value,float current,float low,float high,float def,bool vertical,float unit=1);
    void scrollBar(R,float& pos,float extent,Grip,bool wheelEnabled=true);
    bool key(UINT);
    void closeApp();
    LRESULT message(UINT,WPARAM,LPARAM);
    int selfTest();
};
int integer(const string&,int low=0,int high=86400000);
string portLabel(const vector<PortInfo>&,const string&);
