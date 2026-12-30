"""Project disk-backed scratch; no tmpfs workspaces or global mount changes."""
from pathlib import Path
import os
import subprocess

BUILD_ROOT = Path("/root/pbam00-build")
DISK_TYPES = {"ext2", "ext3", "ext4", "xfs", "btrfs", "9p", "drvfs", "ntfs", "ntfs3"}

def disk_directory(path):
    path = Path(path).resolve()
    ancestor = path
    while not ancestor.exists():
        ancestor = ancestor.parent
    filesystem = subprocess.check_output(
        ["findmnt", "-n", "-T", str(ancestor), "-o", "FSTYPE"], text=True).strip()
    if filesystem not in DISK_TYPES:
        raise ValueError("Disk scratch required, got " + filesystem + ": " + str(path))
    path.mkdir(parents=True, exist_ok=True)
    return path

def disk_temp_root():
    return disk_directory(BUILD_ROOT / ".tmp")

def disk_build_command(command, workspace, env):
    """POSIX IPC filenames stay on disk inside this build's private namespace."""
    workspace = disk_directory(workspace)
    scratch = disk_directory(workspace / ".tmp")
    ipc = disk_directory(workspace / ".disk-ipc")
    os.chmod(ipc, 0o1777)
    env.update(TMPDIR=str(scratch), TMP=str(scratch), TEMP=str(scratch))
    return ["unshare", "--mount", "--fork", "--propagation", "private",
            "bash", "-c", 'mount --bind "$1" /dev/shm && shift && exec "$@"',
            "pbam-disk-ipc", str(ipc), *map(str, command)]
