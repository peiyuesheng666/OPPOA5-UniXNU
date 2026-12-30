"""Explicit phone context diagnostic composition; never a RAM ownership grant."""
FORBIDDEN = ('qemu_carrier_handoff', 'qemu_carrier_head_release',
             'qemu_carrier_ram_test', 'load_witness', 'compact_load_witness',
             'direct_witness_reader', 'cached_witness_reader', 'stream_kernel_experiment')
RETIREMENT = ('fresh_dxe_stack', 'fresh_carrier_context', 'retire_cpu_roots')

def configure(args):
    dma = getattr(args, "phone_carrier_dma_observation", False)
    psci = getattr(args, "phone_psci_observation", False)
    lifecycle = getattr(args, "phone_lifecycle_observation", False)
    if sum(map(bool,(dma,psci,lifecycle)))>1:
        raise ValueError("separate terminal phone diagnostics")
    ram = getattr(args, "phone_boot_ram_experiment", False)
    if ram and (dma or psci or lifecycle):
        raise ValueError("build-only RAM experiment excludes terminal observations")
    if ram:
        args.phone_fresh_context_diagnostic = True
    if dma or psci or lifecycle:
        args.phone_fresh_context_diagnostic = True
    fresh = args.phone_fresh_context_diagnostic
    if fresh:
        if any(getattr(args, name, False) for name in FORBIDDEN):
            raise ValueError('phone fresh context excludes all model and witness flags')
        args.phone_loader_diagnostic = True
        for name in RETIREMENT:
            setattr(args, name, True)
    if args.phone_loader_diagnostic:
        if any(getattr(args, name, False) for name in FORBIDDEN):
            raise ValueError('phone diagnostic excludes model and witness flags')
        if not fresh and any(getattr(args, name) for name in RETIREMENT):
            raise ValueError('phone retirement needs the explicit fresh-context diagnostic')
        args.sparse_loader = True

def validate_chain(chain):
    # This is the deployment validator, not a build-success check. Keep the
    # new unqualified path from inheriting the old diagnostic whitelist.
    if chain.get('phone_boot_ram_experiment', False) is not False:
        raise ValueError('phone RAM experiment is build-only: physical RAM/DMA handoff and on-device validation unresolved')
    if 'stream_kernel_stage' in chain:
        raise ValueError('streaming-kernel overlay is build/model-only; phone use unqualified')
    fresh = chain.get('phone_fresh_context_diagnostic', False)
    if type(fresh) is not bool:
        raise ValueError('invalid phone context selector')
    for name in FORBIDDEN:
        if chain.get(name, False) is not False:
            raise ValueError('model/witness flag in phone chain: ' + name)
    if chain.get('model_reclaim_compiled') is not False:
        raise ValueError('model reclaim in phone chain')
    for name in RETIREMENT:
        if chain.get(name) is not fresh:
            raise ValueError('incomplete phone context chain: ' + name)
    if fresh:
        stage = chain.get('phone_context_stage', {})
        if (stage.get('version') != 1 or stage.get('source_ram_release') is not False
                or stage.get('guard_modified') is not False
                or stage.get('events') != [31, 32, 33]):
            raise ValueError('missing bounded phone context staging')
        if chain.get('cpu_roots_machine_code_verified') is not True:
            raise ValueError('CPU retirement absent from final machine code')
    dma = chain.get('phone_carrier_dma_observation', False)
    lifecycle = chain.get('phone_lifecycle_observation', False)
    if type(lifecycle) is not bool:
        raise ValueError('invalid phone lifecycle selector')
    if type(dma) is not bool or (dma and (not fresh or lifecycle)):
        raise ValueError('invalid phone DMA observation composition')
    if dma:
        stage = chain.get('phone_dma_stage', {})
        if (stage.get('version') != 1 or stage.get('terminal_before_dxe') is not True
                or stage.get('source_ram_release') is not False or stage.get('guard_modified') is not False
                or stage.get('maximum_mmio_reads') != 16 or stage.get('pages') != [0x0700c000,0x07824000]):
            raise ValueError('unbounded phone DMA observation stage')
    psci = chain.get('phone_psci_observation', False)
    if type(psci) is not bool or (psci and (not fresh or dma or lifecycle)):
        raise ValueError('invalid phone PSCI observation composition')
    if psci:
        stage = chain.get('phone_psci_stage', {})
        if (stage.get('version') != 1 or stage.get('terminal_before_dxe') is not True
                or stage.get('source_ram_release') is not False or stage.get('guard_modified') is not False
                or stage.get('maximum_smc_calls') != 18
                or stage.get('allowed_function_ids') != [0x84000000,0x8400000a,0xc4000004]):
            raise ValueError('unbounded phone PSCI observation stage')
    if lifecycle:
        if not fresh or dma or psci:
            raise ValueError('invalid phone lifecycle composition')
        stage = chain.get('phone_lifecycle_stage', {})
        if (stage.get('version') != 1 or stage.get('terminal_before_dxe') is not True
                or stage.get('source_ram_release') is not False
                or stage.get('guard_modified') is not False
                or stage.get('maximum_smc_calls') != 18
                or stage.get('maximum_mmio_reads') != 18
                or stage.get('events') != list(range(33,51))
                or stage.get('journal_rows') != 18
                or stage.get('allowed_function_ids') != [0x84000000,0x8400000a,0xc4000004]
                or stage.get('pages') != [0x0700c000,0x070f8000,0x07824000]):
            raise ValueError('unbounded phone lifecycle observation stage')
    return fresh
