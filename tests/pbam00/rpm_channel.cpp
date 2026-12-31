#include "../../drivers/pbam00/iokit/Kernel/PbamSmdPacketChannel.h"
#include "../../drivers/pbam00/iokit/Kernel/PbamRpmChannel.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using C = PbamSmdPacketChannel;
using R = C::Result;
using D = C::Direction;
using F = C::Field;
using W = C::WireState;
static unsigned checks;
static void expect(bool b) { ++checks; assert(b); }

struct Fake : C::Io {
    uint32_t tx[11] = {}, rx[11] = {};
    uint8_t txRing[512] = {}, rxRing[512] = {};
    uint32_t size = 64;
    bool words = false, entered = false, busy = false, reconciled = true;
    unsigned calls = 0, failAt = 0, notifications = 0;
    bool closeOnCopy = false;
    std::vector<std::string> trace;
    bool step(const std::string &s) {
        assert(entered);
        trace.push_back(s);
        return ++calls != failAt;
    }
    bool tryEnter() override {
        if (busy || entered) return false;
        entered = true;
        trace.push_back("enter");
        return true;
    }
    void leave() override { assert(entered); entered = false; trace.push_back("leave"); }
    bool claimReconciled() override { return step("claim") && reconciled; }
    bool read(D d, F f, uint32_t &v) override {
        if (!step(std::string(d == D::Tx ? "rt" : "rr") + std::to_string(unsigned(f)))) return false;
        v = (d == D::Tx ? tx : rx)[unsigned(f)];
        return true;
    }
    bool write(D d, F f, uint32_t v) override {
        // Never overwrite remote-owned TX tail, RX head/state or signal flags.
        assert(d == D::Tx ? f != F::Tail : (f == F::Tail || f == F::HeadFlag || f == F::StateFlag));
        if (f >= F::Dsr && f <= F::BlockRead) assert(v <= 1);
        if (!step(std::string(d == D::Tx ? "wt" : "wr") + std::to_string(unsigned(f)))) return false;
        (d == D::Tx ? tx : rx)[unsigned(f)] = v;
        return true;
    }
    bool readRx(uint32_t offset, void *out, size_t n) override {
        assert(offset < size && n && n <= size - offset);
        if (words) assert(!((offset | n) & 3u));
        if (!step("read-fifo")) return false;
        memcpy(out, rxRing + offset, n);
        if (closeOnCopy) rx[unsigned(F::State)] = uint32_t(W::Reset);
        return true;
    }
    bool writeTx(uint32_t offset, const void *in, size_t n) override {
        assert(offset < size && n && n <= size - offset);
        if (words) assert(!((offset | n) & 3u));
        if (!step("write-fifo")) return false;
        memcpy(txRing + offset, in, n);
        if (closeOnCopy) rx[unsigned(F::State)] = uint32_t(W::Reset);
        return true;
    }
    void acquire() override { assert(entered); trace.push_back("acquire"); }
    void release() override { assert(entered); trace.push_back("release"); }
    bool notify() override {
        assert(trace.back() == "release");
        if (!step("notify")) return false;
        ++notifications;
        return true;
    }
    void resetTrace() { trace.clear(); calls = 0; failAt = 0; }
    void drainTx() { tx[unsigned(F::Tail)] = tx[unsigned(F::Head)]; }
    static void put(uint8_t *p, uint32_t v) {
        for (unsigned i = 0; i < 4; ++i) p[i] = uint8_t(v >> (i * 8));
    }
    // Simulated remote publication. Never called through production owner I/O.
    void queue(const uint8_t *payload, uint32_t n, uint32_t publishBytes = UINT32_MAX) {
        uint8_t b[272] = {};
        assert(n <= 252);
        put(b, n);
        memcpy(b + 20, payload, n);
        uint32_t head = rx[unsigned(F::Head)];
        for (uint32_t i = 0; i < n + 20; ++i) rxRing[(head + i) & (size - 1)] = b[i];
        rx[unsigned(F::Head)] = (head + (publishBytes == UINT32_MAX ? n + 20 : publishBytes)) & (size - 1);
        rx[unsigned(F::HeadFlag)] = 1;
    }
};

