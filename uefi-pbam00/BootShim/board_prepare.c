#include <libfdt.h>
#include "BoardLayout.h"
#include "Handoff.h"
#include "DebugGuard.h"
#ifdef PBAM_PSTORE_JOURNAL
#include "BoardJournal.h"
#ifndef PBAM_SEC_PSTORE
#error Journal requires explicit SEC pstore debug profile
#endif
#endif
#ifdef PBAM_EARLY_PSTORE
#include "EarlyPstore.h"
#endif
#if !defined(PBAM_BOARD_ENTRY) || defined(QEMU_TEST) || !defined(PBAM_DEBUG_GUARD)
#error Only for guarded PBAM00 debug builds
#endif
#ifdef PBAM_SEC_PSTORE
#if !defined(PBAM_EARLY_PSTORE) || !defined(PBAM_ROUTE_PROBE) || defined(PBAM_WATCHDOG_ROUTE_ONLY)
#error SEC pstore requires traced early pstore and normal SEC dispatch
#endif
#endif
#ifdef PBAM_WATCHDOG_ROUTE_ONLY
#if !defined(PBAM_ROUTE_PROBE) || !defined(PBAM_EARLY_PSTORE) || !defined(PBAM_WARM_ROUTE_EXPERIMENT) || !defined(PBAM_DUAL_PON_EXPERIMENT)
#error Route-only test requires explicit trace, pstore and dual-warm experiment
#endif
/* Isolate reset routing from all FV copying, SEC and UEFI execution.
 * The hardware guard is one-shot: never pet or reset it in this loop. */
