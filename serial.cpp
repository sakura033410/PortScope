#include "serial.hpp"

#include <windows.h>
#include <setupapi.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <deque>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using std::string;
using std::wstring;
using std::runtime_error;

wstring toWide(const char* src, size_t len, UINT code = CP_UTF8, DWORD flags = 0) {
    if (!len) return {};
    int n = MultiByteToWideChar(code, flags, src, int(len), nullptr, 0);
    if (!n) throw runtime_error("无法解码输入文本");
    wstring result(n, 0);
    MultiByteToWideChar(code, flags, src, int(len), result.data(), n);
    return result;
}
string toUtf8(const wstring& wide) {
    if (wide.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    if (!n) throw runtime_error("无法编码为 UTF-8");
    string result(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), result.data(), n, nullptr, nullptr);
    return result;
}
int digit(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
} // namespace

std::string hex(const Bytes& data, std::string sep) {
    static constexpr char table[] = "0123456789ABCDEF";
    string out;
    out.reserve(data.size() * (2 + sep.size()));
    for (uint8_t b : data) {
        if (!out.empty()) out += sep;
        out += table[b >> 4];
        out += table[b & 15];
    }
    return out;
}

Bytes parseHex(const std::string& text) {
    const char* error = "HEX 每字节应为两位十六进制数";
    Bytes out;
    out.reserve(text.size()/2);
    int high = -1;
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char c = text[i];
        if (c == ',' || c == ' ' || (c >= 9 && c <= 13)) continue;
        if (c == '0' && i+1 < text.size() && (text[i+1] == 'x' || text[i+1] == 'X')) {
            ++i;
            continue;
        }
        int d = digit(c);
        if (d < 0) throw runtime_error(error);
        if (high < 0) high = d;
        else { out.push_back(uint8_t((high << 4) | d)); high = -1; }
    }
    if (high >= 0 || out.empty()) throw runtime_error(error);
    return out;
}

Bytes encode(const std::string& text, const std::string& code) {
    if (text.empty()) return {};
    if (code == "UTF-8") return Bytes(text.begin(), text.end());
    if (code == "ASCII") {
        for (unsigned char c : text)
            if (c > 127) throw runtime_error("ASCII 不支持此字符，请选择 UTF-8 或 GBK");
        return Bytes(text.begin(), text.end());
    }
    wstring wide = toWide(text.data(), text.size(), CP_UTF8, MB_ERR_INVALID_CHARS);
    if (code == "UTF-16LE") {
        auto first = reinterpret_cast<const uint8_t*>(wide.data());
        return Bytes(first, first + wide.size()*sizeof(wchar_t));
    }
    if (code != "GBK") throw runtime_error("不支持的编码");
    BOOL substituted = FALSE;
    Bytes result(wide.size()*2);
    int n = WideCharToMultiByte(936, WC_NO_BEST_FIT_CHARS, wide.data(), int(wide.size()),
                                reinterpret_cast<char*>(result.data()), int(result.size()), nullptr, &substituted);
    if (!n || substituted) throw runtime_error("GBK 不支持此字符，请改用 UTF-8");
    result.resize(n);
    return result;
}

namespace {
string decodePart(const Bytes& data, size_t n, const string& code) {
    if (!n) return {};
    if (code == "ASCII") {
        string out;
        out.reserve(n);
        for (size_t i=0; i<n; ++i) {
            if (data[i] < 128) out += char(data[i]);
            else out += "·";
        }
        return out;
    }
    if (code == "UTF-16LE") {
        wstring wide(n/2, 0);
        if (n >= 2) memcpy(wide.data(), data.data(), n & ~size_t(1));
        if (n % 2) wide += wchar_t(0xfffd);
        return toUtf8(wide);
    }
    if (code != "UTF-8" && code != "GBK") throw runtime_error("不支持的编码");
    auto bytes = reinterpret_cast<const char*>(data.data());
    if (code == "UTF-8" && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, int(n), nullptr, 0))
        return string(bytes, n);
    return toUtf8(toWide(bytes, n, code == "UTF-8" ? CP_UTF8 : 936));
}
} // namespace

std::string decode(const Bytes& data, const std::string& code) {
    return decodePart(data, data.size(), code);
}

