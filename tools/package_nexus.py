"""Build the player ZIP from a Release build and the tested Windows runtimes."""
import argparse
import hashlib
import re
import tempfile
import zipfile
from pathlib import Path

PROJECT = Path(__file__).resolve().parents[1]
BINARIES = (
    "RDR2Max.addon64", "RDR2MaxSetup.exe", "RDR2MaxGuard.exe",
    "RDR2MaxScriptHook.asi", "RDR2MaxPortable.asi",
)
# When refreshing a runtime, verify it in-game before updating its digest.
RUNTIMES = {
    "dxgi.dll": "0cee63f9c9f13f3ac909c5b4903f4dbb4b719a7ab3b4f13b0deaf83c814b94f7",
    "renodx-rdr2vk.addon64": "708f6525e3bbf6f15e447d6370d63771825123434fa3fa0728d13642a36286cf",
    "ScriptHookRDR2.dll": "3ac29fbe8c92b664e358f7d4f0af2ec9f1ca674885975087ef76bd98bf972a4c",
    "dinput8.dll": "956fb3765572d00f6c08bcae11e9856a00a68107464a87b6ccc6c1ffed46b88a",
    "nvngx_dlss.dll": "858ccff96360c3098db9264cd6f13d04a027e09b6ce7ad5bbc297570e824b4f2",
}
DOCUMENTS = {
    "RDR2 Max - Readme.txt": "release/RDR2 Max - Readme.txt",
    "RDR2Max-vulkan/ReShade.json": "release/ReShade.json",
    "RDR2Max-docs/Third party notices.md": "THIRD_PARTY_NOTICES.md",
    "RDR2Max-docs/ReShade license.txt": "third_party/reshade/LICENSE.md",
    "RDR2Max-docs/ImGui license.txt": "third_party/imgui/LICENSE.txt",
    "RDR2Max-docs/RenoDX license.txt": "third_party/renodx/LICENSE.txt",
    "RDR2Max-docs/NVIDIA DLSS license.txt": "third_party/dlss/LICENSE.txt",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="CMake Release output directory")
    parser.add_argument("runtimes", type=Path, help="Directory containing the tested game runtimes")
    parser.add_argument("reshade", type=Path, help="64-bit ReShade with full add-on support")
    parser.add_argument("destination", type=Path, help="Directory for the finished archive")
    args = parser.parse_args()
    version = re.search(r"project\(rdr2max VERSION ([\d.]+)", (PROJECT / "CMakeLists.txt").read_text())[1]
    files = {name: args.build / name for name in BINARIES}
    for name, expected in RUNTIMES.items():
        path = args.reshade if name == "dxgi.dll" else args.runtimes / name
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            parser.error(f"{path} differs from the tested release runtime")
        files[name] = path
    files.update({name: PROJECT / source for name, source in DOCUMENTS.items()})

    args.destination.mkdir(parents=True, exist_ok=True)
    archive = args.destination / f"RDR2 Max {version}.zip"
    with tempfile.TemporaryDirectory(dir=args.destination) as temp:
        pending = Path(temp) / archive.name
        with zipfile.ZipFile(pending, "w", zipfile.ZIP_DEFLATED) as output:
            for name, path in files.items():
                output.write(path, name)
        with zipfile.ZipFile(pending) as result:
            bad = result.testzip()
            if bad:
                raise ValueError(f"Archive verification failed for {bad}")
        pending.replace(archive)
    print(archive.resolve())


if __name__ == "__main__":
    main()