__attribute__((noreturn,noinline)) void PbamWatchdogRouteHold(void) {
    __asm__ volatile ("dsb sy" ::: "memory");
    for (;;) __asm__ volatile ("wfe" ::: "memory");
}
#endif
#ifdef PBAM_RECLAIM_SLOT0
#if !defined(PBAM_PSTORE_JOURNAL) || !defined(PBAM_SEC_PSTORE) || !defined(PBAM_DARWIN_JOURNAL)
#error Reclaimed slot0 requires the explicit Darwin journal debug profile
#endif
#endif
#ifdef PBAM_SDHCI_SNAPSHOT
#if !defined(PBAM_RECLAIM_SLOT0) || !defined(PBAM_PSTORE_JOURNAL)
#error SDHCI snapshot requires the guarded reclaimed-slot journal profile
#endif
#include "ReadOnlySdhci.h"
static int PbamSdhciPhysicalRead(void *context,unsigned long long address,unsigned *value) {
    (void)context;
    if (!value || (address!=0x07824078ULL && address!=0x07824924ULL)) return 0;
    __asm__ volatile ("dsb sy" ::: "memory");
    *value=*(volatile unsigned *)(unsigned long)address;
    __asm__ volatile ("dsb sy" ::: "memory");
    return 1;
}
#endif
#ifdef PBAM_DISPLAY_SNAPSHOT
#if !defined(PBAM_DISPLAY_JOURNAL) || !defined(PBAM_RECLAIM_SLOT0) || defined(PBAM_SDHCI_SNAPSHOT)
#error Display snapshot requires a separate guarded reclaimed-slot display profile
#endif
#include "ReadOnlyDisplay.h"
#include "DisplayJournal.h"
__attribute__((noinline)) static int PbamDisplayPhysicalRead(void *context,unsigned long long address,unsigned *value) {
    (void)context;
    if (!value || !PbamDisplayReadAddress(address)) return 0;
    __asm__ volatile ("dsb sy" ::: "memory");
    *value=*(volatile unsigned *)(unsigned long)address;
    __asm__ volatile ("dsb sy" ::: "memory");
    return 1;
}
#endif
#ifdef PBAM_MDP_SMMU_SNAPSHOT
#if !defined(PBAM_MDP_SMMU_JOURNAL) || !defined(PBAM_RECLAIM_SLOT0) || defined(PBAM_SDHCI_SNAPSHOT) || defined(PBAM_DISPLAY_SNAPSHOT)
#error Display snapshot requires a separate guarded reclaimed-slot display profile
#endif
#include "ReadOnlyMdpSmmu.h"
#include "MdpSmmuJournal.h"
__attribute__((noinline)) static int PbamSmmuPhysicalRead(void *context,unsigned long long address,unsigned *value) {
    (void)context;
    if (!value || !PbamMdpSmmuReadAddress(address)) return 0;
    __asm__ volatile ("dsb sy" ::: "memory");
    *value=*(volatile unsigned *)(unsigned long)address;
    __asm__ volatile ("dsb sy" ::: "memory");
    return 1;
}
#endif
#ifdef PBAM_MDP_CONTEXT_SNAPSHOT
#if !defined(PBAM_MDP_CONTEXT_JOURNAL) || !defined(PBAM_MDP_SMMU_JOURNAL) || !defined(PBAM_RECLAIM_SLOT0) || defined(PBAM_SDHCI_SNAPSHOT) || defined(PBAM_DISPLAY_SNAPSHOT) || defined(PBAM_MDP_SMMU_SNAPSHOT)
#error Display snapshot requires a separate guarded reclaimed-slot display profile
#endif
#include "ReadOnlyMdpContext.h"
#include "MdpContextJournal.h"
__attribute__((noinline)) static int PbamContextPhysicalRead(void *context,unsigned long long address,unsigned *value) {
    (void)context;
    if (!value || !PbamMdpContextReadAddress(address)) return 0;
    __asm__ volatile ("dsb sy" ::: "memory");
    *value=*(volatile unsigned *)(unsigned long)address;
    __asm__ volatile ("dsb sy" ::: "memory");
    return 1;
}
#endif
#ifdef PBAM_SPLASH_MARKER
#if !defined(PBAM_SPLASH_MARKER_JOURNAL) || !defined(PBAM_RECLAIM_SLOT0) || !defined(PBAM_PSTORE_JOURNAL) || defined(PBAM_SDHCI_SNAPSHOT) || defined(PBAM_DISPLAY_SNAPSHOT) || defined(PBAM_MDP_SMMU_SNAPSHOT) || defined(PBAM_MDP_CONTEXT_SNAPSHOT)
#error Marker requires a separate guarded combined-journal debug profile
#endif
#include "GuardedSplashPixelIo.h"
#include "GuardedSplashJournal.h"
#ifdef PBAM_SPLASH_HANDOFF
#include "SplashHandoff.h"
#endif
#ifdef PBAM_NATIVE_SCANOUT32
#include "NativeScanout32Io.h"
#endif
#endif
#ifdef PBAM_SPLASH_HANDOFF
/* Separate linked boundary lets the candidate gate bind result -> descriptor
 * commit -> FV copy. This consumes earlier live owner checks, never replaces them. */