std::string decodeChunk(const Bytes& data, const std::string& code, Bytes& carry) {
    Bytes joined;
    if (!carry.empty()) {
        joined.swap(carry);
        joined.insert(joined.end(), data.begin(), data.end());
    }
    const Bytes& src = joined.empty() ? data : joined;
    size_t n = src.size();
    if (code == "GBK") {
        // A trailing byte in 0x81..0xFE may itself be a valid trail byte.
        for (size_t i=0; i<n; ++i) {
            if (src[i] < 0x81 || src[i] > 0xfe) continue;
            if (i+1 == n) { --n; break; }
            if (src[i+1] >= 0x40 && src[i+1] <= 0xfe && src[i+1] != 0x7f) ++i;
        }
    } else if (code == "UTF-16LE") {
        n &= ~size_t(1);
        if (n >= 2 && (src[n-1] & 0xfc) == 0xd8) n -= 2;
    } else if (code == "UTF-8" && n) {
        size_t i = n-1;
        while (i && (src[i] & 0xc0) == 0x80 && n-i < 4) --i;
        uint8_t b = src[i];
        size_t bytes = b < 0xc2 || b > 0xf4 ? 1 : b < 0xe0 ? 2 : b < 0xf0 ? 3 : 4;
        if (n-i < bytes) n = i;
    }
    if (n < src.size()) carry.assign(src.begin()+n, src.end());
    return decodePart(src, n, code);
}

uint16_t crc16(const Bytes& data) {
    uint16_t c = 0xffff;
    for (auto b : data) {
        c ^= b;
        for (int i=0; i<8; ++i) c = (c>>1) ^ ((c & 1) ? 0xa001 : 0);
    }
    return c;
}
Bytes checksum(const Bytes& data, const std::string& kind) {
    if (kind == "无") return {};
    if (kind == "CRC16") {
        uint16_t c = crc16(data);
        return {uint8_t(c), uint8_t(c>>8)};
    }
    if (kind != "XOR" && kind != "SUM8" && kind != "LRC") throw runtime_error("无效的校验方式");
    bool xorMode = kind == "XOR";
    uint8_t value = 0;
    for (auto b : data) value = uint8_t(xorMode ? (value ^ b) : (value + b));
    return {kind == "LRC" ? uint8_t(-value) : value};
}
Bytes packCommand(const std::string& text, int form, int eol, const std::string& code,
                  const std::string& check, Bytes* tail) {
    static constexpr const char* endings[] = {"", "\r", "\n", "\r\n"};
    if (text.empty()) throw runtime_error("请输入发送内容");
    if ((form != 0 && form != 1) || eol < 0 || eol >= 4) throw runtime_error("发送参数无效");
    Bytes data = form ? parseHex(text) : encode(text + endings[eol], code);
    if (form) for (const char* p=endings[eol]; *p; ++p) data.push_back(*p);
    auto sum = checksum(data, check);
    data.insert(data.end(), sum.begin(), sum.end());
    if (tail) *tail = std::move(sum);
    return data;
}

namespace {
bool validCom(const string& id) {
    return id.size() >= 4 && id.starts_with("COM") && id[3] != '0' &&
           id.find_first_not_of("0123456789", 3) == string::npos;
}
struct Cancelled {};
struct Disconnected : runtime_error { using runtime_error::runtime_error; };
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
}

