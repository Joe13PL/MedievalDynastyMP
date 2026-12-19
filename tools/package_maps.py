"""The package for makers of maps (docs/mapy-duze.md): release/MDMP-<version>-<commit>-mapy.zip with the map editor,
edytor_map.bat that starts it, and the two documents on maps. It is all Python, so nothing is built and the other
packages in release/ stay as they are (tools/package.bat makes those; its tools package has the same files).

    python tools/package_maps.py

It checks what it packs: the editor's self-test runs from the staged copy, and no link of the documents may lead
nowhere. Unpacked beside MDMP-server, the editor finds the server by itself.
"""
import hashlib
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RELEASE = ROOT / "release"
STAGE = RELEASE / "stage-mapy"
DOCS = ["mapy.md", "mapy-duze.md"]
NEEDED = ["edytor_map.bat", "map_editor.py", "mapedit/__init__.py", "mapedit/gui.py", "mapedit/model.py",
          "mapedit/export.py", "mapedit/render.py", "mapedit/pngio.py",
          "mapedit/view3d.py", *(f"docs/{d}" for d in DOCS)]


def plain_links(text, keep):
    """as cmake/package_doc.cmake does with MDMP_DOC_KEEP: links to the documents beside it, to the web and within it
    stay; the others (sources, resources, documents not in the package) become plain words"""
    kept = "|".join(["https?:", "#", *(re.escape(name) for name in keep)])
    text = re.sub(r"\]\((" + kept + ")", r"]@KEEP@(\1", text)
    text = re.sub(r"\[([^][]*)\]\([^()]*\)", r"\1", text)
    return text.replace("]@KEEP@(", "](")


def stage():
    shutil.rmtree(STAGE, ignore_errors=True)
    (STAGE / "mapedit").mkdir(parents=True)
    (STAGE / "docs").mkdir()
    for name in ("map_editor.py", "edytor_map.bat"):
        shutil.copyfile(ROOT / "tools" / name, STAGE / name)
    for source in sorted((ROOT / "tools" / "mapedit").glob("*.py")):
        shutil.copyfile(source, STAGE / "mapedit" / source.name)
    for name in DOCS:
        text = (ROOT / "docs" / name).read_text(encoding="utf-8")
        (STAGE / "docs" / name).write_text(plain_links(text, DOCS), encoding="utf-8", newline="")


def main():
    sys.path.insert(0, str(ROOT / "tools"))
    from package import problems_of  # the same checks as the other packages: nothing secret, nothing missing, links

    stage()
    found = problems_of("mapy", STAGE, NEEDED)
    if b"\r\n" not in (STAGE / "edytor_map.bat").read_bytes():
        found.append("mapy: edytor_map.bat has LF line ends, cmd.exe misreads it (.gitattributes keeps it CRLF)")
    test = subprocess.run([sys.executable, "-I", "-B", str(STAGE / "map_editor.py"), "--selftest"], capture_output=True,
                          text=True)
    if test.returncode != 0:
        found.append("mapy: the editor's self-test fails in the package:\n" + test.stdout + test.stderr)
    if found:
        print("\n".join(found))
        print(f"no package made: {len(found)} problem(s)")
        return 1
    protocol = (ROOT / "shared" / "protocol.h").read_text(encoding="utf-8")
    version = re.search(r'kClientVersion = "([^"]+)"', protocol).group(1)

    def git(*arguments):
        return subprocess.run(["git", *arguments], cwd=ROOT, capture_output=True, text=True, check=True).stdout.strip()

    commit = git("rev-parse", "--short", "HEAD") + ("-dirty" if git("status", "--porcelain") else "")
    for old in RELEASE.glob("MDMP-*-mapy.zip"):
        old.unlink()
    archive = RELEASE / f"MDMP-{version}-{commit}-mapy.zip"
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zipped:
        for path in sorted(STAGE.rglob("*")):
            if path.is_file():
                zipped.write(path, f"MDMP-mapy/{path.relative_to(STAGE).as_posix()}")
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    print(f"{archive.name}: {archive.stat().st_size / 1024:.0f} KB")
    print(f"{digest}  {archive.name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