#ifdef PBAM_NATIVE_SCANOUT32
typedef PbamNative32Plan PbamPublishedSplashPlan;
#else
typedef PbamMarkerPlan PbamPublishedSplashPlan;
#endif
__attribute__((noinline)) static int PbamPublishSplashHandoff(const PbamPublishedSplashPlan *plan,
    const volatile unsigned *log,const void *dt) {
    unsigned words[PBAM_SPLASH_WORDS];
    if (plan->base!=PBAM_SPLASH_BASE || plan->bytes!=PBAM_SPLASH_BYTES ||
        plan->stride!=PBAM_SPLASH_STRIDE ||
        !PbamSplashBuild(log[6],(unsigned)(Phys)dt,fdt_totalsize(dt),words))return 0;
    for(unsigned i=1;i<PBAM_SPLASH_WORDS;i++)BoardStage(PBAM_SPLASH_LOG_WORD+i,words[i]);
    BoardStage(PBAM_SPLASH_LOG_WORD,words[0]);
    return 1;
}
#endif
#ifdef PBAM_IMAGE_RESERVE
#if !defined(PBAM_NATIVE_IMAGE_SOURCE) || !defined(PBAM_RECLAIM_SLOT0) || !defined(PBAM_SPLASH_MARKER)
#error Image reservation requires source observer and exact guarded journal profile
#endif
#include "NativeImageBoundConfig.h"
#include "NativeImageRun.h"
static int PbamImageBoundWrite(void *context,unsigned word,unsigned value) {
 (void)context;
 if(word<PBAM_IMAGE_HANDOFF_WORD || word>=PBAM_IMAGE_HANDOFF_WORD+PBAM_IMAGE_HANDOFF_WORDS)return 0;
 BoardStage(word,value);return 1;
}
static int PbamImageBoundBarrier(void *context) {
 (void)context;__asm__ volatile("dsb sy" ::: "memory");return 1;
}
__attribute__((noinline)) static int PbamPublishBoundImage(const void *dt,Phys slot,
 const PbamNativeImageObservation *observed) {
 const PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 PbamImageBinding binding;
 return PbamBindNativeImageRun((volatile unsigned *)(Phys)BOARD_LOG,(Phys)dt,
   fdt_totalsize(dt),slot,0x41354732u,&expected,&binding) &&
   PbamPublishImageHandoff(observed,&binding,PbamImageBoundWrite,PbamImageBoundBarrier,0);
}
#endif
#ifdef PBAM_NATIVE_IMAGE_SOURCE
#include "NativeImageTiming.h"
__attribute__((noinline)) static int PbamImageSourcePhysicalRead(void *context,Phys address,unsigned *value) {
    const Phys base=*(const Phys *)context;
    if (!value || (address&3) ||
        !((address>=base && address<base+64) || address==base+PBAM_IMAGE_STARTUP_RVA)) return 0;
    *value=*(const volatile unsigned *)(unsigned long)address;
    return 1;
}
__attribute__((noinline)) static int PbamImageSourceObserve(const void *dt,
    unsigned long long slot,PbamNativeImageObservation *out) {
    Phys start,top;
    __asm__ volatile("adr %0, _start\n adr %1, stack_top" : "=r"(start),"=r"(top));
    Phys base=start-PBAM_IMAGE_SHIM_RVA;
    const Span live[]={{SEC_FV_BASE,SEC_TOP},{slot,slot+4096}};
    return PbamObserveNativeImageSource(dt,fdt_totalsize(dt),(Phys)dt,start,top,
        live,2,PbamImageSourcePhysicalRead,&base,out);
}
#endif
#ifdef PBAM_NATIVE_SCANOUT32
/* Failure-only append: no extra rows in the successful 50-row path.
 * These rows never authorize framebuffer/register writes. No retry. */