#ifndef PORTSCOPE_SERIAL_TEST
namespace serial_backend {
namespace {
[[noreturn]] void winFailure(const char* action, DWORD error=GetLastError()) {
    wchar_t reason[512]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   error, 0, reason, DWORD(std::size(reason)), nullptr);
    string why = toUtf8(reason);
    while (!why.empty() && (why.back() == '\r' || why.back() == '\n')) why.pop_back();
    throw Disconnected(string(action) + " (" + std::to_string(error) + ") " + why);
}
struct DeviceList {
    HDEVINFO value;
    ~DeviceList() { if (value != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(value); }
};

class WinWire final : public Wire {
    Handle device;
    Handle rxDone{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle txDone{CreateEventW(nullptr, TRUE, FALSE, nullptr)};

    DWORD complete(OVERLAPPED& ov, const std::atomic<bool>* cancel) {
        const auto deadline = Clock::now() + (cancel ? 1800ms : 500ms);
        DWORD count = 0;
        bool interrupted = false;
        for (;;) {
            DWORD state = WaitForSingleObject(ov.hEvent, 10);
            if (state == WAIT_OBJECT_0) break;
            if (state != WAIT_TIMEOUT || (cancel && cancel->load()) || Clock::now() >= deadline) {
                interrupted = true;
                CancelIoEx(device.value, &ov);
                break;
            }
        }
        // A cancelled overlapped operation still owns its buffer until completion.
        if (GetOverlappedResult(device.value, &ov, &count, TRUE)) return count;
        if (cancel && cancel->load()) throw Cancelled{};
        if (interrupted && cancel) throw runtime_error("发送超时，请检查波特率、流控和接线");
        winFailure(cancel ? "写入串口失败" : "读取串口失败");
    }
    static HANDLE openPort(const string& id) {
        auto path = L"\\\\.\\" + toWide(id.data(), id.size());
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) winFailure("无法打开串口，请检查端口占用和驱动");
        return h;
    }
public:
    WinWire(const string& id, const SerialConfig& cfg) : device(openPort(id)) {
        if (!rxDone.value || !txDone.value) winFailure("创建串口事件失败");
        SetupComm(device.value, 65536, 8192);
        DCB state{};
        state.DCBlength = sizeof(state);
        if (!GetCommState(device.value, &state)) winFailure("读取串口参数失败");
        state.BaudRate = cfg.baud;
        state.ByteSize = BYTE(cfg.bits);
        state.Parity = BYTE(string("NOEMS").find(cfg.parity));
        state.StopBits = cfg.stop == 1 ? ONESTOPBIT : cfg.stop == 1.5 ? ONE5STOPBITS : TWOSTOPBITS;
        state.fBinary = TRUE;
        state.fParity = cfg.parity != "N";
        state.fOutxCtsFlow = cfg.flow == "hardware";
        state.fRtsControl = cfg.flow == "hardware" ? RTS_CONTROL_HANDSHAKE :
                            cfg.rts ? RTS_CONTROL_ENABLE : RTS_CONTROL_DISABLE;
        state.fDtrControl = cfg.dtr ? DTR_CONTROL_ENABLE : DTR_CONTROL_DISABLE;
        state.fOutxDsrFlow = state.fDsrSensitivity = FALSE;
        state.fOutX = state.fInX = cfg.flow == "software";
        state.fTXContinueOnXoff = FALSE;
        state.XonChar = 0x11;
        state.XoffChar = 0x13;
        state.fNull = state.fErrorChar = state.fAbortOnError = FALSE;
        if (!SetCommState(device.value, &state)) winFailure("配置串口失败，请检查串口参数");
        // Return buffered data immediately, otherwise wait for the first byte for up to 20 ms.
        COMMTIMEOUTS timeouts{MAXDWORD, MAXDWORD, 20, 0, 1500};
        if (!SetCommTimeouts(device.value, &timeouts)) winFailure("设置串口超时失败");
        PurgeComm(device.value, PURGE_RXCLEAR | PURGE_TXCLEAR);
    }
    Bytes read() override {
        uint8_t buf[32768];
        OVERLAPPED ov{};
        ov.hEvent = rxDone.value;
        DWORD n = 0;
        if (!ReadFile(device.value, buf, sizeof(buf), &n, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) winFailure("读取串口失败");
            n = complete(ov, nullptr);
        }
        return Bytes(buf, buf+n);
    }
    size_t write(const uint8_t* data, size_t length, const std::atomic<bool>& cancel) override {
        OVERLAPPED ov{};
        ov.hEvent = txDone.value;
        DWORD n = 0;
        if (cancel.load()) throw Cancelled{};
        if (!WriteFile(device.value, data, DWORD(length), &n, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) winFailure("写入串口失败");
            n = complete(ov, &cancel);
        }
        return n;
    }
    void setLine(bool isRts, bool level) override {
        DWORD op = isRts ? (level ? SETRTS : CLRRTS) : (level ? SETDTR : CLRDTR);
        if (!EscapeCommFunction(device.value, op)) winFailure("切换控制线失败");
    }
    unsigned pins() override {
        DWORD state = 0;
        if (!GetCommModemStatus(device.value, &state)) {
            DWORD err = GetLastError();
            if (err != ERROR_INVALID_FUNCTION && err != ERROR_NOT_SUPPORTED)
                winFailure("读取信号线失败", err);
        }
        return state;
    }
};
} // namespace

std::vector<PortInfo> enumerate() {
    std::vector<PortInfo> all;
    // PnP Ports and Modem classes. Device instance IDs include the interface
    // and distinguish an adapter by serial number, or by its USB socket.
    for (DWORD cls : {0x4d36e978u, 0x4d36e96du}) {
        GUID guid{cls,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}};
        DeviceList set{SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT)};
        if (set.value == INVALID_HANDLE_VALUE) continue;
        SP_DEVINFO_DATA rec{};
        rec.cbSize = sizeof rec;
        for (DWORD i=0; SetupDiEnumDeviceInfo(set.value, i, &rec); ++i) {
            HKEY key = SetupDiOpenDevRegKey(set.value, &rec, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_QUERY_VALUE);
            if (key == INVALID_HANDLE_VALUE) continue;
            wchar_t name[64]{}, description[1024]{}, instance[1024]{};
            DWORD size = sizeof(name) - sizeof(wchar_t), type = 0;
            LONG result = RegQueryValueExW(key, L"PortName", nullptr, &type, reinterpret_cast<BYTE*>(name), &size);
            RegCloseKey(key);
            if (result != ERROR_SUCCESS || type != REG_SZ) continue;
            CharUpperBuffW(name, DWORD(wcslen(name)));
            string id = toUtf8(name);
            if (!validCom(id)) continue;
            if (!SetupDiGetDeviceRegistryPropertyW(set.value, &rec, SPDRP_FRIENDLYNAME, nullptr,
                    reinterpret_cast<BYTE*>(description), sizeof(description)-sizeof(wchar_t), nullptr))
                SetupDiGetDeviceRegistryPropertyW(set.value, &rec, SPDRP_DEVICEDESC, nullptr,
                    reinterpret_cast<BYTE*>(description), sizeof(description)-sizeof(wchar_t), nullptr);
            string label = toUtf8(description);
            string suffix = "(" + id + ")";
            if (label.ends_with(suffix)) label.resize(label.size()-suffix.size());
            while (!label.empty() && label.back() == ' ') label.pop_back();
            string keyId;
            if (SetupDiGetDeviceInstanceIdW(set.value, &rec, instance, DWORD(std::size(instance)), nullptr))
                keyId = toUtf8(instance);
            all.push_back({id, label.empty() ? "串口" : label, std::move(keyId)});
        }
    }
    return all;
}
std::unique_ptr<Wire> attach(const PortInfo& info, const SerialConfig& cfg) {
    return std::make_unique<WinWire>(info.id, cfg);
}
} // namespace serial_backend
#endif

