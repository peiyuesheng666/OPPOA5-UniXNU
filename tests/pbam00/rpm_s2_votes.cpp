// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/pbam00/iokit/Kernel/PbamRpmS2Votes.h"
#include <assert.h>
#include <stdio.h>
using V = PbamRpmS2Votes;
int main() {
    V votes; V::Change change{99,99,true};
    assert(!votes.configured());
    assert(votes.set(V::Client::Cpu,V::Svs,change) == V::Result::Unconfigured);
    assert(change.previous == 99 && change.current == 99 && change.changed);
    assert(votes.configure(V::Nom,V::Svs) == V::Result::InvalidPolicy);
    assert(votes.configure(65,V::Turbo) == V::Result::InvalidPolicy);
    assert(!votes.configured());
    assert(votes.configure(V::Off,V::TurboNoCpr) == V::Result::Ok);
    assert(votes.configure(V::Off,V::TurboNoCpr) == V::Result::AlreadyConfigured);
    assert(votes.aggregate() == V::Off);
    assert(votes.set(V::Client::Cpu,V::Svs,change) == V::Result::Ok);
    assert(change.previous == V::Off && change.current == V::Svs && change.changed);
    assert(votes.set(V::Client::Display,V::LowSvs,change) == V::Result::Ok);
    assert(change.previous == V::Svs && change.current == V::Svs && !change.changed);
    assert(votes.set(V::Client::Gpu,V::Turbo,change) == V::Result::Ok);
    assert(change.current == V::Turbo && change.changed);
    assert(votes.set(V::Client::Gpu,V::Off,change) == V::Result::Ok);
    assert(change.previous == V::Turbo && change.current == V::Svs);
    assert(votes.vote(V::Client::Cpu) == V::Svs && votes.vote(V::Client::Display) == V::LowSvs);
    assert(votes.set(V::Client::Cpu,V::Off,change) == V::Result::Ok);
    assert(change.current == V::LowSvs && votes.vote(V::Client::Display) == V::LowSvs);
    assert(votes.set(V::Client::Display,V::Off,change) == V::Result::Ok);
    assert(change.current == V::Off && change.changed);
    assert(votes.set(V::Client::Gpu,V::TurboNoCpr,change) == V::Result::Ok);
    assert(change.current == V::TurboNoCpr);
    assert(votes.set(V::Client::Cpu,65,change) == V::Result::InvalidLevel);
    assert(votes.aggregate() == V::TurboNoCpr);
    assert(votes.set(static_cast<V::Client>(255),V::Nom,change) == V::Result::InvalidClient);
    assert(votes.aggregate() == V::TurboNoCpr);
    // The independently established boot hold survives release of every
    // known client. The validated board ceiling cannot be exceeded.
    V guarded;
    assert(guarded.configure(V::Svs,V::Nom) == V::Result::Ok);
    assert(guarded.aggregate() == V::Svs);
    assert(guarded.set(V::Client::Gpu,V::Nom,change) == V::Result::Ok);
    const V::Change before = change;
    assert(guarded.set(V::Client::Gpu,V::Turbo,change) == V::Result::InvalidLevel);
    assert(change.previous == before.previous && change.current == before.current && change.changed == before.changed);
    assert(guarded.vote(V::Client::Gpu) == V::Nom && guarded.aggregate() == V::Nom);
    assert(guarded.set(V::Client::Gpu,V::Off,change) == V::Result::Ok);
    assert(guarded.aggregate() == V::Svs);
    const uint32_t levels[] = {0,16,32,48,64,128,192,256,320,384,416};
    for (uint32_t cpu : levels) for (uint32_t display : levels) for (uint32_t gpu : levels) {
        V model; assert(model.configure(V::LowSvs,V::TurboNoCpr) == V::Result::Ok);
        assert(model.set(V::Client::Cpu,cpu,change) == V::Result::Ok);
        assert(model.set(V::Client::Display,display,change) == V::Result::Ok);
        assert(model.set(V::Client::Gpu,gpu,change) == V::Result::Ok);
        uint32_t expected = cpu > display ? cpu : display;
        if (expected < V::LowSvs) expected = V::LowSvs;
        assert(model.set(V::Client::Gpu,0,change) == V::Result::Ok);
        assert(model.aggregate() == expected);
        assert(model.vote(V::Client::Cpu) == cpu && model.vote(V::Client::Display) == display);
    }
    puts("PASS S2 per-client corner max, idempotence, release isolation and invalid-input preservation");
}