static void ready(Fake &f, C &c, bool words = false, uint32_t size = 64) {
    f.words = words; f.size = size;
    expect(c.configure(size, words) == R::Ok);
    expect(c.open(100, 1000) == R::Pending);
    expect(c.state() == C::State::Opening && f.notifications == 1);
    expect(c.poll(101) == R::Pending); // remote CLOSED is not yet a handshake
    f.rx[unsigned(F::State)] = uint32_t(W::Opening);
    f.rx[unsigned(F::StateFlag)] = 1;
    expect(c.poll(102) == R::Pending);
    expect(f.rx[unsigned(F::StateFlag)] == 0 && f.tx[unsigned(F::BlockRead)] == 1);
    expect(c.state() == C::State::AwaitRemoteOpen && f.notifications == 2);
    expect(c.poll(103) == R::Pending);
    f.rx[unsigned(F::State)] = uint32_t(W::Opened);
    expect(c.poll(104) == R::Ok && c.state() == C::State::Open);
    expect(f.tx[unsigned(F::Dsr)] == 1 && f.tx[unsigned(F::Cts)] == 1 && f.tx[unsigned(F::Cd)] == 1);
    expect(f.tx[unsigned(F::Ri)] == 0 && f.tx[unsigned(F::HeadFlag)] == 0 && f.tx[unsigned(F::TailFlag)] == 0);
    expect(!f.entered);
    f.resetTrace();
}



using Service = PbamRpmChannel;
using SR = Service::Result;
struct ServiceGate : Service::Gate {
    bool entered = false, busy = false;
    unsigned enters = 0, leaves = 0;
    bool tryEnter() override {
        if (entered || busy) return false;
        ++enters; entered = true; return true;
    }
    void leave() override { assert(entered); ++leaves; entered = false; }
};