namespace {
constexpr const char* noPort = "串口未打开，请先连接";
void checkConfig(const SerialConfig& c) {
    if (c.baud < 1) throw runtime_error("波特率必须是正整数");
    if (c.bits < 5 || c.bits > 8 || (c.stop != 1 && c.stop != 1.5 && c.stop != 2))
        throw runtime_error("数据位或停止位无效");
    if (c.parity.size() != 1 || string("NOEMS").find(c.parity) == string::npos)
        throw runtime_error("校验位无效");
    if (c.flow != "none" && c.flow != "hardware" && c.flow != "software")
        throw runtime_error("流控设置无效");
}
PortInfo identify(const string& id) {
    if (id == "LOOP") return {"LOOP", "虚拟回环", {}};
    if (validCom(id)) {
        PortInfo match;
        for (const auto& info : serial_backend::enumerate()) {
            if (info.id != id) continue;
            if (!match.id.empty() && match.identity != info.identity)
                throw runtime_error("端口对应多个设备，请检查串口分配");
            match = info;
        }
        if (!match.id.empty()) return match;
    }
    throw runtime_error("找不到该串口，请刷新端口列表");
}

// One writer per recorded tab. A slow or failed file must not hold the
// serial event lock or delay receiving on other ports.
class Capture {
    struct Record { int64_t ms; bool tx; Bytes data; };
    Handle file;
    std::mutex lock;
    std::condition_variable ready;
    std::deque<Record> records;
    size_t bytes = 0;
    bool closing = false, overflow = false;
    std::thread writer;

    bool write(const Record& r) {
        std::time_t t = r.ms / 1000;
        std::tm local{};
        if (localtime_s(&local, &t)) return false;
        char stamp[48];
        std::snprintf(stamp, sizeof stamp, "%04d-%02d-%02d %02d:%02d:%02d.%03d\t%s\t",
            local.tm_year+1900, local.tm_mon+1, local.tm_mday, local.tm_hour, local.tm_min,
            local.tm_sec, int(r.ms%1000), r.tx ? "TX" : "RX");
        string line = stamp + hex(r.data, "") + "\r\n";
        DWORD n = 0;
        return WriteFile(file.value,line.data(),DWORD(line.size()),&n,nullptr) && n == line.size();
    }
    void run(std::function<void(string)> report) {
        string failure;
        for (;;) {
            std::unique_lock guard(lock);
            ready.wait(guard,[&]{return closing || !records.empty();});
            if (records.empty()) {
                if (overflow) failure = "日志写入速度不足，连续记录已停止";
                break;
            }
            Record r = std::move(records.front());
            records.pop_front();
            bytes -= r.data.size();
            guard.unlock();
            if (!write(r)) {
                failure = "日志写入失败，连续记录已停止，请检查可用空间和文件权限";
                guard.lock();
                closing = true;
                records.clear();
                break;
            }
        }
        if (!CloseHandle(std::exchange(file.value, INVALID_HANDLE_VALUE)) && failure.empty())
            failure = "日志文件关闭失败，请检查记录是否完整";
        if (!failure.empty()) report(std::move(failure));
    }
public:
    Capture(const wstring& path, std::function<void(string)> report)
        : file(CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)) {
        if (file.value == INVALID_HANDLE_VALUE || GetFileType(file.value) != FILE_TYPE_DISK)
            throw runtime_error("无法创建日志文件，请检查路径和文件占用");
        writer = std::thread(&Capture::run,this,std::move(report));
    }
    void enqueue(const SerialEvent& e) {
        std::lock_guard guard(lock);
        if (closing) return;
        if (bytes >= 16*1024*1024 || records.size() >= 65536) {
            closing = overflow = true;
        } else {
            records.push_back({e.ms,e.tx,e.bytes});
            bytes += e.bytes.size();
        }
        ready.notify_one();
    }
    ~Capture() {
        {
            std::lock_guard guard(lock);
            closing = true;
            ready.notify_one();
        }
        writer.join();
    }
};

