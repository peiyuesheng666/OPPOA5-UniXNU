"""Shared source/build/run binding. No authentication, image hash fixed point or devices."""
import hashlib,json
SCHEMA='pbam00-private-image-build-v1'
def generate(ledger,nonce,shim_bytes,profile):
 if type(nonce) is not int or not 0<nonce<2**32:raise ValueError('nonce')
 if type(shim_bytes) is not int or not 0<shim_bytes<=0x188000 or shim_bytes&4095:raise ValueError('shim footprint')
 if not ledger or not profile or not isinstance(profile,str):raise ValueError('inputs')
 for key,value in ledger.items():
  if not isinstance(key,str) or not key or key.startswith('/') or '..' in key.split('/') or len(value)!=64 or any(c not in '0123456789abcdef' for c in value):raise ValueError('source ledger')
 body=dict(schema=SCHEMA,source_sha256=dict(sorted(ledger.items())),nonce=nonce,shim_bytes=shim_bytes,profile=profile)
 canonical=json.dumps(body,sort_keys=True,separators=(',',':'),ensure_ascii=True).encode()
 digest=hashlib.sha256(canonical).hexdigest();tag=[int(digest[i:i+8],16) for i in range(0,32,8)]
 if not all(tag):raise ValueError('zero tag word; choose a fresh run nonce')
 header=('/* GENERATED private source binding, NOT authentication or phone qualification. */\n#pragma once\n'
  +'#define PBAM_BOUND_NONCE '+hex(nonce)+'u\n'
  +'#define PBAM_BOUND_SHIM_BYTES '+hex(shim_bytes)+'u\n'
  +'#define PBAM_BOUND_TAG {'+','.join(hex(v)+'u' for v in tag)+'}\n')
 return header,dict(**body,binding_sha256=digest,build_tag=tag,scope='source identity and build/run mix-up detection only; not authentication, ownership, DMA or phone eligibility')