__attribute__((noinline)) static int PbamNative32FailureEmit(unsigned long long slot,
 const unsigned trace[8],unsigned reason,unsigned el,unsigned long long sctlr,
 const PbamNative32Span owners[4]) {
 const unsigned failure[5]={reason,el,(unsigned)sctlr,(unsigned)(sctlr>>32),0};
 const unsigned context[5]={(unsigned)owners[3].base,(unsigned)owners[3].size,
  (unsigned)owners[0].base,(unsigned)owners[0].size,(unsigned)owners[2].base};
 if(!reason || !PbamDisplayLine((volatile unsigned *)(unsigned long)slot,4096,trace,
    PBAM_NATIVE32_GATE_FAILURE,failure))return 0;
 return PbamDisplayLine((volatile unsigned *)(unsigned long)slot,4096,trace,
    PBAM_NATIVE32_GATE_CONTEXT,context);
}
typedef struct { unsigned long long slot;const unsigned *trace;
#ifdef PBAM_NATIVE_IMAGE_SOURCE
 const PbamNativeImageObservation *source;
#endif
} PbamNative32ProgressContext;
__attribute__((noinline)) static int PbamNative32ProgressEmit(void *context,unsigned step) {
 const PbamNative32ProgressContext *p=context;
 if(!p || step<1 || step>6)return 0;
 unsigned data[5]={step,0,0,0,0};
 (void)PbamTimingSample(data,32u+step);
#ifdef PBAM_NATIVE_IMAGE_SOURCE
 if (!PbamNativeImageTimingReplace(data,32u+step,p->source)) return 0;
#endif
 return PbamDisplayLine((volatile unsigned *)(unsigned long)p->slot,4096,p->trace,
     0x41354e70u+step-1,data);
}
__attribute__((noinline)) static int PbamNative32IntentEmit(unsigned long long slot,
 const unsigned trace[8],const PbamNative32Plan *plan) {
 if(!PbamNative32PlanValid(plan))return 0;
 const unsigned data[5]={(unsigned)plan->base,plan->stride,plan->bytes,plan->mapped_bytes,PBAM_NATIVE32_FORMAT};
 return PbamDisplayLine((volatile unsigned *)(unsigned long)slot,4096,trace,PBAM_NATIVE32_INTENT,data);
}
__attribute__((noinline)) static int PbamNative32ResultEmit(unsigned long long slot,
 const unsigned trace[8],unsigned done,const PbamNative32Result *result) {
 const unsigned data[5]={done,result->pixel_words_written,result->register_writes_attempted,
  result->register_writes_returned,result->framebuffer_barrier_returned |
  (result->config_barrier_returned<<1) | (result->flush_barrier_returned<<2)};
 return PbamDisplayLine((volatile unsigned *)(unsigned long)slot,4096,trace,PBAM_NATIVE32_RESULT,data);
}
#endif
extern unsigned char _start[], stack_top[], payload_start[], payload_end[];
extern int PbamBoardValidate(const void *,unsigned,Phys,const Span *,unsigned,
                         const unsigned char *,unsigned);