// Bounded producer backlog, including LOOP file uploads. Never silently
// truncate a transfer just because the UI is busy redrawing.
class EventQueue {
    std::function<void()> notify;
    std::mutex lock;
    std::condition_variable drained;
    std::deque<SerialEvent> events;
    std::map<string,std::unique_ptr<Capture>> captures;
    size_t bytes = 0;
public:
    explicit EventQueue(std::function<void()> wakeup) : notify(std::move(wakeup)) {}
    void capture(const string& port, const wstring& path) {
        std::unique_ptr<Capture> next;
        if (!path.empty()) next = std::make_unique<Capture>(path,[this,port](string message){
            SerialEvent e;
            e.type = "logError";
            e.port = port;
            e.message = std::move(message);
            push(std::move(e));
        });
        // The swap and push() use the same boundary. Release the lock before
        // joining the old writer, which may itself be posting a logError.
        std::lock_guard guard(lock);
        if (next) captures[port].swap(next);
        else if (auto it=captures.find(port); it!=captures.end()) {
            next = std::move(it->second);
            captures.erase(it);
        }
    }
    void stopCaptures() {
        decltype(captures) old;
        std::lock_guard guard(lock);
        old.swap(captures);
    }
    void throttle(const std::atomic<bool>& cancel) {
        std::unique_lock guard(lock);
        while ((bytes >= 8*1024*1024 || events.size() >= 20000) && !cancel)
            drained.wait_for(guard, 15ms);
    }
    void push(SerialEvent e) {
        std::unique_lock guard(lock);
        bool signal = events.empty();
        if (e.type == "data") {
            auto it = captures.find(e.port);
            if (it != captures.end()) it->second->enqueue(e);
        }
        bytes += e.bytes.size();
        events.emplace_back(std::move(e));
        guard.unlock();
        if (signal && notify) notify();
    }
    std::vector<SerialEvent> pop(size_t limit) {
        std::unique_lock guard(lock);
        std::vector<SerialEvent> batch;
        limit = std::min(limit, events.size());
        batch.reserve(limit);
        while (limit--) {
            bytes -= events.front().bytes.size();
            batch.emplace_back(std::move(events.front()));
            events.pop_front();
        }
        guard.unlock();
        if (!batch.empty()) drained.notify_all();
        return batch;
    }
};

struct Task {
    string kind, mode;
    Bytes bytes;
    SerialTransport::Rows rows;
    std::unique_ptr<FILE, decltype(&fclose)> file{nullptr, fclose};
    int interval = 0;
    uint64_t done = 0, total = 0;
    Clock::time_point reported{};
};

class Session {
    EventQueue& queue;
    const PortInfo info;
    SerialConfig cfg;
    const size_t chunk;
    std::unique_ptr<serial_backend::Wire> wire;  // null for LOOP
    std::thread reader, writer;
    std::mutex lock;
    std::condition_variable changed;
    std::atomic<bool> online{false}, stopping{false}, cancelled{false}, finished{false};
    std::deque<Task> outbox;
    std::deque<uint8_t> replies;
    bool jobActive = false, xmodemActive = false;
    size_t pending = 0;
    string writeFault;

