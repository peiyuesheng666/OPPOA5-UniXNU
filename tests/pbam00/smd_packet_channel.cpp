#include "../../drivers/pbam00/iokit/Kernel/PbamSmdPacketChannel.h"
#include "../../drivers/pbam00/iokit/Kernel/PbamRpmV0.h"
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
static unsigned checks, injections;
static void expect(bool b) { ++checks; assert(b); }

struct Fake : C::Io {
    uint32_t tx[11] = {}, rx[11] = {};
    uint8_t txRing[512] = {}, rxRing[512] = {};
    uint32_t size = 64;
    bool words = false, entered = false, busy = false, reconciled = true;
    unsigned calls = 0, failAt = 0, notifications = 0;
    bool closeOnCopy = false, publishOnCopy = false;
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
        if (publishOnCopy) {
            publishOnCopy = false;
            const uint8_t next[4] = {5,6,7,8};
            queue(next, sizeof(next)); // remote publishes after the head snapshot
        }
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

static void layouts() {
    for (bool word : {false, true}) {
        unsigned offsets[] = {0,4,5,6,7,8,9,10,11,12,16};
        for (unsigned i = 0; i < 11; ++i) {
            F field = static_cast<F>(i);
            expect(C::fieldOffset(D::Tx, field, word) == (word ? i * 4 : offsets[i]));
            expect(C::fieldOffset(D::Rx, field, word) == (word ? 44u : 20u) + (word ? i * 4 : offsets[i]));
            expect(C::fieldBytes(field, word) == (word || i == 0 || i >= 9 ? 4u : 1u));
        }
    }
    for (uint32_t size : {0u, 16u, 20u, 21u, 24u, 63u, 65u, UINT32_MAX}) {
        Fake f; C c(f);
        expect(c.configure(size, false) == R::Invalid);
        expect(c.state() == C::State::Unconfigured && f.calls == 0);
    }
    Fake f; C c(f);
    expect(c.open(0,100) == R::StateError);
    expect(c.configure(64,false) == R::Ok);
    expect(c.configure(64,false) == R::StateError);
    expect(c.open(UINT64_MAX,1) == R::Invalid);
    expect(c.open(100,0) == R::Invalid);
    expect(c.open(100,5001) == R::Invalid && f.calls == 0);
    f.reconciled = false;
    expect(c.open(100,100) == R::Busy && c.state() == C::State::Closed);
    f.reconciled = true; f.busy = true;
    expect(c.open(100,100) == R::Busy && !f.entered);
}

static void handshakeFailures() {
    for (unsigned which = 0; which < 6; ++which) {
        Fake f; C c(f); expect(c.configure(64, false) == R::Ok);
        if (which == 0) f.tx[0] = uint32_t(W::Opened);
        if (which == 1) f.rx[0] = uint32_t(W::Opened);
        if (which == 2) f.tx[unsigned(F::Head)] = 4;
        if (which == 3) f.rx[unsigned(F::Tail)] = 4;
        if (which == 4) f.rx[0] = uint32_t(W::Reset);
        if (which == 5) f.rx[unsigned(F::Head)] = 64;
        expect(c.open(100,100) == (which == 5 ? R::Malformed : R::InheritedState));
        expect(c.state() == C::State::Fault && f.notifications == 0 && !f.entered);
        unsigned calls = f.calls;
        expect(c.open(100,100) == R::StateError && f.calls == calls);
    }
    for (unsigned which = 0; which < 4; ++which) {
        Fake f; C c(f); expect(c.configure(64,false) == R::Ok);
        expect(c.open(100,100) == R::Pending);
        R result;
        if (which == 0) result = c.poll(200);
        else if (which == 1) result = c.poll(99);
        else { f.rx[0] = which == 2 ? 5u : 7u; result = c.poll(101); }
        expect(result == (which == 0 ? R::Timeout : which == 1 ? R::ClockError : which == 2 ? R::RemoteClosed : R::Malformed));
        expect(c.state() == C::State::Fault && !f.entered);
    }
}

static void wrapAndCapacity() {
    uint8_t payload[252]; for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = uint8_t(i ^ 0xa5);
    for (bool word : {false, true}) {
        Fake f; C c(f); ready(f, c, word);
        uint64_t clock = 105;
        for (unsigned length = word ? 4 : 1; length <= 40; length += word ? 4 : 1) {
            for (unsigned repetition = 0; repetition < 64; ++repetition) {
                uint32_t head = f.tx[unsigned(F::Head)];
                unsigned notifications = f.notifications;
                expect(c.send(payload, length, clock++) == R::Ok);
                expect(f.notifications == notifications + 1);
                uint8_t expected[272] = {}; Fake::put(expected, length); memcpy(expected + 20,payload,length);
                for (unsigned i = 0; i < length + 20; ++i) expect(f.txRing[(head + i) & 63u] == expected[i]);
                // Every publication follows payload -> release -> head/flag -> release -> notify.
                const auto &t = f.trace;
                expect(t[t.size()-2] == "notify" && t[t.size()-3] == "release");
                const std::vector<std::string> suffix = {
                    "acquire", "release", "wt6", "wt10", "wt5", "release", "notify", "leave"
                };
                expect(t.size() >= suffix.size());
                expect(std::vector<std::string>(t.end()-suffix.size(),t.end()) == suffix);
                f.drainTx();
                f.queue(payload,length);
                uint8_t out[256]; memset(out,0xcc,sizeof(out)); size_t n = 99;
                expect(c.receive(out, sizeof(out), n, clock++) == R::Ok && n == length);
                expect(!memcmp(out,payload,length) && out[length] == 0xcc);
                expect(f.rx[unsigned(F::Tail)] == f.rx[unsigned(F::Head)] && !f.entered);
                f.resetTrace();
            }
        }
        uint8_t out[256]; memset(out,0xdd,sizeof(out)); size_t n = 99;
        expect(c.receive(out,sizeof(out),n,clock++) == R::NoPacket && !n && out[0] == 0xdd);
        unsigned notifications = f.notifications;
        expect(c.send(payload,40,clock++) == R::Ok);
        uint32_t head = f.tx[unsigned(F::Head)];
        expect(c.send(payload,4,clock++) == R::NoSpace);
        expect(f.notifications == notifications + 1 && f.tx[unsigned(F::Head)] == head);
        f.drainTx();
        expect(c.send(payload,44,clock++) == R::Invalid); // header+payload >= ring
        expect(c.send(nullptr,4,clock++) == R::Invalid);
        expect(c.send(payload,0,clock++) == R::Invalid);
        expect(c.send(payload,253,clock++) == R::Invalid);
        if (word) expect(c.send(payload,3,clock++) == R::Invalid);
        f.queue(payload,4);
        uint32_t tail = f.rx[unsigned(F::Tail)];
        expect(c.receive(out,3,n,clock++) == R::BufferSmall && !n && out[0] == 0xdd);
        expect(f.rx[unsigned(F::Tail)] == tail);
        f.rx[unsigned(F::BlockRead)] = 1;
        notifications = f.notifications;
        expect(c.receive(out,sizeof(out),n,clock++) == R::Ok && n == 4);
        expect(f.notifications == notifications); // remote blocks read notification
    }
    Fake f; C c(f); ready(f,c,true,512);
    expect(c.send(payload,252,105) == R::Ok);
    f.queue(payload,252);
    uint8_t out[252]; size_t n;
    expect(c.receive(out,sizeof(out),n,106) == R::Ok && n == 252 && !memcmp(out,payload,n));
}

// Receiver acknowledges the observed data indication BEFORE head sampling,
// so a remote publication during copying keeps its new fHEAD indication.
// This is a packet-owner fake race, not proof of servicing the whole RPM edge.
static void earlyHeadAcknowledgement() {
    const uint8_t payload[4] = {1,2,3,4}, next[4] = {5,6,7,8};
    for (bool word : {false,true}) {
        Fake f; C c(f); ready(f,c,word);
        f.queue(payload,4);
        f.publishOnCopy = true;
        uint8_t out[16] = {}; size_t n = 0;
        expect(c.receive(out,sizeof(out),n,105) == R::Ok && n == 4);
        expect(!memcmp(out,payload,4));
        expect(f.rx[unsigned(F::Head)] == 48 && f.rx[unsigned(F::Tail)] == 24);
        expect(f.rx[unsigned(F::HeadFlag)] == 1); // don't erase the NEW event
        size_t acknowledge = f.trace.size(), head = f.trace.size();
        for (size_t i = 0; i < f.trace.size(); ++i) {
            if (f.trace[i] == "wr5" && acknowledge == f.trace.size()) acknowledge = i;
            if (f.trace[i] == "rr10" && head == f.trace.size()) head = i;
        }
        expect(acknowledge < head && f.trace[acknowledge+1] == "release");
        expect(c.receive(out,sizeof(out),n,106) == R::Ok && n == 4);
        expect(!memcmp(out,next,4) && f.rx[unsigned(F::HeadFlag)] == 0);
        expect(f.rx[unsigned(F::Tail)] == 48);
        // An incomplete header is observed, but no payload/tail is consumed.
        f.queue(payload,4,word ? 4u : 2u);
        const uint32_t tail = f.rx[unsigned(F::Tail)];
        memset(out,0xcc,sizeof(out));
        const unsigned notifications = f.notifications;
        expect(c.receive(out,sizeof(out),n,107) == R::NoPacket && n == 0);
        expect(f.rx[unsigned(F::HeadFlag)] == 0);
        expect(f.rx[unsigned(F::Tail)] == tail && out[0] == 0xcc);
        expect(f.notifications == notifications && !f.entered);
    }
}

static void partialAndMalformed() {
    uint8_t payload[4] = {1,2,3,4}, out[16];
    for (unsigned published = 0; published < 24; ++published) {
        Fake f; C c(f); ready(f,c);
        f.queue(payload,4,published); memset(out,0xcc,sizeof(out)); size_t n = 99;
        expect(c.receive(out,sizeof(out),n,105) == R::NoPacket && n == 0 && out[0] == 0xcc);
        expect(f.rx[unsigned(F::Tail)] == 0 && f.notifications == 2);
        f.rx[unsigned(F::Head)] = 24;
        expect(c.receive(out,sizeof(out),n,106) == R::Ok && n == 4 && !memcmp(out,payload,4));
    }
    for (unsigned which = 0; which < 7; ++which) {
        Fake f; C c(f); ready(f,c,true);
        f.queue(payload,4);
        if (which == 0) Fake::put(f.rxRing,0);
        if (which == 1) Fake::put(f.rxRing,UINT32_MAX);
        if (which == 2) Fake::put(f.rxRing,3);
        if (which == 3) Fake::put(f.rxRing,44);
        if (which == 4) f.rx[unsigned(F::Head)] = 64;
        if (which == 5) f.rx[unsigned(F::Head)] = 23;
        if (which == 6) f.rx[unsigned(F::BlockRead)] = 2;
        memset(out,0xcc,sizeof(out)); size_t n = 99;
        expect(c.receive(out,sizeof(out),n,105) == R::Malformed && !n && out[0] == 0xcc);
        expect(c.state() == C::State::Fault && !f.entered);
    }
    for (bool receive : {false,true}) {
        Fake f; C c(f); ready(f,c); f.closeOnCopy = true;
        size_t n = 99; memset(out,0xcc,sizeof(out)); f.queue(payload,4);
        expect((receive ? c.receive(out,sizeof(out),n,105) : c.send(payload,4,105)) == R::RemoteClosed);
        expect(c.state() == C::State::Fault && f.tx[unsigned(F::Head)] == 0 && f.rx[unsigned(F::Tail)] == 0);
        if (receive) expect(!n && out[0] == 0xcc);
    }
    for (bool rx : {false,true}) {
        Fake f; C c(f); ready(f,c); f.queue(payload,4);
        (rx ? f.rx[unsigned(F::Tail)] : f.tx[unsigned(F::Head)]) = 4;
        size_t n; expect(c.receive(out,sizeof(out),n,105) == R::InheritedState);
        expect(c.state() == C::State::Fault);
    }
    Fake f; C c(f); ready(f,c); f.busy = true; size_t n = 99;
    expect(c.send(payload,4,105) == R::Busy && f.calls == 0);
    expect(c.receive(out,sizeof(out),n,105) == R::Busy && !n && f.calls == 0);
}

static void allIoFailures() {
    uint8_t payload[4] = {1,2,3,4};
    for (unsigned operation = 0; operation < 4; ++operation) {
        unsigned count = 0;
        { Fake f; C c(f);
          if (operation == 0) { expect(c.configure(64,false)==R::Ok); f.resetTrace(); expect(c.open(100,100)==R::Pending); }
          else if (operation == 1) { expect(c.configure(64,false)==R::Ok); expect(c.open(100,100)==R::Pending); f.rx[0]=1; f.resetTrace(); expect(c.poll(101)==R::Pending); }
          else { ready(f,c); if (operation == 2) expect(c.send(payload,4,105)==R::Ok);
                 else { f.queue(payload,4); uint8_t out[4]; size_t n; expect(c.receive(out,4,n,105)==R::Ok); } }
          count=f.calls;
        }
        for (unsigned fail = 1; fail <= count; ++fail) {
            Fake f; C c(f); uint8_t out[4] = {0xcc,0xcc,0xcc,0xcc}; size_t n=99;
            if (operation < 2) {
                expect(c.configure(64,false)==R::Ok);
                if (operation == 1) { expect(c.open(100,100)==R::Pending); f.rx[0]=1; }
            } else ready(f,c);
            f.resetTrace(); f.failAt=fail;
            R result;
            if (operation==0) result=c.open(100,100);
            else if (operation==1) result=c.poll(101);
            else if (operation==2) result=c.send(payload,4,105);
            else { f.queue(payload,4); result=c.receive(out,4,n,105); expect(n==0 && out[0]==0xcc); }
            ++injections;
            expect(result==R::IoError || result==R::NotifyError || (operation==0 && fail==1 && result==R::Busy));
            expect(!f.entered);
            if (result != R::Busy) {
                expect(c.state()==C::State::Fault);
                unsigned calls=f.calls;
                expect(c.poll(106)==R::StateError && f.calls==calls); // no silent retry
            }
        }
    }
}

static void rpmEndToEnd() {
    Fake f; C channel(f); ready(f,channel,true,512);
    PbamRpmV0Exchange x;
    using X = PbamRpmV0Exchange; using V = PbamRpmV0;
    expect(x.configure(0)==X::Result::Ok);
    V::Kvp kvp{V::VoltageLevel,64};
    expect(x.begin(V::Set::Active,V::Smpa,2,&kvp,1,105,100)==X::Result::Ok);
    expect(channel.send(x.packet(),x.packetBytes(),105)==R::Ok);
    expect(x.state()==X::State::Waiting && !x.ack()); // publication is NOT success
    uint8_t ack[20] = {};
    Fake::put(ack,V::RequestService); Fake::put(ack+4,12); Fake::put(ack+8,V::MessageIdTag);
    Fake::put(ack+12,4); Fake::put(ack+16,x.pendingId()+1); // stale but valid packet
    f.queue(ack,20); uint8_t out[252]; size_t n;
    expect(channel.receive(out,sizeof(out),n,106)==R::Ok);
    expect(x.receive(out,n,106)==X::Result::Stale && x.state()==X::State::Waiting);
    Fake::put(ack+16,x.pendingId()); f.queue(ack,20);
    expect(channel.receive(out,sizeof(out),n,107)==R::Ok);
    expect(x.receive(out,n,107)==X::Result::Ok && x.ack() && x.ack()->id==1);
    expect(x.begin(V::Set::Active,V::Smpa,2,&kvp,1,108,100)==X::Result::Ok);
    f.resetTrace(); f.failAt=1;
    expect(channel.send(x.packet(),x.packetBytes(),108)==R::IoError);
    expect(x.transportFailed()==X::Result::TransportError && !x.ack());
    expect(x.state()==X::State::Fault && channel.state()==C::State::Fault);
}

int main() {
    earlyHeadAcknowledgement();
    layouts(); handshakeFailures(); wrapAndCapacity(); partialAndMalformed();
    allIoFailures(); rpmEndToEnd();
    printf("PASS: %u assertions, %u I/O failure points; SMD layouts/owner/handshake/wrap/partial/ACK boundary (fake I/O, not hardware)\n",checks,injections);
}