extern void BoardRecoveryBackend(GuardIo *);
Phys prepare(const void *dt) {
    GuardIo backend={0};
    BoardRecoveryBackend(&backend);
    Span shim={(Phys)_start,(Phys)stack_top};
    Phys size=(Phys)payload_end-(Phys)payload_start;
    if (size!=SEC_FV_SIZE || !PbamBoardValidate(dt,fdt_totalsize(dt),(Phys)dt,&shim,1,
        payload_start,(unsigned)size)) return 0;
    volatile unsigned *log=(volatile unsigned *)(Phys)BOARD_LOG;
    /* Invalidate any previous capture before changing its payload. */
    BoardStage(5, 0);
#ifdef PBAM_IMAGE_RESERVE
    BoardStage(PBAM_IMAGE_HANDOFF_WORD,0); /* owned BOARD_LOG, not pstore */
#endif
#ifdef PBAM_SPLASH_HANDOFF
    /* This entire page is already the owned BOARD_LOG, never a pstore bank. */
    BoardStage(PBAM_SPLASH_LOG_WORD,0);
#endif
    for (unsigned i=0;i<5;i++) log[i]=0;
    for (unsigned i=10;i<22;i++) log[i]=0; /* Invalidate SEC pstore descriptor. */
    log[8]=log[9]=0; /* Clear Darwin staging status from a previous run. */
#if defined(PBAM_ROUTE_PROBE) || defined(PBAM_EMBEDDED_XNU)
    BoardStage(6,PBAM_TRACE_ID);
    BoardStage(7,~PBAM_TRACE_ID);
    BoardStage(5,0x41354731); /* Workspace validated, before watchdog MMIO. */
#endif
#ifdef PBAM_EARLY_PSTORE
    unsigned long long ramoops=0;
#ifdef PBAM_SEC_PSTORE
    unsigned debug_zones=0;
#endif
    int pstore_safe=early_layout(dt,fdt_totalsize(dt),&ramoops) &&
        ((Phys)dt+fdt_totalsize(dt)<=ramoops || (Phys)dt>=ramoops+0x100000) &&
        ((Phys)stack_top<=ramoops || (Phys)_start>=ramoops+0x100000);
#ifdef PBAM_SEC_PSTORE
    if (pstore_safe) {
        unsigned long long checked=0;
        for (unsigned z=1;z<=7;z++)
            if (early_layout_min(dt,fdt_totalsize(dt),&checked,z) && checked==ramoops)
                debug_zones=z;
        /* Four independent records require four dump zones; occupied ones
         * remain untouched and can still reduce the available diagnostics. */
#ifndef PBAM_PSTORE_JOURNAL
        if (debug_zones<4) debug_zones=0;
#endif
        if (debug_zones) {
            log[10]=(unsigned)ramoops; log[11]=~log[10];
            log[12]=debug_zones; log[13]=~debug_zones;
            BoardStage(14,0x41355031); /* publish validated extent last */
#ifdef PBAM_PSTORE_JOURNAL
            for (unsigned z=0;z<debug_zones;z++) {
#ifdef PBAM_RECLAIM_SLOT0
                /* This run owns only the explicitly archived/reclaimed slot0.
                 * Never probe/fall through into any other persistent record. */
                if (z) break;
#endif
                Phys selected=ramoops+z*0x20000ULL;
#ifdef PBAM_RECLAIM_SLOT0
                if (!journal_create_reclaimed0((volatile unsigned *)selected,debug_zones,4096)) break;
#else
                if (!journal_create((volatile unsigned *)selected,4096)) continue;
#endif
                log[15]=(unsigned)selected;log[16]=~log[15];
                log[18]=(unsigned)(Phys)dt;log[19]=fdt_totalsize(dt);
                log[20]=~log[18];log[21]=~log[19];
                /* Descriptor spans two cache lines. Flush both before commit. */
                BoardStage(21,log[21]);BoardStage(15,log[15]);
                BoardStage(17,0x41354a31);
                BoardJournalEmit();break;
            }
#else
            debug_record_next((volatile unsigned *)(Phys)ramoops,debug_zones,
                              (const volatile unsigned char *)log);
#endif
        }
    }
#else
    if (pstore_safe)
        early_record((volatile unsigned *)(Phys)ramoops,0x20000,(const volatile unsigned char *)log);
#endif
#endif
    if (!PbamArmDebugGuard(dt,fdt_totalsize(dt),&backend)) return 0;
#ifdef PBAM_RECLAIM_SLOT0
    /* Refuse SEC dispatch if the exact slot failed its runtime header gate.
     * Arm the existing guard FIRST so refusal does not intentionally strand
     * the phone in entry.S's halt loop without its timeout recovery route. */
    if (log[17]!=0x41354a31 || log[15]!=(unsigned)ramoops) return 0;
#endif
#if defined(PBAM_ROUTE_PROBE) || defined(PBAM_EMBEDDED_XNU)
    BoardStage(5,0x41354732); /* Guard armed; FV not yet verified. */
#endif
#ifdef PBAM_SEC_PSTORE
#ifdef PBAM_PSTORE_JOURNAL
    BoardJournalEmit();
#else
    if (debug_zones)
        debug_record_next((volatile unsigned *)(Phys)ramoops,debug_zones,
                          (const volatile unsigned char *)log);
#endif
#endif
#ifdef PBAM_SPLASH_MARKER
    /* This is before FV copy and before SEC enables translation. The entry
     * already refused non-EL1 or MMU/D-cache-on. Backend rechecks every access.
     * Guard + exact runtime-owned journal are required before any device read. */
    unsigned marker_trace[8];
    for (unsigned i=0;i<8;i++) marker_trace[i]=log[i];
    unsigned long long marker_slot=0;
    if (!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&marker_slot) ||
        !BoardJournalAccessible(marker_slot) ||
        !PbamMarkerJournalIntent((volatile unsigned *)(unsigned long)marker_slot,4096,marker_trace)) return 0;