    SerialEvent event(const char* type) const {
        SerialEvent e;
        e.port = info.id;
        e.type = type;
        return e;
    }
    void state(const char* status, const string& message) {
        auto e = event("state");
        e.state = status;
        e.message = message;
        queue.push(std::move(e));
    }
    void data(bool tx, Bytes bytes) {
        auto e = event("data");
        e.ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch()).count();
        e.tx = tx;
        e.bytes = std::move(bytes);
        queue.push(std::move(e));
    }
    void progress(Task& task, const string& status = "running", const string& message = "发送中") {
        auto now = Clock::now();
        if (status == "running" && now - task.reported < 80ms) return;
        task.reported = now;
        auto e = event("job");
        e.kind = task.kind;
        e.state = status;
        e.done = task.done;
        e.total = task.total;
        e.message = message;
        queue.push(std::move(e));
    }
    void requireOpen() const {
        if (!online || stopping) throw runtime_error(noPort);
    }
    void check() const {
        if (cancelled || stopping || !online) throw Cancelled{};
    }
    void delay(int ms) {
        if (!ms) return;
        std::unique_lock guard(lock);
        if (changed.wait_for(guard, std::chrono::milliseconds(ms), [&]{ return cancelled.load(); }))
            throw Cancelled{};
    }
    void attach() {
        auto device = info.id == "LOOP" ? nullptr : serial_backend::attach(info, cfg);
        std::lock_guard guard(lock);
        if (stopping) return;
        wire = std::move(device);
        writeFault.clear();
        cancelled = false;
        online = true;
        try { writer = std::thread(&Session::writeLoop, this); }
        catch (...) { online = false; wire.reset(); throw; }
        state("open", "已连接");
    }
    void detach() {
        {
            std::lock_guard guard(lock);
            online = false;
            cancelled = true;
            changed.notify_all();
        }
        if (writer.joinable()) writer.join();
        wire.reset();
    }
    void readLoop() {
        unsigned previous = ~0u;
        Clock::time_point nextPins{};
        while (online && !stopping) {
            if (Clock::now() >= nextPins) {
                unsigned pins;
                if (wire) pins = wire->pins();
                else {
                    std::lock_guard guard(lock);
                    pins = MS_RLSD_ON | (cfg.rts ? MS_CTS_ON : 0) | (cfg.dtr ? MS_DSR_ON : 0);
                }
                if (pins != previous) {
                    auto e = event("pins");
                    e.cts = pins & MS_CTS_ON;
                    e.dsr = pins & MS_DSR_ON;
                    e.ri  = pins & MS_RING_ON;
                    e.dcd = pins & MS_RLSD_ON;
                    queue.push(std::move(e));
                    previous = pins;
                }
                nextPins = Clock::now() + 250ms;
            }
            if (!wire) {
                std::unique_lock guard(lock);
                changed.wait_until(guard, nextPins, [&]{return stopping.load();});
                continue;
            }
            auto bytes = wire->read();
            if (bytes.empty()) continue;
            {
                std::lock_guard guard(lock);
                if (xmodemActive) {
                    for (auto b : bytes) {
                        if (replies.size() >= 128) break;
                        if (b == 6 || b == 21 || b == 24 || b == 67) replies.push_back(b);
                    }
                    changed.notify_all();
                }
            }
            data(false, std::move(bytes));
            queue.throttle(stopping);
        }
    }
    void supervise() {
        string failure;
        for (;;) {
            try { readLoop(); }
            catch (const std::exception& e) { failure = e.what(); }
            // Stop and settle the old job before any replacement handle is published.
            detach();
            if (stopping) break;
            if (!writeFault.empty()) failure = writeFault;
            failure = "串口已断开：" + failure;
            if (!cfg.reconnect || info.identity.empty()) {
                if (cfg.reconnect) failure += "；无法确认设备身份，请手动重连";
                break;
            }
            state("waiting", "串口断开，等待原设备重新连接");
            while (!stopping) {
                std::unique_lock guard(lock);
                if (changed.wait_for(guard, 1s, [&]{return stopping.load();})) break;
                guard.unlock();
                try {
                    if (identify(info.id).identity != info.identity || stopping) continue;
                    attach();
                    break;
                } catch (const std::exception&) { /* unplugged or busy, retry same device only */ }
            }
            // A failed write can already have cleared online after attach().
            // Still join that writer through the next detach().
            if (!writer.joinable()) break;
        }
        finished = true;
        state("closed", stopping ? "串口已关闭" : failure);
    }
    void writeBytes(const Bytes& bytes) {
        for (size_t offset=0; offset<bytes.size();) {
            queue.throttle(cancelled);
            check();
            size_t n = std::min(chunk, bytes.size()-offset);
            auto p = bytes.data()+offset;
            size_t sent = wire ? wire->write(p, n, cancelled) : n;
            if (sent) {
                data(true, Bytes(p, p+sent));
                if (!wire) data(false, Bytes(p, p+sent));
            }
            if (sent != n) {
                check();
                throw runtime_error("数据未完整写入串口，请检查波特率、流控和接线");
            }
            offset += n;
        }
    }
    void runSequence(Task& task) {
        while (!task.total || task.done < task.total) {
            for (auto& [bytes, pause] : task.rows) {
                writeBytes(bytes);
                ++task.done;
                progress(task);
                if (task.done != task.total) delay(pause);
            }
        }
    }
    int reply(bool handshake) {
        auto end = Clock::now() + (handshake ? 30s : 10s);
        std::unique_lock guard(lock);
        while (Clock::now() < end) {
            if (!changed.wait_until(guard, end, [&]{ return cancelled.load() || !replies.empty(); })) break;
            check();
            int value = replies.front();
            replies.pop_front();
            if (value == 24) throw runtime_error("接收方取消了 XMODEM 传输");
            if (value == 21 || value == (handshake ? 67 : 6)) return value;
        }
        return -1;
    }
    void xmodemPacket(const Bytes& packet) {
        for (int i=0; i<10; ++i) {
            writeBytes(packet);
            if (reply(false) == 6) return;
        }
        throw runtime_error("XMODEM 未收到确认，已达重试上限");
    }
    void runXmodem(Task& task) {
        int how = reply(true);
        if (how == -1) throw runtime_error("XMODEM 握手超时，请先启动接收方");
        uint8_t seq = 1;
        while (task.done < task.total) {
            size_t n = std::min<uint64_t>(128, task.total-task.done);
            Bytes packet(131, 0x1a);
            packet[0] = 1;
            packet[1] = seq;
            packet[2] = uint8_t(~seq);
            if (fread(packet.data()+3, 1, n, task.file.get()) != n) throw runtime_error("文件读取失败或长度已改变");
            // XMODEM uses CCITT with initial value zero, high byte first.
            uint16_t c = 0;
            for (size_t i=3; i<131; ++i) {
                if (how == 21) c += packet[i];
                else {
                    c ^= uint16_t(packet[i] << 8);
                    for (int bit=0; bit<8; ++bit) c = uint16_t((c<<1) ^ ((c&0x8000) ? 0x1021 : 0));
                }
            }
            if (how == 67) packet.push_back(uint8_t(c>>8));
            packet.push_back(uint8_t(c));
            xmodemPacket(packet);
            ++seq;
            task.done += n;
            progress(task);
        }
        xmodemPacket({4});
    }
    void runFile(Task& task) {
        check();
        if (task.mode == "xmodem") return runXmodem(task);
        Bytes bytes;
        bytes.reserve(chunk);
        while (task.done < task.total) {
            size_t n = std::min<uint64_t>(chunk, task.total-task.done);
            bool lineMode = task.mode == "lines";
            if (lineMode) {
                bytes.clear();
                while (bytes.size() < n) {
                    int c = fgetc(task.file.get());
                    if (c == EOF) throw runtime_error("文件读取失败或长度已改变");
                    bytes.push_back(uint8_t(c));
                    if (c == '\n') break;
                }
            } else {
                bytes.resize(n);
                if (fread(bytes.data(), 1, n, task.file.get()) != n)
                    throw runtime_error("文件读取失败或长度已改变");
            }
            writeBytes(bytes);
            task.done += bytes.size();
            progress(task);
            if (lineMode && bytes.back() == '\n' && task.done < task.total) delay(task.interval);
        }
    }
    void writeLoop() {
        for (;;) {
            std::unique_lock guard(lock);
            changed.wait(guard, [&]{return !outbox.empty() || !online;});
            if (outbox.empty()) return;
            Task task = std::move(outbox.front());
            outbox.pop_front();
            guard.unlock();
            string status = "done", message = "发送完成";
            try {
                if (task.kind.empty()) writeBytes(task.bytes);
                else if (task.kind == "sequence") runSequence(task);
                else runFile(task);
            } catch (Cancelled&) {
                status = "cancelled";
                message = "发送已停止";
            } catch (const Disconnected& e) {
                std::lock_guard fault(lock);
                writeFault = e.what();
                online = false;
                cancelled = true;
                status = "error";
                message = "发送失败：" + writeFault;
            } catch (const std::exception& e) {
                status = "error";
                message = string("发送失败：") + e.what();
            }
            guard.lock();
            --pending;
            if (!task.kind.empty()) {
                jobActive = xmodemActive = false;
                replies.clear();
                progress(task, status, message);
            } else if (status == "error") {
                auto e = event("error");
                e.message = message;
                queue.push(std::move(e));
            }
        }
    }