// The transport and service gate are distinct, but publication must happen
// inside BOTH. This is a real production packet owner, not a packet mock.
struct Remote : Fake {
    ServiceGate &gate;
    explicit Remote(ServiceGate &g) : gate(g) {}
    bool requireService = false, failNotify = false;
    bool notify() override {
        if (requireService) assert(gate.entered);
        if (failNotify) return false;
        return Fake::notify();
    }
};
static void ack(Remote &f, uint32_t id, bool remoteError=false) {
    uint8_t bytes[32] = {};
    Fake::put(bytes, PbamRpmV0::RequestService);
    Fake::put(bytes+4, remoteError ? 24u : 12u);
    Fake::put(bytes+8, PbamRpmV0::MessageIdTag);
    Fake::put(bytes+12, 4u); Fake::put(bytes+16, id);
    if (remoteError) {
        Fake::put(bytes+20, PbamRpmV0::ErrorTag);
        Fake::put(bytes+24, 4u);
        memcpy(bytes+28, "bad", 3);
    }
    f.queue(bytes, remoteError ? 32u : 20u);
}
static SR submit(Service &s, uint64_t now, uint32_t timeout=100) {
    const PbamRpmV0::Kvp kvps[] = {{PbamRpmV0::VoltageLevel,64}};
    return s.begin(PbamRpmV0::Set::Active,PbamRpmV0::Smpa,2,kvps,1,now,timeout);
}
static void integration() {
    for (bool word : {false,true}) {
        ServiceGate g; Remote f(g); C packet(f); ready(f,packet,word,512);
        f.requireService=true; Service s(packet,g);
        expect(s.configure(0)==SR::Ok);
        expect(!s.completion().valid);
        uint64_t clock=105;
        for (uint32_t id=1;id<=512;++id) {
            const unsigned before=f.notifications;
            expect(submit(s,clock++)==SR::Pending);
            expect(s.state()==Service::State::Waiting && s.pendingId()==id);
            expect(!s.completion().valid && f.notifications==before+1);
            const unsigned calls=f.calls;
            expect(submit(s,clock)==SR::Busy && f.calls==calls);
            Service::Completion out; out.valid=true;
            expect(s.poll(clock++,out)==SR::Pending && !out.valid);
            ack(f,id+1000);
            expect(s.poll(clock++,out)==SR::Stale && !out.valid && s.pendingId()==id);
            const bool reject=(id%7)==0;
            ack(f,id,reject);
            expect(s.poll(clock++,out)==(reject?SR::RemoteError:SR::Ack));
            expect(out.valid && out.ack.id==id);
            expect((out.ack.error!=PbamRpmV0::RemoteError::None)==reject);
            expect(s.state()==Service::State::Complete && !s.pendingId());
            f.drainTx();
            expect(g.enters==g.leaves && !g.entered);
        }
    }
}
static void admission() {
    ServiceGate g; Remote f(g); C packet(f); Service s(packet,g);
    expect(s.configure(0)==SR::Invalid);
    ready(f,packet,false,512);f.requireService=true;
    expect(s.configure(1)==SR::Invalid);
    expect(s.configure(0,0)==SR::Invalid);
    expect(s.configure(0)==SR::Ok);
    expect(s.configure(0)==SR::StateError);
    const unsigned calls=f.calls;
    g.busy=true;
    expect(submit(s,105)==SR::Busy && f.calls==calls && !s.pendingId());
    Service::Completion out;out.valid=true;
    expect(s.poll(105,out)==SR::Busy && !out.valid);
    g.busy=false;
    const PbamRpmV0::Kvp bad[]={{0,1}};
    expect(s.begin(PbamRpmV0::Set::Active,PbamRpmV0::Smpa,2,bad,1,105,100)==SR::Invalid);
    expect(submit(s,105,0)==SR::Invalid && f.calls==calls);
    expect(submit(s,UINT64_MAX,1)==SR::Invalid && f.calls==calls);
    expect(submit(s,105)==SR::Pending && s.pendingId()==1);
}
static void faults() {
    for (bool word : {false,true}) for (unsigned which=0;which<7;++which) {
        ServiceGate g;Remote f(g);C packet(f);ready(f,packet,word,512);
        f.requireService=true;Service s(packet,g);
        expect(s.configure(0)==SR::Ok);
        expect(submit(s,105,100)==SR::Pending);
        Service::Completion out;out.valid=true;
        SR result;
        if (which==0) {ack(f,1);result=s.poll(205,out);}
        else if (which==1) result=s.poll(104,out);
        else if (which==2) {
            f.rx[0]=uint32_t(W::Reset);result=s.poll(106,out);
        } else if (which==3) {
            uint8_t malformed[20]={};f.queue(malformed,20);result=s.poll(106,out);
        } else if (which==4) {
            f.failAt=f.calls+1;result=s.poll(106,out);
        } else if (which==5) {
            ack(f,1);f.rx[unsigned(F::BlockRead)]=0;
            // Receive publication occurs but its notify fails: no ACK output.
            f.failNotify=true;result=s.poll(106,out);
        } else {
            ack(f,1);f.closeOnCopy=true;result=s.poll(106,out);
        }
        expect(result==(which==0?SR::Timeout:which==1?SR::ClockError:
                        which==3?SR::Malformed:SR::TransportError));
        expect(!out.valid && !s.completion().valid && s.state()==Service::State::Fault);
        const unsigned calls=f.calls;
        expect(submit(s,210)==SR::StateError && f.calls==calls);
        expect(s.configure(0)==SR::StateError);
        expect(s.poll(210,out)==SR::StateError && !out.valid && f.calls==calls);
        expect(g.enters==g.leaves && !g.entered);
    }
}
static void sendFailures() {
    for (bool word : {false,true}) {
        for (unsigned position=1;position<=30;++position) {
            ServiceGate g;Remote f(g);C packet(f);ready(f,packet,word,512);
            f.requireService=true;Service s(packet,g);
            expect(s.configure(0)==SR::Ok);
            f.failAt=position;
            SR r=submit(s,105);
            if (f.calls<position) {expect(r==SR::Pending);continue;}
            expect(r==SR::TransportError && !s.completion().valid);
            expect(s.state()==Service::State::Fault);
            const unsigned calls=f.calls;
            expect(submit(s,106)==SR::StateError && calls==f.calls);
            expect(!g.entered && g.enters==g.leaves);
        }
        ServiceGate g;Remote f(g);C packet(f);ready(f,packet,word,64);
        f.requireService=true;Service s(packet,g);expect(s.configure(0)==SR::Ok);
        expect(submit(s,105)==SR::Pending);ack(f,1);
        Service::Completion out;expect(s.poll(106,out)==SR::Ack);
        // Do not drain first request; second cannot fit in the FIFO.
        expect(submit(s,107)==SR::TransportError);
        expect(s.packetResult()==C::Result::NoSpace && !s.completion().valid);
    }
}

