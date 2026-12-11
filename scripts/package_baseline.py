"""Package the exact development baseline without Git, local tools or user data."""
from __future__ import annotations

import hashlib
import json
from pathlib import Path
import zipfile


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> None:
    root = Path(__file__).resolve().parents[1]
    output = root / "dist"
    output.mkdir(exist_ok=True)
    roots = [
        "Agent.md", ".gitignore", ".gitattributes", "README.md", "CMakeLists.txt", "agent", "app",
        "application", "domain", "infrastructure", "resources", "third_party",
        "docs", "scripts", "team-tasks", "tests", "csrc", "ctests", "include",
    ]
    paths: list[Path] = []
    for name in roots:
        path = root / name
        paths.extend([path] if path.is_file() else path.rglob("*"))
    paths = sorted(
        {p for p in paths if p.is_file() and "__pycache__" not in p.parts and p.suffix != ".pyc"},
        key=lambda p: p.relative_to(root).as_posix(),
    )
    content = {p.relative_to(root).as_posix(): p.read_bytes() for p in paths}
    manifest = {
        "name": "SmartSchedule leader baseline v1",
        "scope": "Model, ports, SQLite initialization and read-only desktop preview; A/B business implementation pending",
        "files": [{"path": name, "sha256": digest(data)} for name, data in content.items()],
    }
    manifest_data = json.dumps(manifest, ensure_ascii=False, indent=2).encode("utf-8")
    archive = output / "SmartSchedule-baseline-source.zip"
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as package:
        for name, data in content.items():
            package.writestr(name, data)
        package.writestr("BASELINE-MANIFEST.json", manifest_data)
    with zipfile.ZipFile(archive) as package:
        assert package.testzip() is None, "Source archive CRC verification failed"
        for entry in manifest["files"]:
            assert digest(package.read(entry["path"])) == entry["sha256"]
    (output / "SmartSchedule-baseline-source.manifest.json").write_bytes(manifest_data)
    (output / "SmartSchedule-baseline-source.sha256").write_text(
        digest(archive.read_bytes()) + "  " + archive.name + "\n", encoding="ascii"
    )
    print(f"Packaged and verified {len(content)} source/design files: {archive}")


if __name__ == "__main__":
    main()
