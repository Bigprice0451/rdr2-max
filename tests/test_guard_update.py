"""Exercise a built Windows guard with disposable files on a chosen test drive."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("guard", type=Path)
    parser.add_argument("scratch", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=args.scratch) as temp:
        root = Path(temp)
        guard = root / "RDR2MaxGuard.exe"
        shutil.copy2(args.guard, guard)
        source = root / "files"
        previous = root / "old library"
        current = root / "current library"
        for folder in (source, previous, current):
            folder.mkdir()
        marker = root / "game-folder.txt"
        marker.write_text(str(previous), encoding="utf-8")
        for folder in (previous, current):
            (folder / "RDR2.exe").write_bytes(b"test game marker")
        # An actual executable lets the guard exercise Steam's argument path.
        launcher = current / "test launcher.exe"
        shutil.copy2(Path(shutil.which("whoami.exe")), launcher)
        (source / "RDR2MaxSettings.ini").write_bytes(b"recover me")
        (source / "dxgi.dll").write_bytes(b"old renderer")
        (current / "dxgi.dll").write_bytes(b"new renderer")
        (source / "nvngx_dlss.dll").write_bytes(b"legacy mirror")

        def launch():
            subprocess.run([guard, launcher], check=True, capture_output=True, timeout=20)

        with ThreadPoolExecutor(max_workers=4) as pool:
            list(pool.map(lambda _: launch(), range(4)))
        assert (current / "RDR2MaxSettings.ini").read_bytes() == b"recover me"
        assert (current / "dxgi.dll").read_bytes() == b"new renderer"
        assert not (current / "nvngx_dlss.dll").exists()
        assert not (previous / "RDR2MaxSettings.ini").exists()
        assert not list(current.glob("*.rdr2max-tmp"))
        (current / "nvngx_dlss.dll").write_bytes(b"player replacement")
        launch()
        assert (current / "nvngx_dlss.dll").read_bytes() == b"player replacement"

        marker.write_text(str(current), encoding="utf-8")
        (current / "RDR2MaxSettings.ini").unlink()
        subprocess.run([guard], check=True, timeout=20)
        assert (current / "RDR2MaxSettings.ini").read_bytes() == b"recover me"
        marker.write_text(str(root), encoding="utf-8")
        subprocess.run([guard], check=True, timeout=20)
        assert not (root / "RDR2MaxSettings.ini").exists()
    print("Guard upgrade, concurrent restore, library move and DLSS replacement checks passed.")


if __name__ == "__main__":
    main()