static void receiveFailures() {
    for (bool word : {false,true}) {
        unsigned maxCalls=0;
        {
            ServiceGate g;Remote f(g);C packet(f);ready(f,packet,word,512);
            f.requireService=true;Service s(packet,g);expect(s.configure(0)==SR::Ok);
            expect(submit(s,105)==SR::Pending);ack(f,1);
            f.rx[unsigned(F::BlockRead)]=0;
            const unsigned before=f.calls;
            Service::Completion out;expect(s.poll(106,out)==SR::Ack);
            maxCalls=f.calls-before;
            expect(maxCalls>10 && out.valid);
        }
        for (unsigned pos=1;pos<=maxCalls;++pos) {
            ServiceGate g;Remote f(g);C packet(f);ready(f,packet,word,512);
            f.requireService=true;Service s(packet,g);expect(s.configure(0)==SR::Ok);
            expect(submit(s,105)==SR::Pending);ack(f,1);
            f.rx[unsigned(F::BlockRead)]=0;
            f.failAt=f.calls+pos;
            Service::Completion out;out.valid=true;
            expect(s.poll(106,out)==SR::TransportError && !out.valid);
            expect(s.state()==Service::State::Fault && !s.completion().valid);
            const unsigned before=f.calls;
            expect(s.poll(107,out)==SR::StateError && f.calls==before);
            expect(!g.entered && g.enters==g.leaves);
        }
        ServiceGate g;Remote f(g);C packet(f);ready(f,packet,word,512);
        f.requireService=true;Service s(packet,g);expect(s.configure(0)==SR::Ok);
        expect(submit(s,105)==SR::Pending);
        f.busy=true;Service::Completion out;out.valid=true;
        const unsigned before=f.calls;
        expect(s.poll(106,out)==SR::Pending && !out.valid && f.calls==before);
        f.busy=false;ack(f,1);expect(s.poll(107,out)==SR::Ack && out.valid);
    }
}
static void idExhaustion() {
    ServiceGate g;Remote f(g);C packet(f);ready(f,packet,false,512);
    f.requireService=true;Service s(packet,g);
    expect(s.configure(0,UINT32_MAX)==SR::Ok);
    expect(submit(s,105)==SR::Pending);ack(f,UINT32_MAX);
    Service::Completion out;expect(s.poll(106,out)==SR::Ack);
    const unsigned calls=f.calls;
    expect(submit(s,107)==SR::IdExhausted && f.calls==calls);
    expect(!s.completion().valid && s.state()==Service::State::Fault);
}
int main() {
    integration();admission();faults();sendFailures();receiveFailures();idExhaustion();
    printf("PASS %u production RPM service/packet/exchange checks; synthetic remote only, no phone supply or GPU execution\n",checks);
}