#ifdef PBAM_NATIVE_IMAGE_SOURCE
    PbamNativeImageObservation image_source;
    int image_status=PbamImageSourceObserve(dt,marker_slot,&image_source);
    if (image_status!=PBAM_IMAGE_OK) {
        const unsigned failure[5]={(unsigned)image_status,image_source.words_read,
            image_source.plan.handoff_checked,(unsigned)image_source.plan.handoff_result,
            image_source.header_matched | (image_source.startup_matched<<1)};
        (void)PbamDisplayLine((volatile unsigned *)(unsigned long)marker_slot,4096,marker_trace,
                             PBAM_IMAGE_FAILURE,failure);
        return 0;
    }
#endif
    PbamMarkerCapture marker;
    PbamMarkerProgressContext marker_progress={(volatile unsigned *)(unsigned long)marker_slot,marker_trace,&marker};
    int marker_acquired=PbamMarkerAcquire(dt,fdt_totalsize(dt),
        PbamMarkerPhysicalRegisters,PbamMarkerPhysicalRegisters,PbamMarkerPhysicalCpu,0,&marker,
        PbamMarkerJournalProgress,&marker_progress);
    if (!PbamMarkerJournalCapture((volatile unsigned *)(unsigned long)marker_slot,4096,
                                  marker_trace,&marker,(unsigned)marker_acquired) || !marker_acquired) return 0;
    if (!PbamMarkerDisjoint(&marker.plan,(Phys)dt,fdt_totalsize(dt)) ||
        !PbamMarkerDisjoint(&marker.plan,(Phys)_start,(Phys)stack_top-(Phys)_start) ||
        !PbamMarkerDisjoint(&marker.plan,SEC_FV_BASE,SEC_TOP-SEC_FV_BASE) ||
        !PbamMarkerDisjoint(&marker.plan,marker_slot,4096)) return 0;
    if (!PbamMarkerJournalWriteIntent((volatile unsigned *)(unsigned long)marker_slot,4096,marker_trace)) return 0;
#ifdef PBAM_SCANOUT_SNAPSHOT
    PbamScanoutSample scanout;
    if(!PbamScanoutBegin(PbamScanoutPhysicalRead,0,&scanout))return 0;
#endif
    unsigned marker_written=0;
    int marker_done=PbamMarkerDrawOrdered(&marker.plan,PbamMarkerPhysicalWrite,
        PbamMarkerPhysicalBarrier,0,&marker_written);
    if (!PbamMarkerJournalResult((volatile unsigned *)(unsigned long)marker_slot,4096,
         marker_trace,(unsigned)marker_done,marker_written) || !marker_done) return 0;
#ifdef PBAM_SCANOUT_SNAPSHOT
    if(!PbamScanoutEnd(PbamScanoutPhysicalRead,0,&scanout) || scanout.valid!=31)return 0;
    const unsigned scanout_data[5]={scanout.unpack,scanout.current_source,scanout.ctl_flush,
        scanout.line_before,scanout.line_after};
    if(!PbamDisplayLine((volatile unsigned *)(unsigned long)marker_slot,4096,marker_trace,
        PBAM_SCANOUT_SNAPSHOT_COMMIT,scanout_data))return 0;
