"""Generate the local preview and stage only public files for GitHub Pages."""
import html
import re
import shutil
import subprocess
from pathlib import Path

DOCS = Path(__file__).resolve().parent
ROOT = DOCS.parent
REPO = "https://github.com/JorenSix/Olaf"


def rewrite(match):
    attr, url = match.groups()
    url, sep, fragment = url.partition("#")
    if url.startswith("../../"):
        path = ROOT / url[6:]
        if not path.exists():
            raise ValueError(f"Broken repository link {url}")
        if attr == "src":
            shutil.copy(path, DOCS / "html")
            url = path.name
        else:
            url = f"{REPO}/{'tree' if path.is_dir() else 'blob'}/main/{url[6:]}"
    elif url.endswith(".md") and "://" not in url:
        url = Path(url).stem + ".html"
    return f'{attr}="{url}{sep}{fragment}"'


def render(file):
    body = subprocess.check_output(
        ["pandoc", "-f", "gfm", "-t", "html5", "--wrap=none", file], text=True)
    body = re.sub(r'(href|src)="([^"]+)"', rewrite, body)
    if 'href="../match.cast"' in body:
        body += '<script src="../replay.js"></script>'
    title = html.escape(file.read_text().splitlines()[0].strip("# "))
    out = DOCS / "html" / (file.stem + ".html")
    out.write_text(f"""<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title} · Olaf</title><link rel="stylesheet" href="../site.css">
<header><a class="brand" href="../index.html">Olaf</a><a href="README.html">Guides</a>
<a href="../doxygen/index.html">C API</a><a href="{REPO}">GitHub ↗</a></header>
<main class="article">{body}<hr><a href="README.html">← All guides</a></main></html>""")


def main():
    for command in (["zig", "build", "web", "web-inspector"], ["doxygen", "Doxyfile"]):
        subprocess.run(command, cwd=ROOT, check=True)
    demos = DOCS / "demos"
    wasm = ROOT / "targets/wasm"
    demos.mkdir(exist_ok=True)
    for pattern in ("*.html", "*.css", "1051039_34s-54s.mp3"):
        for file in wasm.glob(pattern):
            shutil.copy(file, demos)
    shutil.copytree(wasm / "js", demos / "js", dirs_exist_ok=True)
    shutil.copytree(ROOT / "zig-out/inspector", demos / "inspector", dirs_exist_ok=True)
    (DOCS / "html").mkdir(exist_ok=True)
    for file in [DOCS / "README.md", *sorted((DOCS / "source").glob("*.md"))]:
        render(file)
    shutil.copy(DOCS / "home.html", DOCS / "index.html")
    site = ROOT / "zig-out/site"
    site.mkdir(exist_ok=True)
    for folder in ("html", "demos", "doxygen"):
        shutil.copytree(DOCS / folder, site / folder, dirs_exist_ok=True)
    for pattern in ("index.html", "site.css", "install.sh", "match.cast", "replay.js", "*.svg", "*.webp", "*.png", "*.jpg"):
        for file in DOCS.glob(pattern):
            if file.name not in {"olaf_interaction.svg", "schema-zig_wrapper.svg"}:
                shutil.copy(file, site)
    for page in [site / "index.html", site / "doxygen/index.html", *(site / "html").glob("*.html"),
                 *(site / "demos").rglob("*.html")]:
        for link in re.findall(r'(?:href|src)="([^"]+)"', page.read_text()):
            if ":" not in link and not (page.parent / link.split("#")[0]).exists():
                raise SystemExit(f"Broken link in {page.name} to {link}")
    for path in ("install.sh", "doxygen/index.html", "demos/js/olaf.wasm", "demos/inspector/olaf-inspector.wasm"):
        if not (site / path).stat().st_size:
            raise SystemExit(f"Empty {path}")
    print(site / "index.html")


if __name__ == "__main__":
    main()