public:
    Session(EventQueue& target, PortInfo port, const SerialConfig& settings)
        : queue(target), info(std::move(port)), cfg(settings),
          chunk(size_t(std::clamp(cfg.baud/30, 1, 4096))) {}
    ~Session() {
        stop();
        if (reader.joinable()) reader.join();
        else if (writer.joinable()) detach();
    }
    void start() {
        attach();
        reader = std::thread(&Session::supervise, this);
    }
    bool closed() const { return finished; }
    void lines(bool rts, bool dtr) {
        std::lock_guard guard(lock);
        requireOpen();
        if (cfg.flow == "hardware" && cfg.rts != rts)
            throw runtime_error("硬件流控正在管理 RTS，不能手动切换");
        if (cfg.rts != rts) {
            if (wire) wire->setLine(true, rts);
            cfg.rts = rts;
        }
        if (cfg.dtr != dtr) {
            if (wire) wire->setLine(false, dtr);
            cfg.dtr = dtr;
        }
    }
    void submit(Task item) {
        std::lock_guard guard(lock);
        requireOpen();
        if (jobActive || (!item.kind.empty() && pending))
            throw runtime_error("串口正在发送，请先停止或等待完成");
        if (pending >= 64) throw runtime_error("发送队列已满，请降低发送频率");
        if (item.mode == "xmodem" && (cfg.bits != 8 || cfg.flow == "software"))
            throw runtime_error("XMODEM 需使用 8 数据位并关闭软件流控");
        outbox.emplace_back(std::move(item));
        cancelled = false;
        ++pending;
        auto& task = outbox.back();
        if (!task.kind.empty()) {
            jobActive = true;
            xmodemActive = task.mode == "xmodem";
            progress(task, "running", xmodemActive ? "等待接收方握手" : "发送中");
        }
        changed.notify_all();
    }
    void cancel() {
        std::lock_guard guard(lock);
        if (jobActive) { cancelled = true; changed.notify_all(); }
    }
    void stop() {
        std::lock_guard guard(lock);
        stopping = true;
        cancelled = true;
        changed.notify_all();
    }
};
} // namespace