#endif
#ifdef PBAM_NATIVE_SCANOUT32
    PbamNative32ProgressContext native_progress={marker_slot,marker_trace
#ifdef PBAM_NATIVE_IMAGE_SOURCE
        ,&image_source
#endif
    };
    if(!PbamNative32ProgressEmit(&native_progress,1))return 0; /* entry before CPU/prepare */
    PbamNative32Plan native_plan={0};
    const PbamNative32Span native_owners[4]={
        {(Phys)_start,(Phys)stack_top-(Phys)_start},
        {SEC_FV_BASE,SEC_TOP-SEC_FV_BASE},{marker_slot,4096},
        {(Phys)dt,fdt_totalsize(dt)}};
    unsigned native_el=0;unsigned long long native_sctlr=0;
    int native_cpu=PbamMarkerPhysicalCpu(0,&native_el,&native_sctlr);
    if(native_cpu && !PbamNative32ProgressEmit(&native_progress,2))return 0;
    int native_ready=native_cpu && PbamNative32Prepare(dt,fdt_totalsize(dt),&marker,
        &scanout,native_el,native_sctlr,native_owners,&native_plan,
        PbamNative32ProgressEmit,&native_progress);
    if(!native_ready) {
        (void)PbamNative32FailureEmit(marker_slot,marker_trace,
            native_cpu?native_plan.refusal_reason:PBAM_N32_CPU_SAMPLE,
            native_el,native_sctlr,native_owners);
        return 0;
    }
    if(!PbamNative32IntentEmit(marker_slot,marker_trace,&native_plan))return 0;
    PbamNative32Result native_result;
    int native_done=PbamNative32Transition(&native_plan,PbamNative32PhysicalPixel,
        PbamNative32PhysicalRegister,PbamNative32PhysicalBarrier,0,&native_result);
    if(!PbamNative32ResultEmit(marker_slot,marker_trace,(unsigned)native_done,&native_result) ||
        !native_done)return 0;
#endif
#ifdef PBAM_SPLASH_HANDOFF
    /* Commit only AFTER all fresh eligibility, ownership/disjoint gates and
     * the exact byte-write/barrier callbacks returned. Never source an earlier
     * boot's display sample, infer scanout, or authorize a larger write here. */
#ifdef PBAM_NATIVE_SCANOUT32
    if (!PbamPublishSplashHandoff(&native_plan,log,dt))return 0;
#else
    if (!PbamPublishSplashHandoff(&marker.plan,log,dt))return 0;
#endif
#endif
    /* Callback/barrier completion is NOT evidence that the display scanned it. */
#endif
#ifdef PBAM_MDP_SMMU_SNAPSHOT
    /* Intent must publish BEFORE MDSS reads; the callback cannot recover a stall.
     * No pixels, display registers, clocks, SMMU or panel controls are written. */
    unsigned smmu_trace[8];
    for (unsigned i=0;i<8;i++) smmu_trace[i]=log[i];
    unsigned long long smmu_slot=0;
    if (!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&smmu_slot) ||
        !BoardJournalAccessible(smmu_slot) ||
        !PbamSmmuIntent((volatile unsigned *)(unsigned long)smmu_slot,4096,smmu_trace)) return 0;
    PbamMdpSmmuSample smmu_sample;
    int smmu_completed=PbamMdpSmmuSnapshot(dt,fdt_totalsize(dt),PbamSmmuPhysicalRead,0,&smmu_sample);
    if (!PbamSmmuPublish((volatile unsigned *)(unsigned long)smmu_slot,4096,
                            smmu_trace,&smmu_sample,(unsigned)smmu_completed) ||
        !smmu_completed) return 0;
#endif
#ifdef PBAM_MDP_CONTEXT_SNAPSHOT
    /* Intent must publish BEFORE MDSS reads; the callback cannot recover a stall.
     * No pixels, display registers, clocks, SMMU or panel controls are written. */
    unsigned context_trace[8];
    for (unsigned i=0;i<8;i++) context_trace[i]=log[i];
    unsigned long long context_slot=0;
    if (!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&context_slot) ||
        !BoardJournalAccessible(context_slot) ||
        !PbamSmmuIntent((volatile unsigned *)(unsigned long)context_slot,4096,context_trace)) return 0;
    PbamMdpContextSample context_sample;
    int context_completed=PbamMdpContextSnapshot(dt,fdt_totalsize(dt),PbamContextPhysicalRead,0,&context_sample);
    if (!PbamMdpContextPublish((volatile unsigned *)(unsigned long)context_slot,4096,
                            context_trace,&context_sample) ||
        !context_completed) return 0;
