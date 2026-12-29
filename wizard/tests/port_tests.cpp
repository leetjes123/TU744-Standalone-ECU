#include "calibration.h"
#include "calibration_safety.h"
#include "protocol.h"
#include "protocol_codec.h"
#include "tune_transfer.h"
#include "firmware_flash.h"
#include "autotune.h"
#include "diagnostics.h"
#include "monitor_channels.h"
#include <cmath>
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>
#define CHECK(x) do { if(!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); std::exit(1); } } while(0)
using Reset=void(*)();
using Bridge=unsigned short(*)(const unsigned char*,unsigned short,unsigned char*);
using SetLoss=void(*)(uint32_t);
static Reset reset;
static Bridge bridge;
static SetLoss loss;
static Reset iacDetail;
static int actual(const unsigned char* data,int n,unsigned char* out,int cap,int) {
    unsigned char packet[256],reply[256];
    const int size=BuildRequestPacket(data,n,packet,256); CHECK(size>0);
    const int length=bridge(packet,(unsigned short)size,reply);
    return ParseResponsePacket(reply,length,out,cap);
}
static void finish(TuneTransfer& job,EcuProtocol& ecu) {
    for(int i=0;i<500 && job.busy();++i) job.step(ecu);
    CHECK(!job.busy());
}
static bool firmwareAccepts(EcuProtocol& ecu,const CalBuffer& c) {
    reset(); CHECK(ecu.command(0x21));
    for(int i=0;i<CAL_SIZE;i+=32) CHECK(ecu.writeChunk(i,32,c.data+i));
    bool result=ecu.command(0x22); ecu.command(0x23); return result;
}
void DiagnosticTests();
void AutotuneTests();
void StreamTests(HMODULE firmware);
int main() {
    DiagnosticTests();
    HMODULE lib=LoadLibraryA(TEST_DLL_PATH); CHECK(lib);
    reset=(Reset)GetProcAddress(lib,"bridge_reset"); bridge=(Bridge)GetProcAddress(lib,"bridge_exchange");
    loss=(SetLoss)GetProcAddress(lib,"bridge_sync_losses"); CHECK(reset&&bridge&&loss);
    iacDetail=(Reset)GetProcAddress(lib,"bridge_iac_detail"); CHECK(iacDetail);
    StreamTests(lib);
    EcuProtocol ecu; ecu.exchange=actual; reset();
    // Actual firmware rejects unavailable history instead of reporting zero faults.
    Diagnostics unavailable; unavailable.start(false,0); unavailable.step(ecu,0);
    CHECK(unavailable.phase==Diagnostics::Phase::Failed && !unavailable.snapshot.valid);
    CHECK(!ecu.command(0x30));
    TuneTransfer read; CHECK(read.read(ecu)); finish(read,ecu); CHECK(read.phase==TuneTransfer::Phase::Complete);
    CalBuffer original; memcpy(original.data,read.image.data(),CAL_SIZE); original.loaded=true; original.markClean();
    CHECK(ValidateCalibration(original).empty()); CHECK(HasSchemaMarker(original.data));
    CHECK(original.loadFromFile(TEST_TUNE_PATH));
    // Feature enable switches share this byte and must remain editable when STFT is off.
    CalBuffer closedLoop=original;
    closedLoop.data[0x5D4]&=~0x20;
    CHECK(!DisabledReason(0x5D4,closedLoop.data));
    CHECK(DisabledReason(0x730,closedLoop.data));
    for(int i=0;i<NUM_FLAGS;++i) if(ALL_FLAGS[i].offset==0x5D4 && ALL_FLAGS[i].mask==0x20) {
        closedLoop.writeFlag(ALL_FLAGS[i],true);
        CHECK(closedLoop.readFlag(ALL_FLAGS[i]) && !DisabledReason(0x730,closedLoop.data));
        closedLoop.writeFlag(ALL_FLAGS[i],false);
        CHECK(!closedLoop.readFlag(ALL_FLAGS[i]) && !DisabledReason(0x5D4,closedLoop.data));
    }
    // Generated registry ranges and overlapping editable definitions.
    unsigned char used[CAL_SIZE]={};
    auto occupy=[&](int at,int size,int mask) {
        CHECK(at>=0 && size>0 && at+size<=CAL_SIZE);
        for(int i=at;i<at+size;++i) { if(used[i]&mask) fprintf(stderr,"Overlap at %03X used %02X mask %02X\n",i,used[i],mask); CHECK(!(used[i]&mask)); used[i]|=(unsigned char)mask; }
    };
    for(int i=0;i<NUM_TABLES;++i) {
        const auto& t=ALL_TABLES[i]; occupy(t.offset,t.rows*t.cols*original.cellSize(t.cellType),255);
        CHECK(t.description && *t.description);
        for(auto a:{t.xAxis,t.yAxis}) if(a) {
            const auto& v=ResolveAxis(*a,original.data);
            if(v.offset>=0) CHECK(v.offset+v.count*original.cellSize(v.type)<=CAL_SIZE);
            else CHECK(v.fixed);
        }
    }
    for(int i=0;i<NUM_SCALARS;++i) occupy(ALL_SCALARS[i].offset,original.cellSize(ALL_SCALARS[i].type),255);
    for(int i=0;i<NUM_FLAGS;++i) occupy(ALL_FLAGS[i].offset,1,ALL_FLAGS[i].mask);
    for(int i=0;i<NUM_DROPDOWNS;++i) occupy(ALL_DROPDOWNS[i].offset,1,ALL_DROPDOWNS[i].mask);
    CalBuffer c=original;
    CHECK(&ResolveAxis(AXIS_LOAD,c.data)==&AXIS_KPA); c.data[0x5D4]|=1;
    CHECK(&ResolveAxis(AXIS_LOAD,c.data)==&AXIS_TPS);
    CHECK(c.readAxisValue(AXIS_MAP_ADC,15)==1023); CHECK(c.readAxisValue(AXIS_VOLTAGE,0)==4);
    c.writeAxisValue(AXIS_LOAD,1,3); CHECK(c.readU16BE(0x442)==3); CHECK(c.readU16BE(0x422)==40);
    // Compare generated all-issues validator with the actual C parser.
    const int targeted[]={0x100,0x200,0x300,0x400,0x460,0x490,0x5D4,0x5D8,0x5D9,0x5DB,0x600,0x605,0x630,0x730,0x740,0x750,0x758,0x7B0,0x7B4,0x8CF,0x900,0x910,0x918,0x926,0x93A,0x93E,0x93F,0x940,0x960,0x980};
    int checks=0;
    for(int at:targeted) for(unsigned char value:{(unsigned char)0,(unsigned char)127,(unsigned char)255}) {
        c=original; c.data[at]=value;
        CHECK(ValidateCalibration(c).empty()==firmwareAccepts(ecu,c)); ++checks;
    }
    uint32_t rng=0x71234;
    for(int i=0;i<256;++i) {
        rng=rng*1664525+1013904223; c=original; int at=(rng>>8)%CAL_SIZE;
        c.data[at]^=(unsigned char)rng;
        CHECK(ValidateCalibration(c).empty()==firmwareAccepts(ecu,c)); ++checks;
    }
    // The block after the stock ROM (0xAB8..0xB2F): valid with every switch on,
    // then one changed byte at a time.
    CalBuffer stockLike=original; {
        unsigned char* d=stockLike.data; auto be=[&](int at,int v) { d[at]=(unsigned char)(v>>8); d[at+1]=(unsigned char)v; };
        d[0xAB8]=7; d[0xAB9]=25; d[0xABA]=81; d[0xABB]=120; d[0xABC]=5; d[0xABD]=30; be(0xABE,8000); d[0xAC0]=250;
        for(int i=0;i<8;++i) { be(0xAC4+2*i,-200+200*i); be(0xAE0+2*i,500+500*i); d[0xAD4+i]=60; d[0xAF0+i]=20; d[0xAF8+i]=40; d[0xB00+i]=20; }
        for(int i=0;i<16;++i) { d[0xB10+i]=100; d[0xB20+i]=50; }
    }
    CHECK(ValidateCalibration(stockLike).empty() && firmwareAccepts(ecu,stockLike));
    for(int at=0xAB0;at<0xB38;++at) for(int value:{0,1,24,128,255}) {
        c=stockLike; c.data[at]=(unsigned char)value;
        CHECK(ValidateCalibration(c).empty()==firmwareAccepts(ecu,c)); ++checks;
    }
    // Its switch byte is never locked; the other settings follow their feature.
    c=original; CHECK(!DisabledReason(0xAB8,c.data) && DisabledReason(0xAC1,c.data)); CHECK(!DisabledReason(0xAC1,stockLike.data));
    CHECK(DisabledReason(0x8C2,stockLike.data));
    // The wideband check depends on the trim limits and the AFR range as well.
    CalBuffer wide=stockLike; {
        unsigned char* d=wide.data; d[0x5D4]|=32; d[0x600]=1; d[0x916]|=1; d[0x601]=100; d[0x602]=200;
        d[0x731]=160; d[0x732]=96; d[0xADC]=12; d[0xADD]=3; d[0xADE]=180; d[0xADF]=20;
    }
    CHECK(ValidateCalibration(wide).empty() && firmwareAccepts(ecu,wide));
    for(int at:{0x600,0x601,0x602,0x731,0x732,0xADC,0xADD,0xADE,0xADF}) for(int value=0;value<256;++value) {
        c=wide; c.data[at]=(unsigned char)value;
        CHECK(ValidateCalibration(c).empty()==firmwareAccepts(ecu,c)); ++checks;
    }
    for(int at=0xADC;at<0xAE0;++at) { CHECK(DisabledReason(at,stockLike.data)); CHECK(!DisabledReason(at,wide.data)); }
    c=original; c.data[0x100]=255; c.data[0x200]=0; CHECK(ValidateCalibration(c).size()>=2);
    // Strict compact decoding, signed units, no identity field or legacy alias.
    reset(); MonitorData m;
    for(uint32_t v:{0u,1u,255u,256u,0x1234u,65535u,65536u,0xffffffffu}) {
        loss(v); CHECK(ecu.readMonitor(m)); CHECK(m.lossOfSyncCount==std::min(v,65535u));
    }
    unsigned char frame[40]={}; frame[0]=2; frame[7]=190; frame[8]=0; frame[19]=0xff; frame[20]=0x9c;
    frame[5]=3; frame[6]=0xe7; frame[15]=3; frame[16]=0xe8; frame[38]=0x12; frame[39]=0x34;
    CHECK(DecodeMonitor(frame,40,m)); CHECK(m.clt==150 && m.iat==-40 && m.ve==1000);
    CHECK(!m.knockAvailable);
    CHECK(std::abs(m.advance+10)<.001 && std::abs(m.tps-99.9f)<.001 && m.lossOfSyncCount==0x1234);
    CHECK(!DecodeMonitor(frame,39,m) && !m.valid); frame[0]=1; CHECK(!DecodeMonitor(frame,40,m)); frame[0]=3; CHECK(!DecodeMonitor(frame,40,m));
    frame[0]=2; frame[27]=15; CHECK(!DecodeMonitor(frame,40,m));
    unsigned char knockFrame[44]={}; knockFrame[0]=3;
    knockFrame[40]=0x08; knockFrame[41]=0xed; knockFrame[42]=0xc7; knockFrame[43]=4;
    CHECK(DecodeMonitor(knockFrame,44,m) && m.knockAvailable);
    CHECK(m.knockMv==2285 && m.knockFlags==0xc7 && std::abs(m.knockRetard-3)<.001);
    CHECK(!DecodeMonitor(knockFrame,43,m));
    CHECK(!m.detailAvailable);
    // Firmware 0.0.3 version 4 frame: idle-actuator and sync-loss detail.
    reset(); iacDetail(); CHECK(ecu.readMonitor(m) && m.detailAvailable && m.knockAvailable && !ecu.liveV4Unsupported);
    CHECK(m.iacTarget==255 && m.iacState==2 && m.iacFault==0 && m.iacLastFault==7 && m.iacRetries==2);
    CHECK(m.iacFaultCount==255 && m.iacResponse==0xC0 && m.idleMode==3);
    CHECK(std::abs(m.idleIntegral+12.3f)<.001 && std::abs(m.idleSpark+3.5f)<.001);
    CHECK(m.syncLossReason==4 && m.syncLossTooth==11 && m.firstInhibit==1);
    CHECK(m.captureResyncs==0x1234 && m.captureOverruns==3);
    CHECK(!strcmp(SyncLossReasonName(m.syncLossReason),"Noise edge") && !strcmp(IacFaultName(7),"Hold timing"));
    unsigned char v4Frame[64]={}; v4Frame[0]=4; CHECK(DecodeMonitor(v4Frame,64,m) && m.detailAvailable);
    CHECK(!DecodeMonitor(v4Frame,44,m)); v4Frame[0]=3; CHECK(!DecodeMonitor(v4Frame,64,m));
    // Firmware 0.0.2 rejects [13,4] with a status byte; the Wizard falls back to version 3 once.
    {
        int v4Requests=0,v3Requests=0;
        EcuProtocol old; old.exchange=[&](const unsigned char* data,int n,unsigned char* out,int cap,int timeout) {
            if(n==2 && data[0]==0x13) { ++v4Requests; out[0]=1; return 1; }
            if(n==1 && data[0]==0x13) ++v3Requests;
            return actual(data,n,out,cap,timeout);
        };
        CHECK(old.readMonitor(m) && m.valid && m.knockAvailable && !m.detailAvailable && old.liveV4Unsupported);
        CHECK(old.readMonitor(m) && v4Requests==3 && v3Requests==2); /* [13,6], [13,5], [13,4], once */
    }
    // Firmware 0.0.8 version 5 frame: output trip source and per-event output faults.
    reset(); CHECK(ecu.readMonitor(m) && m.outputDetailAvailable && m.detailAvailable && !ecu.liveV5Unsupported);
    {
        unsigned char v5Frame[72]={}; v5Frame[0]=5; v5Frame[64]=3; v5Frame[65]=2;
        v5Frame[66]=0x01; v5Frame[67]=0x02; v5Frame[69]=7; v5Frame[71]=9;
        CHECK(DecodeMonitor(v5Frame,72,m) && m.outputDetailAvailable && m.detailAvailable);
        CHECK(m.tripSource==3 && m.latchClears==2 && m.coilTimeouts==0x102 && m.injectorClamps==7 && m.lateEvents==9);
        CHECK(!DecodeMonitor(v5Frame,64,m)); v5Frame[0]=4; CHECK(!DecodeMonitor(v5Frame,72,m));
        CHECK(InhibitLatches(8,false) && !InhibitLatches(5,false) && InhibitLatches(5,true) && !InhibitLatches(0,false));
        CHECK(!strcmp(InhibitName(8),"Output driver") && strstr(InhibitDetail(5),"0.0.8"));
    }
    // Firmware 0.0.7 rejects [13,5]; the Wizard keeps version 4 detail.
    {
        int v5Requests=0;
        EcuProtocol old; old.exchange=[&](const unsigned char* data,int n,unsigned char* out,int cap,int timeout) {
            if(n==2 && data[0]==0x13 && data[1]>=5) { if(data[1]==5) ++v5Requests; out[0]=1; return 1; }
            return actual(data,n,out,cap,timeout);
        };
        CHECK(old.readMonitor(m) && m.detailAvailable && !m.outputDetailAvailable && old.liveV5Unsupported);
        CHECK(old.readMonitor(m) && v5Requests==1 && !old.liveV4Unsupported);
    }
    // Firmware 0.0.8 version 6 frame: full-range oxygen input, adjusted target, knock fallback.
    reset(); CHECK(ecu.readMonitor(m) && m.v6Available && m.outputDetailAvailable && !ecu.liveV6Unsupported);
    {
        unsigned char v6Frame[76]={}; v6Frame[0]=6; v6Frame[11]=255; v6Frame[12]=147;
        v6Frame[72]=0x0d; v6Frame[73]=0xde; v6Frame[74]=100; v6Frame[75]=1;
        CHECK(DecodeMonitor(v6Frame,76,m) && m.v6Available && m.outputDetailAvailable);
        CHECK(m.oxygenMv==3550 && std::abs(m.adjustedTargetAfr-10.0f)<.001 && m.knockFallback);
        CHECK(MonitorSignalValue(SIG_TARGET_AFR_ADJUSTED,m)==m.adjustedTargetAfr);
        CHECK(!DecodeMonitor(v6Frame,72,m)); v6Frame[0]=5; CHECK(!DecodeMonitor(v6Frame,76,m));
        unsigned char v5Frame[72]={}; v5Frame[0]=5; v5Frame[11]=255;
        CHECK(DecodeMonitor(v5Frame,72,m) && !m.v6Available && m.oxygenMv==1275);
        CHECK(std::isnan(MonitorSignalValue(SIG_KNOCK_FALLBACK,m)));
    }
    // Firmware 0.0.8 rejects [13,6]; the Wizard keeps version 5 detail, asking once.
    {
        int v6Requests=0;
        EcuProtocol old; old.exchange=[&](const unsigned char* data,int n,unsigned char* out,int cap,int timeout) {
            if(n==2 && data[0]==0x13 && data[1]==6) { ++v6Requests; out[0]=1; return 1; }
            return actual(data,n,out,cap,timeout);
        };
        CHECK(old.readMonitor(m) && m.outputDetailAvailable && !m.v6Available && old.liveV6Unsupported);
        CHECK(old.readMonitor(m) && v6Requests==1 && !old.liveV5Unsupported);
    }
    // Timing health (command 2F 03, falling back to 2F 02) from the firmware, and the lost-edge finder.
    {
        TimingHealth health; CHECK(ecu.timingHealth(health,true) && health.captureReason==0);
        CHECK(health.hasRepairs && health.repairs[0]==0 && health.repairs[1]==0);
        int v3Requests=0;
        EcuProtocol older; older.exchange=[&](const unsigned char* data,int n,unsigned char* out,int cap,int timeout) {
            if(n==2 && data[0]==0x2F && data[1]==3) { ++v3Requests; out[0]=1; return 1; }   // rejected
            return actual(data,n,out,cap,timeout);
        };
        TimingHealth v2; CHECK(older.timingHealth(v2,false) && v3Requests==1 && !v2.hasRepairs);
        CHECK(!strcmp(CaptureFailureName(5),"Counted edge without a capture, repaired (sync kept)"));
        TimingHealth h; h.captureReason=2; h.count=30;
        for(int i=0,t=0;i<30;++i,++t) { if(i==12) ++t; h.words[i]=uint16_t(1000*t); }
        uint16_t normal=0; auto lost=LostCaptureEdges(h,&normal);
        CHECK(normal==1000 && lost.size()==1 && lost[0]==12);
        h.words[29]=uint16_t(h.words[28]+3000); lost=LostCaptureEdges(h);   // the gap is not a lost edge
        CHECK(lost.size()==1);
    }
    // Knock detail (command 34) and bench job status (35 03) from the firmware, and the decoder.
    {
        KnockDetail k; CHECK(ecu.knockDetail(k,false) && !k.job && k.fault==0);
        CHECK(ecu.knockDetail(k,true) && k.job && k.jobState==0);
        unsigned char d[86]={}; d[0]=1; d[1]=0x01; d[2]=0x2C; d[3]=16; d[5]=0x03; d[6]=0xFF;
        d[29]=40; d[36]=7; d[43]=0; d[44]=3; d[64]=1; d[65]=3; d[66]=13; d[67]=7; d[72]=0x01; d[73]=0x02; d[84]=0x7F;
        CHECK(!DecodeKnockDetail(d,63,k) && DecodeKnockDetail(d,64,k) && !k.job && k.fault==7 && k.mv==300 && k.raw==1023);
        CHECK(k.reference==40 && k.adcTimeouts==3 && (k.flags&16));
        CHECK(DecodeKnockDetail(d,86,k) && k.job && k.jobState==3 && k.jobCompleted==13 && k.jobFault==7);
        CHECK(k.gainRaw[0]==0x102 && k.gainRaw[6]==0x7F00);
        d[64]=2; CHECK(!DecodeKnockDetail(d,86,k)); d[0]=2; CHECK(!DecodeKnockDetail(d,64,k));
        CHECK(!strcmp(KnockFaultName(7),"Signal at rail") && strstr(KnockFaultDetail(7),"open or shorted"));
        CHECK(!strcmp(KnockFaultName(0),"None") && !strcmp(KnockJobStateName(3),"Finished with a fault"));
        int jobRequests=0;
        EcuProtocol bench; bench.exchange=[&](const unsigned char* data,int n,unsigned char* r,int,int) {
            if(n==2 && data[0]==0x35 && data[1]<3) { ++jobRequests; r[0]=data[1]==1?1:0; return 1; }   // 1 = refused
            return -1;
        };
        CHECK(bench.knockJob(2) && bench.knockJob(0) && !bench.knockJob(1) && jobRequests==3);
    }
    unsigned char out[128],cmd[]={0x13},packet[10]; CHECK(BuildRequestPacket(cmd,1,packet,10)==4);
    CHECK(packet[0]==0xaa && packet[3]==0x14);
    unsigned char response[]={0x55,1,0x12,0x13}; CHECK(ParseResponsePacket(response,4,out,128)==1); response[3]^=1; CHECK(ParseResponsePacket(response,4,out,128)==-1);
    // Live writes cannot cross a map boundary or exceed 16 bytes.
    auto runs=SplitLiveWrites({{0xf8,0x122},{0x2ff,0x301}}); int total=0;
    for(auto r:runs) { CHECK(r.end-r.start<=16); CHECK(r.start/256==(r.end-1)/256); total+=r.end-r.start; }
    CHECK(total==44); CHECK(SplitLiveWrites({{0x3ff,0x401}}).empty());
    uint16_t liveGeneration=0,liveEdits=0;
    CHECK(!ecu.liveWrite(255,2,original.data,liveGeneration,liveEdits));
    // End-to-end write flows against the C firmware, plus ACK loss and rejection.
    reset(); c=original; c.data[0xfe]++; c.data[0xff]++; c.data[0x100]++;
    int liveReadBytes=0;
    ecu.exchange=[&](const unsigned char* p,int n,unsigned char* o,int cap,int timeout) {
        if(p[0]==4) liveReadBytes+=p[3]; return actual(p,n,o,cap,timeout);
    };
    TuneTransfer write; CHECK(write.write(ecu,c,original.data,true)); finish(write,ecu); CHECK(write.phase==TuneTransfer::Phase::Complete);
    CHECK(liveReadBytes==3); ecu.exchange=actual;
    Capabilities caps; CHECK(ecu.capabilities(caps) && caps.generation==1);
    reset(); c=original; c.data[0x5E5]++;
    CHECK(write.write(ecu,c,original.data,true)); finish(write,ecu); CHECK(write.phase==TuneTransfer::Phase::Complete);
    CHECK(ecu.capabilities(caps) && caps.generation==2);
    reset(); c=original; c.data[0x100]=255; CHECK(!write.write(ecu,c,original.data,true));
    CHECK(!write.write(ecu,original,original.data,false));
    reset(); c=original; c.data[0x5E5]++;
    ecu.exchange=[](const unsigned char* p,int n,unsigned char* o,int cap,int timeout) {
        int result=actual(p,n,o,cap,timeout); return p[0]==0x22?-1:result;
    };
    CHECK(write.write(ecu,c,original.data,true)); finish(write,ecu); CHECK(write.phase==TuneTransfer::Phase::Failed);
    ecu.exchange=actual; CHECK(ecu.capabilities(caps) && caps.generation==2);
    reset(); ecu.exchange=[](const unsigned char* p,int n,unsigned char* o,int cap,int timeout) {
        if(p[0]==5) { o[0]=1; return 1; } return actual(p,n,o,cap,timeout);
    };
    CHECK(write.write(ecu,c,original.data,true)); finish(write,ecu); CHECK(write.phase==TuneTransfer::Phase::Failed);
    ecu.exchange=actual; CHECK(ecu.command(0x21)); CHECK(ecu.command(0x23));
    // Unknown calibration can be compared for a full restore without loading it
    // into the editor as a valid tune; a normal Read still rejects its marker.
    reset(); ecu.exchange=[](const unsigned char* p,int n,unsigned char* o,int cap,int timeout) {
        if(p[0]==4) { memset(o,0xff,p[3]); return int(p[3]); } return actual(p,n,o,cap,timeout);
    };
    TuneTransfer empty;
    CHECK(empty.read(ecu)); finish(empty,ecu); CHECK(empty.phase==TuneTransfer::Phase::Failed);
    CHECK(empty.read(ecu,true)); finish(empty,ecu); CHECK(empty.phase==TuneTransfer::Phase::Complete);
    ecu.exchange=actual; CHECK(write.write(ecu,original,empty.image.data(),true)); finish(write,ecu);
    CHECK(write.phase==TuneTransfer::Phase::Complete);
    // A fresh running report blocks structural writes before a transaction.
    reset(); c=original; c.data[0x5D4]^=1;
    ecu.exchange=[](const unsigned char* p,int n,unsigned char* o,int cap,int timeout) {
        int result=actual(p,n,o,cap,timeout); if(p[0]==0x13 && result>=40) { o[1]=3; o[2]=0xe8; o[31]=5; } return result;
    };
    CHECK(!write.write(ecu,c,original.data,true)); ecu.exchange=actual;
    MonitorData duty; duty.rpm=6000; duty.pulseUs=5000; CHECK(duty.plannedDutyPercent()==50);
    // Save polls result byte 8 and does not confuse acceptance with completion.
    int saved=0;
    ecu.exchange=[&](const unsigned char* p,int n,unsigned char* o,int cap,int timeout) {
        if(p[0]==0x24) { saved=1; o[0]=0; return 1; }
        if(p[0]==0x25) { memset(o,0,34); o[8]=saved++==1?0:1; o[9]=1; return 34; }
        return actual(p,n,o,cap,timeout);
    };
    TuneTransfer save; CHECK(save.save(ecu)); CHECK(save.busy()); save.step(ecu); CHECK(save.busy()); save.step(ecu); CHECK(save.phase==TuneTransfer::Phase::Complete);
    AutotuneTests();
    // File marker rejection preserves the existing local buffer.
    FILE* f=fopen("invalid-tune.bin","wb"); CHECK(f); unsigned char bad[CAL_SIZE]={}; fwrite(bad,1,CAL_SIZE,f); fclose(f);
    c=original; CHECK(!c.loadFromFile("invalid-tune.bin")); CHECK(!memcmp(c.data,original.data,CAL_SIZE)); remove("invalid-tune.bin");
    CHECK(c.saveToFile("roundtrip.bin")); CalBuffer loaded; CHECK(loaded.loadFromFile("roundtrip.bin")); CHECK(!memcmp(c.data,loaded.data,CAL_SIZE)); remove("roundtrip.bin");
    // A minimal accepted full image must still erase both tune slots.
    std::vector<unsigned char> image(0x80000,255); std::fill(image.begin(),image.begin()+2048,0); image[0]=0xfa;
    f=fopen("flash-test.bin","wb"); CHECK(f); fwrite(image.data(),1,image.size(),f); fclose(f);
    FirmwareImageInfo info; std::string error; CHECK(LoadAndValidateFirmwareImage("flash-test.bin",image,info,error)); CHECK(info.sectorsToErase==10); remove("flash-test.bin");
    printf("PASS: schema, %d differential validator cases, compact frames, transfers, recovery, save, autotune, files and flash scope\n",checks);
    FreeLibrary(lib); return 0;
}
