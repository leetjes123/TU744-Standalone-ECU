// The live stream, end to end: the wizard's session and decoder against the
// real firmware code in the test library, over a simulated wire in real time.
#include "protocol.h"
#include "protocol_codec.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <random>
#include <vector>
#define CHECK(x) do { if(!(x)) { fprintf(stderr,"FAIL stream line %d: %s\n",__LINE__,#x); std::exit(1); } } while(0)
namespace {
struct Firmware {
    void (*reset)(); void (*seed)(unsigned); void (*pass)(unsigned short,unsigned char,unsigned char*);
    void (*write)(const unsigned char*,unsigned short); void (*service)(); unsigned short (*read)(unsigned char*);
    unsigned char (*rate)(); unsigned (*clock)();
} fw;
int BaudOf(unsigned char reload) { return reload==RATE_BASE ? 19200 : 625000/(reload+1); }
// One ECU on one wire. Time runs in the ECU as it runs here.
struct Line {
    std::mt19937 random{7};
    std::deque<unsigned char> toPc;
    std::vector<std::array<unsigned char,76>> frames;
    std::vector<int64_t> frameQpc;
    int64_t startQpc=0, frequency=0; unsigned base=0;
    int pcBaud=19200, unusable=0, damage=0; unsigned char wild=5;
    bool echo=false, unplugged=false; int highest=0;
    Line() { LARGE_INTEGER f,n; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&n); frequency=f.QuadPart; startQpc=n.QuadPart; base=fw.clock(); }
    bool readable() const { const int b=BaudOf(fw.rate()); return b==pcBaud && b!=unusable; }
    unsigned char noise(unsigned char b) { return int(random()%10000)<damage ? static_cast<unsigned char>(b^(1u<<random()%8)) : b; }
    void run() {
        LARGE_INTEGER n; QueryPerformanceCounter(&n);
        const unsigned now=base+unsigned((n.QuadPart-startQpc)*1000/frequency);
        while(int(now-fw.clock())>=10) {
            std::array<unsigned char,76> f; fw.pass(10,wild,f.data()); frames.push_back(f); frameQpc.push_back(startQpc+int64_t(fw.clock()-base)*frequency/1000); // when it was due
            for(int i=0;i<3;++i) collect();
        }
        collect();
    }
    void collect() {
        unsigned char b[1024]; fw.service(); const int n=fw.read(b); highest=highest>BaudOf(fw.rate())?highest:BaudOf(fw.rate());
        for(int i=0;i<n;++i) toPc.push_back(readable() ? noise(b[i]) : static_cast<unsigned char>(random()));
    }
    void attach(EcuProtocol& ecu) {
        ecu.wire.write=[this](const unsigned char* p,int n) {
            if(unplugged) return true;
            run();
            for(int i=0;i<n;++i) { const unsigned char b=readable() ? noise(p[i]) : static_cast<unsigned char>(random()); fw.write(&b,1); }
            if(echo) toPc.insert(toPc.end(),p,p+n);
            return true;
        };
        ecu.wire.read=[this](unsigned char* p,int cap,int wait) {
            const DWORD begun=GetTickCount();
            for(;;) {
                if(!unplugged) run();
                int n=0; while(n<cap && !toPc.empty()) { p[n++]=toPc.front(); toPc.pop_front(); }
                if(n || GetTickCount()-begun>=DWORD(wait)) return n;
                Sleep(1);
            }
        };
        ecu.wire.setBaud=[this](int b) { pcBaud=b; toPc.clear(); return true; };
    }
};
struct Result { size_t made=0,received=0,matched=0; double worstTime=0; };
// Every sample must be exactly one that the firmware made, in order.
Result Compare(const Line& line,const std::vector<MonitorSample>& got) {
    Result r; r.made=line.frames.size(); r.received=got.size(); size_t at=0;
    for(const auto& s:got) {
        for(size_t i=at;i<line.frames.size();++i) {
            MonitorData want; CHECK(DecodeMonitor(line.frames[i].data(),76,want));
            const MonitorData& d=s.data;
            if(d.rpm!=want.rpm || d.kpa!=want.kpa || d.tps!=want.tps || d.pulseUs!=want.pulseUs || d.advance!=want.advance || d.knockMv!=want.knockMv || d.idleSpark!=want.idleSpark) continue;
            const double off=double(s.receivedQpc-line.frameQpc[i])/line.frequency;
            r.worstTime=std::max(r.worstTime,off<0?-off:off); ++r.matched; at=i+1; break;
        }
    }
    return r;
}
std::vector<MonitorSample> Run(EcuProtocol& ecu,int ms) {
    std::vector<MonitorSample> all,part; const DWORD begun=GetTickCount();
    while(GetTickCount()-begun<DWORD(ms)) { ecu.monitorCycle(); ecu.drainMonitorSamples(part); all.insert(all.end(),part.begin(),part.end()); }
    return all;
}
}
void StreamTests(HMODULE lib) {
#define GET(name,symbol) CHECK(((void*&)fw.name=(void*)GetProcAddress(lib,symbol))!=nullptr)
    GET(reset,"bridge_reset"); GET(seed,"bridge_seed"); GET(pass,"bridge_pass"); GET(write,"bridge_wire_write"); GET(service,"bridge_service");
    GET(read,"bridge_wire_read"); GET(rate,"bridge_wire_rate"); GET(clock,"bridge_clock");
#undef GET
    // 1. The decoder alone: every byte of the rebuilt frame, no wizard session.
    {
        fw.reset(); fw.seed(3); unsigned char b[1024],q[8]; std::vector<StreamRecord> out; std::vector<std::array<unsigned char,76>> frames; StreamDecoder d;
        const unsigned char start[]={0x37,1},turn[]={0x37,2,50};
        fw.write(q,(unsigned short)BuildRequestPacket(start,2,q,8)); fw.service(); int n=fw.read(b); CHECK(n==81 && d.begin(b+2,78));
        for(int t=0;t<20;++t) {
            const int len=BuildRequestPacket(turn,3,q,8); d.beginTurn(q,len); fw.write(q,(unsigned short)len);
            for(int i=0;i<60 && !d.turnOver();++i) { std::array<unsigned char,76> f; fw.pass(12,30,f.data()); frames.push_back(f);
                fw.service(); n=fw.read(b); d.feed(b,n,0,out); }
            CHECK(d.turnOver() && !d.refused());
        }
        CHECK(d.losses==0 && d.skipped==0 && out.size()>frames.size()-60 && out.size()>800);
        // Record k was made in pass k. Its slow values belong to the last pass
        // that sent their group; adjusted target AFR (74) mixes both kinds.
        static const std::vector<int> group[4]={ {7,8,25,34,35,38,39,51,56,57,64,65},{9,22,26,42,43,58,59,60,61,62,63},{23,75,66,67,68,69,70,71},{45,46,47,48,49,50} };
        size_t equal=0; const size_t first=3;
        for(size_t n=0;n<out.size();++n) {
            unsigned char f[76]; d.rebuild(out[n],f); const size_t k=n+first; CHECK(k<frames.size()); auto want=frames[k];
            for(size_t g=0;g<4;++g) for(int i:group[g]) want[i]=frames[k-(k+4-g)%4][i];
            want[33]=static_cast<unsigned char>((want[33]&15)|(frames[k-(k+4-2)%4][33]&240)); want[74]=f[74];
            equal+=!memcmp(f,want.data(),76);
        }
        if(equal!=out.size()) fprintf(stderr,"decoder: %zu of %zu frames equal\n",equal,out.size());
        CHECK(equal==out.size());
    }
    struct Case { const char* name; int unusable,damage,ms; bool echo; };
    for(const Case& c:{Case{"clean",0,0,2500,false},Case{"echo",0,0,2500,true},Case{"some damage",0,2,4000,true},Case{"heavy damage",0,20,4000,true},Case{"62500 unusable",62500,0,7000,false}}) {
        fw.reset(); fw.seed(11); EcuProtocol ecu; ecu.initThread(); Line line; line.unusable=c.unusable; line.damage=c.damage; line.echo=c.echo; line.attach(ecu);
        const auto got=Run(ecu,c.ms); const Result r=Compare(line,got);
        printf("stream %-15s %5zu passes, %5zu samples, %zu exact, %u losses, time off by at most %.0f ms, %d baud\n",c.name,r.made,r.received,r.matched,ecu.streamLost(),r.worstTime*1000,ecu.baud);
        CHECK(ecu.streamOpen && r.matched==r.received);
        if(!c.damage && !c.unusable) { CHECK(ecu.baud==62500 && ecu.streamLost()==0 && r.received*100>r.made*85 && r.worstTime<.03); }
        if(c.damage) CHECK(c.damage>5 ? r.received>10 : r.received*100>r.made*65);
        if(c.unusable) CHECK(ecu.baud==39062 && r.received>50);
        // Every other command keeps working between turns, and the end is clean.
        Capabilities caps; CHECK(c.damage || ecu.capabilities(caps));
        line.damage=0; ecu.endStream(); CHECK(ecu.baud==19200 && !ecu.streamOpen);
        line.run(); Sleep(30); line.run(); CHECK(fw.rate()==RATE_BASE); CHECK(ecu.getVersion());
        ecu.destroyThread();
    }
    // The cable is pulled and comes back: failures are counted, then it resumes.
    {
        fw.reset(); fw.seed(5); EcuProtocol ecu; ecu.initThread(); Line line; line.attach(ecu); CHECK(Run(ecu,600).size()>10);
        line.unplugged=true; for(int i=0;i<4;++i) ecu.monitorCycle(); CHECK(ecu.getMonitorFailCount()>0);
        line.unplugged=false; line.base=fw.clock(); LARGE_INTEGER n; QueryPerformanceCounter(&n); line.startQpc=n.QuadPart; line.frames.clear(); line.frameQpc.clear();
        CHECK(Run(ecu,4000).size()>50); CHECK(ecu.getMonitorFailCount()==0); ecu.destroyThread();
    }
    fw.reset();
}
