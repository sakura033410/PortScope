#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Public strings and error messages are UTF-8; Win32 file paths are UTF-16.
using Bytes = std::vector<uint8_t>;
std::string hex(const Bytes& data, std::string sep = " ");
Bytes parseHex(const std::string& text);
std::string decode(const Bytes& data, const std::string& code);
// Pass one carry per port and direction. Clear it when reconnecting/changing codec.
std::string decodeChunk(const Bytes& data, const std::string& code, Bytes& carry);
Bytes encode(const std::string& text, const std::string& code);
uint16_t crc16(const Bytes& data);  // Modbus
Bytes checksum(const Bytes& data, const std::string& kind);  // wire order
Bytes packCommand(const std::string& text, int form, int eol, const std::string& code,
                  const std::string& check, Bytes* tail = nullptr);

struct PortInfo {
    std::string id, label, identity;
};
struct SerialConfig {
    int baud = 115200, bits = 8;
    double stop = 1;
    std::string parity = "N", flow = "none";
    bool rts = false, dtr = false, reconnect = false;
};
// The offline transport tests link a simulated driver at this boundary.
namespace serial_backend {
struct Wire {
    virtual ~Wire() = default;
    virtual Bytes read() = 0;
    virtual size_t write(const uint8_t* data, size_t length, const std::atomic<bool>& cancel) = 0;
    virtual void setLine(bool isRts, bool level) = 0;
    virtual unsigned pins() = 0;
};
std::vector<PortInfo> enumerate();
std::unique_ptr<Wire> attach(const PortInfo&, const SerialConfig&);
}
struct SerialEvent {
    std::string type, port, state, kind, message;
    // "data": raw byte chunk and UTC Unix milliseconds
    int64_t ms = 0;
    bool tx = false;
    Bytes bytes;
    // "pins"
    bool cts = false, dsr = false, ri = false, dcd = false;
    // "job": kind sequence/file; state running/done/cancelled/error
    uint64_t done = 0, total = 0;
    // "state": open/waiting/closed; "error"/"logError": message
};

class SerialTransport {
public:
    // Optional wakeup (e.g. PostMessage) is called on producer threads when
    // the event queue becomes nonempty. Drain poll() to empty, or poll by timer.
    explicit SerialTransport(std::function<void()> wakeup = {});
    ~SerialTransport();
    static std::vector<PortInfo> ports();  // sorted COMs, then LOOP
    std::vector<SerialEvent> poll(size_t maxEvents = 1024);
    // Calls on the owning thread. Validation/open errors throw std::runtime_error.
    void open(const std::string& port, const SerialConfig& config = {});
    void close(const std::string& port);
    void lines(const std::string& port, bool rts, bool dtr);
    void send(const std::string& port, Bytes data);
    using Rows = std::vector<std::pair<Bytes, int>>;  // bytes + wait ms
    void sequence(const std::string& port, Rows items, int repeat); // 0 = continuous
    void send_file(const std::string& port, const std::wstring& path,
                   const std::string& mode, int interval); // raw/lines/xmodem
    void cancel(const std::string& port);
    // Capture follows the tab across close/reopen. An empty path stops it
    // and drains all records accepted before this call, even before poll().
    void capture(const std::string& port, const std::wstring& path);
    void shutdown();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
