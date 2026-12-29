#include "live_stream.h"
#include <algorithm>
#include <cstring>

static uint16_t word(const unsigned char* p) { return uint16_t(p[0]<<8|p[1]); }
static unsigned char Crc8(const unsigned char* p,size_t n) {
    unsigned crc=STREAM_CRC_START;
    while(n--) {
        crc^=*p++;
        for(int bit=0;bit<8;++bit) crc=(crc&0x80 ? crc<<1^STREAM_CRC_POLY : crc<<1)&0xFF;
    }
    return static_cast<unsigned char>(crc);
}
bool StreamDecoder::begin(const unsigned char* start,int length) {
    if(!start || length!=STREAM_START_BYTES || start[START_VERSION]!=STREAM_VERSION || start[START_SLOTS]!=STREAM_SLOTS) return false;
    *this=StreamDecoder();
    std::copy(start,start+length,start_.begin());
    ms_=int64_t(word(start+START_CLOCK))<<16|word(start+START_CLOCK+2);
    // The ECU also starts from zero, so the first record carries every fast
    // slot and the first four together every slow one.
    return true;
}
void StreamDecoder::beginTurn(const unsigned char* request,int length) {
    buffer_.clear(); echo_.assign(request,request+length);
    turnOver_=refused_=heard_=false;
}
// Record holds the raw changes in `value` and the time byte in ecuMs.
StreamDecoder::Parsed StreamDecoder::parse(size_t at,size_t& length,StreamRecord* record) const {
    const size_t size=buffer_.size();
    if(at>=size) return Parsed::More;
    const unsigned char* b=buffer_.data()+at; const size_t have=size-at;
    if((b[0]&0xC0)==STREAM_TURN) {
        length=STREAM_TURN_BYTES;
        if(have<length) return Parsed::More;
        return Crc8(b,2)==b[2] ? Parsed::Turn : Parsed::Invalid;
    }
    if((b[0]&0xC0)!=STREAM_RECORD || (b[0]&0x3F)>=STREAM_SLOTS) return Parsed::Invalid;
    if(have<4) return Parsed::More;
    if(record) record->value.fill(0);
    size_t p=4; unsigned mask=word(b+2);
    int first=0,count=STREAM_FAST_SLOTS; bool more=(mask&0x8000)!=0;
    for(;;) {
        for(int i=0;i<count;++i) if(mask>>i&1) {
            if(p>=have) return Parsed::More;
            uint16_t change;
            if(b[p]==STREAM_ESCAPE) { if(p+3>have) return Parsed::More; change=word(b+p+1); p+=3; }
            else change=uint16_t(int16_t(int8_t(b[p++])));
            if(record) record->value[first+i]=change;
        }
        if(!more) break;
        if(p>=have) return Parsed::More;
        mask=b[p++]; first=STREAM_FAST_SLOTS+STREAM_GROUP_SLOTS*(b[0]%STREAM_GROUPS); count=STREAM_GROUP_SLOTS; more=false;
        if(mask>>count) return Parsed::Invalid;
    }
    length=p+3;
    if(have<length) return Parsed::More;
    return Crc8(b,p+2)==b[p+2] ? Parsed::Record : Parsed::Invalid;
}
void StreamDecoder::loss() {
    ++losses;
    // From here every changing slot is off by an unknown constant. Records
    // still waiting for an earlier correction cannot get it any more.
    held_.clear(); resync_=true;
    std::fill(unknown_.begin(),unknown_.begin()+STREAM_DELTA_SLOTS,true);
    unknown_[SLOT_CLOCK]=true;
}
void StreamDecoder::accept(size_t at,size_t length,int64_t qpc,std::vector<StreamRecord>& out) {
    StreamRecord r; size_t ignored; parse(at,ignored,&r);
    const unsigned char* b=buffer_.data()+at;
    const int slot=b[0]&0x3F; const uint16_t absolute=word(b+length-3);
    if(slot!=next_ && !resync_) loss();
    resync_=false; next_=(slot+1)%STREAM_SLOTS;
    ms_+=(b[1]-ms_)&0xFF;
    for(int i=0;i<STREAM_DELTA_SLOTS;++i) now_[i]=uint16_t(now_[i]+r.value[i]);
    r.value=now_; r.ecuMs=ms_; r.arrivalQpc=qpc; held_.push_back(r);
    if(slot==SLOT_CLOCK) {
        const int64_t error=int64_t(int16_t(absolute-uint16_t(ms_>>8)))*256;
        for(auto& h:held_) h.ecuMs+=error;
        ms_+=error; unknown_[slot]=false;
    } else if(unknown_[slot]) {
        const uint16_t error=uint16_t(absolute-now_[slot]);
        for(auto& h:held_) h.value[slot]=uint16_t(h.value[slot]+error);
        unknown_[slot]=false;
    } else if(slot<STREAM_DELTA_SLOTS && now_[slot]!=absolute) {
        // Damage that passed the check byte earlier. Trust nothing until
        // every slot has been confirmed again.
        loss(); resync_=false; held_.push_back(r); held_.back().value[slot]=absolute; unknown_[slot]=false;
    }
    now_[slot]=held_.back().value[slot]=absolute;
    if(std::find(unknown_.begin(),unknown_.end(),true)!=unknown_.end()) return;
    if(warm_) --warm_; else out.insert(out.end(),held_.begin(),held_.end());
    held_.clear();
}
void StreamDecoder::feed(const unsigned char* data,int length,int64_t qpc,std::vector<StreamRecord>& out) {
    buffer_.insert(buffer_.end(),data,data+length);
    if(!echo_.empty()) {
        // An adapter that shares the wire returns the request first.
        const size_t n=std::min(buffer_.size(),echo_.size());
        if(!std::equal(buffer_.begin(),buffer_.begin()+n,echo_.begin())) echo_.clear();
        else if(n<echo_.size()) return;
        else { buffer_.erase(buffer_.begin(),buffer_.begin()+n); echo_.clear(); }
    }
    size_t at=0;
    while(at<buffer_.size() && !turnOver_) {
        if(!heard_ && buffer_[at]==0x55) {
            // A normal reply instead of records: the session is gone.
            static const unsigned char no[]={0x55,1,1,2};
            const size_t n=std::min(buffer_.size()-at,sizeof(no));
            if(!memcmp(buffer_.data()+at,no,n)) { if(n==sizeof(no)) { refused_=turnOver_=true; at+=n; } break; }
        }
        size_t size=0,following=0;
        Parsed kind=parse(at,size,nullptr);
        if(hunting_ && kind==Parsed::Record) {
            // One matching check byte is weak evidence inside damaged data:
            // what follows must be valid as well.
            const Parsed after=parse(at+size,following,nullptr);
            if(after==Parsed::More) break;
            if(after==Parsed::Invalid) kind=Parsed::Invalid;
        }
        if(kind==Parsed::More) break;
        if(kind==Parsed::Invalid) { if(!hunting_) { loss(); hunting_=true; } ++at; continue; }
        hunting_=false; heard_=true;
        if(kind==Parsed::Turn) { skipped+=buffer_[at+1]; turnOver_=true; }
        else accept(at,size,qpc,out);
        at+=size;
    }
    buffer_.erase(buffer_.begin(),buffer_.begin()+at);
}
void StreamDecoder::silence() {
    if(!buffer_.empty() && !hunting_) loss();
    buffer_.clear(); hunting_=false;
}
static void Cell(const unsigned char* axis,int x,unsigned char* out) {
    // As axis_fraction() in the firmware; the frame caps the fraction at 255.
    int index=14,fraction=256;
    if(x<=word(axis)) index=fraction=0;
    else for(int i=0;i<15;++i) {
        const int a=word(axis+2*i),b=word(axis+2*i+2);
        if(x<b) { index=i; fraction=(x-a)*256/(b-a); break; }
    }
    out[0]=static_cast<unsigned char>(index); out[1]=static_cast<unsigned char>(std::min(fraction,255));
}
void StreamDecoder::rebuild(const StreamRecord& r,unsigned char b[76]) const {
    const auto& v=r.value;
    auto put=[b](int at,unsigned x) { b[at]=static_cast<unsigned char>(x>>8); b[at+1]=static_cast<unsigned char>(x); };
    auto byte=[](unsigned long long x) { return static_cast<unsigned char>(x>255 ? 255 : x); };
    memset(b,0,76); b[0]=6;
    // Sent as they are.
    static const unsigned char words[][2]={ {1,SLOT_RPM},{3,SLOT_MAP},{5,SLOT_TPS},{7,SLOT_TEMPERATURES},{13,SLOT_TRIM},{15,SLOT_VE},
        {17,SLOT_PULSE},{19,SLOT_ADVANCE},{31,SLOT_STATE_FLAGS},{34,SLOT_INHIBITS},{38,SLOT_LOSSES},
        {40,SLOT_KNOCK_MV},{42,SLOT_KNOCK},{45,SLOT_IAC_STATE},{47,SLOT_IAC_HISTORY},{49,SLOT_IAC_COUNT},{52,SLOT_IDLE_INTEGRAL},
        {54,SLOT_IDLE_SPARK},{56,SLOT_LOSS_DETAIL},{58,SLOT_FIRST_INHIBIT},{60,SLOT_RESYNCS},{62,SLOT_OVERRUNS},{64,SLOT_TRIP},
        {66,SLOT_COIL_TIMEOUTS},{68,SLOT_CLAMPS},{70,SLOT_LATE_EVENTS} };
    for(const auto& w:words) put(w[0],v[w[1]]);
    b[9]=byte(v[SLOT_BATTERY_SPEED]>>8); b[26]=byte(v[SLOT_BATTERY_SPEED]&0xFF);
    b[12]=byte(v[SLOT_TARGETS]&0xFF); b[21]=byte(v[SLOT_TARGETS]>>8);
    b[22]=byte(v[SLOT_AFTERSTART]); b[23]=byte(v[SLOT_ACCEL]);
    b[24]=byte(v[SLOT_IAC_POSITION]); b[44]=byte(v[SLOT_IAC_TARGET]);
    b[25]=byte((v[SLOT_IDLE_TARGET]&0x1FFF)/10); b[51]=byte(v[SLOT_IDLE_TARGET]>>13);
    // Not sent: worked out from the values above and the start message.
    const unsigned mv=v[SLOT_OXYGEN_MV]&0x7FFF; const bool valid=(v[SLOT_OXYGEN_MV]&STREAM_OXYGEN_VALID)!=0;
    put(36,generation()); put(72,mv);
    const unsigned char* oxygen=&start_[START_OXYGEN];
    const int raw=int((mv*1023UL+4999)/5000);
    b[11]=byte(mv/5);
    b[33]=static_cast<unsigned char>((v[SLOT_GEAR]>>8)<<4);
    if(valid && oxygen[0]) b[10]=byte(oxygen[1]+raw*(int(oxygen[2])-oxygen[1])/1023);
    if(valid && !oxygen[0]) b[33]|=mv<start_[START_NARROWBAND]*5u ? 1 : mv>start_[START_NARROWBAND+1]*5u ? 4 : 2;
    Cell(&start_[START_RPM_AXIS],v[SLOT_RPM],b+27);
    Cell(&start_[START_LOAD_AXIS],start_[START_LOAD_FLAGS]&1 ? v[SLOT_TPS]/10 : v[SLOT_MAP],b+29);
    const unsigned long long enrichment=1ull*b[21]*v[SLOT_AFTERSTART]*v[SLOT_ACCEL];
    b[74]=(b[31]&4) && enrichment ? byte(b[12]*1000000ull/enrichment) : b[12];
    b[75]=(v[SLOT_GEAR]&STREAM_KNOCK_FALLBACK) ? 1 : 0;
}
int64_t StreamClock::toQpc(const StreamRecord& r,int64_t frequency) {
    const int64_t ecu=r.ecuMs*frequency/1000, offset=r.arrivalQpc-ecu;
    if(!valid_ || r.ecuMs<lastMs_) offset_=offset;
    else offset_=std::min(offset,offset_+(r.ecuMs-lastMs_)*frequency/10000000);
    const int64_t at=valid_ ? std::max(ecu+offset_,lastQpc_) : ecu+offset_;
    valid_=true; lastMs_=r.ecuMs; lastQpc_=at;
    return at;
}
