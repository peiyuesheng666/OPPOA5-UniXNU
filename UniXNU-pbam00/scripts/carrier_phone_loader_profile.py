"""Bounded phone diagnostic type, never an authorization by itself."""
from native_arch_profile import require
PROFILE='carrier-phone-loader-diagnostic-v1'
STREAM_PROFILE='pbam00-phone-stream-xnu-64m-v1'

def _validate_common_trace(m):
 require(type(m.get('trace_id')) is int and 0<m['trace_id']<2**32 and m.get('nonce')==m['trace_id'],'fresh trace')
 require(m.get('pstore_slot')==0 and m.get('boot_bytes')==67108864 and m.get('expanded_image_bytes')==0x3380000,'geometry')
 require(m.get('bark_seconds_nominal')==28 and m.get('bite_seconds_nominal')==31,'guard unchanged')

def validate_stream_manifest(m):
 require(type(m) is dict and m.get('profile')==STREAM_PROFILE and m.get('passed') is True and m.get('status')=='PASS','phone stream profile/build')
 for k in ['device_access','camera_access','partition_readback','pixel_readback','source_ram_release','XNU_executed']:
  require(m.get(k) is False,'unverified phone claim '+k)
 for k in ['uefi_arena_64m','stream_kernel_experiment','phone_stream_probe']:
  require(m.get(k) is True,'required stream flag '+k)
 require(m.get('stops_before_ebs_and_xnu') is False,'stream must be the EBS/XNU candidate')
 _validate_common_trace(m)
 return m

def validate_manifest(m):
 if isinstance(m,dict) and m.get('profile')==STREAM_PROFILE:
  return validate_stream_manifest(m)
 require(type(m) is dict and m.get('profile')==PROFILE and m.get('passed') is True and m.get('status')=='PASS','phone loader profile/build')
 for k in ['device_access','camera_access','phone_eligible','flash_eligible','transaction_authorized','runtime_verified','source_ram_release','UEFI_executed','XNU_executed','partition_readback','pixel_readback','model_reclaim_compiled']:
  require(m.get(k) is False,'unverified phone claim '+k)
 require(m.get('bounded_before_kernel_writes') is True and m.get('whole_image_stays_reserved') is True,'bounded source reservation required')
 _validate_common_trace(m)
 return m
