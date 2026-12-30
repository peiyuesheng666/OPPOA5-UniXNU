"""Bounded opt-in fix in disposable DarwinBoot build copy, not refs or device.
The forced header supplies XNU8792 layout; this preserves its command capacity
in the local buffer too, avoiding a 1024-byte copy into a 608-byte ABI field.
"""
from pathlib import Path
import hashlib,json,sys
PIN='d8953a808e25aca67890debe06d6f92ba88b5b7ae46b803341cd92f6f9151fb3'
def stage(folder):
 folder=Path(folder).resolve();root=Path(__file__).resolve().parents[2]
 if folder.is_relative_to(root/'refs'):raise ValueError('Never modify reference sources')
 p=folder/'DarwinBoot.c';raw=p.read_bytes()
 if hashlib.sha256(raw).hexdigest()!=PIN:raise ValueError('Unmodified pinned loader required')
 old=b'CHAR8                           CommandLine[1024];'
 new=b'CHAR8                           CommandLine[sizeof (((DARWIN_BOOT_ARGS *)0)->CommandLine)];'
 if raw.count(old)!=1:raise ValueError('Exact local command-buffer declaration changed')
 fixed=raw.replace(old,new)
 (folder/'DarwinBoot.upstream.c').write_bytes(raw);p.write_bytes(fixed)
 result=dict(upstream_sha256=PIN,staged_sha256=hashlib.sha256(fixed).hexdigest(),changes=1,before=old.decode(),after=new.decode(),scope='Local variable declaration only; requires paired forced XNU8792BootArgs.h; not memory or ADT clearance')
 (folder/'xnu8792-abi-stage.json').write_text(json.dumps(result,indent=2));return result
if __name__=='__main__':print(json.dumps(stage(sys.argv[1]),indent=2))
