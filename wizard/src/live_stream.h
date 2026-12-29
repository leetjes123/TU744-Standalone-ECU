#pragma once
#include "../../include/stream_format.h"
#include <array>
#include <cstdint>
#include <vector>

// Decoder for the ECU's live stream (commands 36 and 37). The wire format is
// described in include/stream_format.h, which the firmware uses as well.
struct StreamRecord {
    std::array<uint16_t,STREAM_SLOTS> value{};
    int64_t ecuMs=0;       // ECU clock: when the control pass computed the values
    int64_t arrivalQpc=0;  // when the bytes reached this program
};
class StreamDecoder {
public:
    // The 78-byte answer to command 37 01. Starts a new session.
    bool begin(const unsigned char* start,int length);
    // A new turn was requested: these bytes may come back as an echo.
    void beginTurn(const unsigned char* request,int length);
    // Records whose values are all certain are appended to out, oldest first.
    void feed(const unsigned char* data,int length,int64_t qpc,std::vector<StreamRecord>& out);
    // The line went quiet without a turn mark; what is left is unusable.
    void silence();
    bool turnOver() const { return turnOver_; }
    bool refused() const { return refused_; }
    bool heard() const { return heard_; }          // something valid arrived this turn
    uint16_t generation() const { return uint16_t(start_[START_GENERATION]<<8|start_[START_GENERATION+1]); }
    // The same 76 bytes the ECU would have sent as live frame version 6.
    void rebuild(const StreamRecord& record,unsigned char frame[76]) const;
    uint32_t losses=0;     // interruptions: damaged or missing bytes
    uint32_t skipped=0;    // samples the ECU could not store
private:
    enum class Parsed { Record, Turn, More, Invalid };
    Parsed parse(size_t at,size_t& length,StreamRecord* record) const;
    void loss();
    void accept(size_t at,size_t length,int64_t qpc,std::vector<StreamRecord>& out);
    std::array<unsigned char,STREAM_START_BYTES> start_{};
    std::vector<unsigned char> buffer_, echo_;
    std::vector<StreamRecord> held_;               // waiting for an absolute value
    std::array<uint16_t,STREAM_SLOTS> now_{};
    std::array<bool,STREAM_SLOTS> unknown_{};
    int64_t ms_=0;
    int next_=0;
    int warm_=STREAM_GROUPS-1;                     // records before every slow group was sent once
    bool hunting_=false, resync_=false, turnOver_=false, refused_=false, heard_=false;
};
// Places ECU times on this computer's clock. Transport only ever adds delay,
// so the fastest delivery seen gives the offset; it may drift by 100 ppm.
class StreamClock {
public:
    void reset() { valid_=false; }
    int64_t toQpc(const StreamRecord& record,int64_t frequency);
private:
    bool valid_=false;
    int64_t offset_=0, lastMs_=0, lastQpc_=0;
};