#endif
#ifdef PBAM_DISPLAY_SNAPSHOT
    /* Intent must publish BEFORE MDSS reads; the callback cannot recover a stall.
     * No pixels, display registers, clocks, SMMU or panel controls are written. */
    unsigned display_trace[8];
    for (unsigned i=0;i<8;i++) display_trace[i]=log[i];
    unsigned long long display_slot=0;
    if (!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&display_slot) ||
        !BoardJournalAccessible(display_slot) ||
        !PbamDisplayIntent((volatile unsigned *)(unsigned long)display_slot,4096,display_trace)) return 0;
    PbamDisplaySample display_sample;
    int display_completed=PbamDisplaySnapshot(dt,fdt_totalsize(dt),PbamDisplayPhysicalRead,0,&display_sample);
    if (!PbamDisplayPublish((volatile unsigned *)(unsigned long)display_slot,4096,
                            display_trace,&display_sample,(unsigned)display_completed) ||
        !display_completed) return 0;
#endif
#ifdef PBAM_SDHCI_SNAPSHOT
    /* Guard and slot ownership are already established. Publish the intent
     * before the first MMIO read, so a bus stall is distinguishable. */
    unsigned saved[6];
    for (unsigned i=0;i<6;i++) saved[i]=log[i];
    BoardStage(5,0x41355349); /* A5SI: snapshot intent, not a completed read */
    BoardJournalEmit();
    PbamSdhciSample sample;
    int sampled=PbamSdhciSnapshot(dt,fdt_totalsize(dt),PbamSdhciPhysicalRead,0,&sample);
    BoardStage(0,sample.core_mode);BoardStage(1,sample.present_state);
    BoardStage(2,sample.flags);BoardStage(3,(unsigned)sampled);BoardStage(4,0);
    BoardStage(5,0x41355344); /* A5SD: typed raw snapshot, NOT DMA clearance */
    BoardJournalEmit();
    for (unsigned i=0;i<6;i++) BoardStage(i,saved[i]);
#endif
#ifdef PBAM_WATCHDOG_ROUTE_ONLY
    BoardStage(5,0x41355231); /* A5R1: armed; deliberately no FV dispatch. */
#ifdef PBAM_EARLY_PSTORE
    /* Separate empty zone: never rewrite the pre-arm record or old evidence.
     * Recheck that the active consumer allocates at least two dump zones. */
    unsigned long long second_base=0;
    if (pstore_safe && early_layout_min(dt,fdt_totalsize(dt),&second_base,2) &&
        second_base==ramoops)
        early_record((volatile unsigned *)(Phys)(ramoops+0x20000),0x20000,
                     (const volatile unsigned char *)log);
#endif
    PbamWatchdogRouteHold();
#else
#ifdef PBAM_IMAGE_RESERVE
    /* Source observation completed after guard + journal intent. No new rows,
     * pstore writes, timer changes, source reads or payload ownership grant. */
    if (!PbamPublishBoundImage(dt,marker_slot,&image_source)) return 0;
#endif
    memcpy((void *)(Phys)SEC_FV_BASE,payload_start,size);
    if (memcmp((void *)(Phys)SEC_FV_BASE,payload_start,size)) return 0;
#if defined(PBAM_ROUTE_PROBE) || defined(PBAM_EMBEDDED_XNU)
    BoardStage(5,0x41354631); /* Publish completion last. */
#endif
#ifdef PBAM_SEC_PSTORE
#ifdef PBAM_PSTORE_JOURNAL
    BoardJournalEmit();
#else
    if (debug_zones)
        debug_record_next((volatile unsigned *)(Phys)ramoops,debug_zones,
                          (const volatile unsigned char *)log);
#endif
#endif
    return SEC_FV_BASE;
#endif
}
