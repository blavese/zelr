"""Exercise first boot on disposable images. No host disk passthrough."""
from hashlib import sha256
from pathlib import Path
import tempfile

from harness import BUILD, Guest, build_once


def digest(path):
    h = sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
    return h.digest()


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        for mb, offset, prepare in [(32, 16*1024*1024 + 19, False),
                                    (32, 32*1024*1024 - 513, False),
                                    (65, None, False), (64, None, True)]:
            path = Path(folder, "boot.img")
            with path.open("wb") as f:
                f.truncate(mb * 1024 * 1024)
                if offset is not None:
                    f.seek(offset)
                    f.write(b"\x81")
            before = digest(path)
            vm = Guest(str(path), reuse=True, keep=True, memory=256,
                       extra=["-audio", "none", "-nic", "none"])
            try:
                vm.wait_boot()
                log = vm.serial()
                assert ("new disk prepared" in log) == prepare, log[-1000:]
                if not prepare:
                    assert "refusing to format" in log, log[-1000:]
            finally:
                vm.stop()
            assert (digest(path) != before) == prepare, (mb, offset)
            print("PASS", mb, "MiB", offset, "prepared" if prepare else "unchanged", flush=True)


if __name__ == "__main__":
    main()
