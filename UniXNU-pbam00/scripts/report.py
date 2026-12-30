"""Append one real result. Entries are single-line Markdown list items."""
from pathlib import Path
from tempfile import TemporaryDirectory
import fcntl, os, sys
from disk_temp import disk_temp_root

def save(path, title, rows):
    tmp = path.with_suffix('.md.tmp')
    # Bounded local writes: do not encode/write the entire history at once.
    with tmp.open('w', encoding='utf8') as stream:
        stream.write('# '+title+'\n\n')
        for row in rows:
            stream.write(row)
        stream.flush()
        os.fsync(stream.fileno())
    os.replace(tmp, path)

def record(folder, text):
    if not text.strip() or len(text.splitlines()) != 1 or '\n' in text or '\r' in text:
        raise ValueError('one nonempty result per record')
    latest, old = folder/'TESTS.md', folder/'ARCHIVE.md'
    with (folder/'.report.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        rows = {}
        for path in old, latest:
            if not path.exists(): continue
            with path.open(encoding='utf8') as stream:
                for row in stream:
                    if not row.strip() or row.startswith('# '): continue
                    if not row.startswith('- R') or not row.endswith('\n'): raise ValueError(path)
                    number = int(row.split()[1][1:])
                    if rows.setdefault(number,row) != row: raise ValueError('conflicting records')
        if sorted(rows) != list(range(1,len(rows)+1)): raise ValueError('missing record')
        n = len(rows)+1
        entries = [rows[i] for i in sorted(rows)] + [f'- R{n:04d} {text}\n']
        # Archive first; duplicate IDs after interruption are merged on restart.
        if n>50 or not old.exists(): save(old,'历史实测归档',entries[:-50])
        save(latest,'最近 50 轮实测',entries[-50:])

if __name__ == '__main__':
    if len(sys.argv)!=2: raise SystemExit('report.py "[environment] test — observed result" | --selftest')
    if sys.argv[1]=='--selftest':
        with TemporaryDirectory(dir=disk_temp_root()) as tmp:
            p=Path(tmp)
            for i in range(1,104):
                record(p,str(i))
                archive,latest=([int(x.split()[-1]) for x in (p/f).read_text().splitlines()[2:]] for f in ('ARCHIVE.md','TESTS.md'))
                assert archive+latest==list(range(1,i+1)) and len(latest)==min(i,50)
            print('PASS 103 records: 53 archived, 50 recent, temp directory only')
    else: record(Path(__file__).resolve().parents[1]/'reports',sys.argv[1])