struct SerialTransport::Impl {
    EventQueue events;
    std::map<string, std::unique_ptr<Session>> sessions;
    bool stopped = false;
    explicit Impl(std::function<void()> wakeup) : events(std::move(wakeup)) {}
    Session& session(const string& port) {
        auto it = sessions.find(port);
        if (it == sessions.end()) throw runtime_error(noPort);
        return *it->second;
    }
};
SerialTransport::SerialTransport(std::function<void()> wakeup) : impl(std::make_unique<Impl>(std::move(wakeup))) {}
SerialTransport::~SerialTransport() { shutdown(); }
std::vector<PortInfo> SerialTransport::ports() {
    auto result = serial_backend::enumerate();
    std::sort(result.begin(), result.end(), [](const PortInfo& a, const PortInfo& b) {
        return a.id.size() == b.id.size() ? a.id < b.id : a.id.size() < b.id.size();
    });
    result.erase(std::unique(result.begin(), result.end(), [](const PortInfo& a, const PortInfo& b) {
        return a.id == b.id;
    }), result.end());
    result.push_back(identify("LOOP"));
    return result;
}
std::vector<SerialEvent> SerialTransport::poll(size_t limit) { return impl->events.pop(limit); }
void SerialTransport::open(const string& port, const SerialConfig& config) {
    checkConfig(config);
    if (impl->stopped) throw runtime_error("串口服务已停止");
    auto it = impl->sessions.find(port);
    if (it != impl->sessions.end()) {
        if (!it->second->closed()) throw runtime_error("串口已打开或正在重连，请先关闭");
        impl->sessions.erase(it);
    }
    auto session = std::make_unique<Session>(impl->events, identify(port), config);
    session->start();
    impl->sessions.emplace(port, std::move(session));
}
void SerialTransport::close(const string& port) { impl->sessions.erase(port); }
void SerialTransport::lines(const string& port, bool rts, bool dtr) {
    impl->session(port).lines(rts, dtr);
}
void SerialTransport::send(const string& port, Bytes data) {
    if (data.empty()) throw runtime_error("发送内容不能为空");
    Task task;
    task.bytes = std::move(data);
    impl->session(port).submit(std::move(task));
}
void SerialTransport::sequence(const string& port, Rows items, int repeat) {
    if (repeat < 0 || items.empty()) throw runtime_error("请检查指令列表和循环次数");
    bool hasDelay = false;
    for (const auto& [bytes, wait] : items) {
        if (bytes.empty()) throw runtime_error("发送内容不能为空");
        if (wait < 0) throw runtime_error("间隔必须是非负毫秒整数");
        if (wait > 0) hasDelay = true;
    }
    if (!repeat && !hasDelay) throw runtime_error("无限循环时需要设置大于零的发送间隔");
    Task task;
    task.kind = "sequence";
    task.total = items.size()*uint64_t(repeat);
    task.rows = std::move(items);
    impl->session(port).submit(std::move(task));
}
void SerialTransport::send_file(const string& port, const wstring& path, const string& mode, int interval) {
    auto& session = impl->session(port);
    if (mode != "raw" && mode != "lines" && mode != "xmodem") throw runtime_error("不支持的文件发送方式");
    if (interval < 0) throw runtime_error("间隔必须是非负毫秒整数");
    Task task;
    task.kind = "file";
    task.mode = mode;
    task.interval = interval;
    task.file.reset(_wfopen(path.c_str(), L"rb"));
    if (!task.file || _fseeki64(task.file.get(), 0, SEEK_END) != 0) throw runtime_error("文件不存在或无法打开");
    auto size = _ftelli64(task.file.get());
    if (size < 0 || _fseeki64(task.file.get(), 0, SEEK_SET) != 0) throw runtime_error("文件无法读取");
    task.total = uint64_t(size);
    session.submit(std::move(task));
}
void SerialTransport::cancel(const string& port) { impl->session(port).cancel(); }
void SerialTransport::capture(const string& port, const wstring& path) {
    if (impl->stopped && !path.empty()) throw runtime_error("串口服务已停止");
    if (port != "LOOP" && !validCom(port)) throw runtime_error("无效的串口名称");
    impl->events.capture(port,path);
}
void SerialTransport::shutdown() {
    impl->stopped = true;
    for (auto& [id, port] : impl->sessions) port->stop();
    impl->sessions.clear();
    impl->events.stopCaptures();
}
