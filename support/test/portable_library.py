"""Integration checks with two independent homes and a read-only Olaf dataset."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import socket
import time
import urllib.request


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("zig-out/bin/olaf"))
    parser.add_argument("--dataset", type=Path, default=Path("dataset"))
    parser.add_argument("--preset", default="sven")
    parser.add_argument("--rest", action="store_true")
    args = parser.parse_args()
    binary = args.bin.resolve()
    query = (args.dataset / "queries/11266_69s-89s.mp3").resolve()
    ref = args.dataset / "ref/11266.mp3"
    name = "Jazz/Été, 1.mp3"
    with tempfile.TemporaryDirectory(prefix="olaf-library-") as tmp:
        first, second = [Path(tmp).resolve() / x for x in ("first", "second")]
        root = first / "Music"
        dest = second / "Other root"
        for folder in (root, dest):
            (folder.parent / ".olaf").mkdir(parents=True)
            (folder.parent / ".olaf/olaf_config.json").write_text(json.dumps({
                "preset": args.preset, "music_dir": str(folder),
                "rest_append_db_path_with_addr": False,
            }))
            (folder / name).parent.mkdir(parents=True)
            shutil.copyfile(ref, folder / name)

        def run(*cmd, fail=False):
            p = subprocess.run([binary, *cmd], cwd=home, env=dict(os.environ, HOME=str(home)),
                               capture_output=True, text=True, timeout=180)
            assert bool(p.returncode) == fail, (cmd, p.stdout, p.stderr)
            return p.stdout

        def files(*flags):
            return json.loads(run("stats", "--files", "--format", "json", *flags))["files"]

        def match(*flags):
            return json.loads(run("query", "--format", "json", *flags, query))["matches"][0]

        home = first
        run("store", root)
        row, = files("--relative")
        assert row["path"] == name, row
        before = match()
        assert before["path"] == str(root / name)
        home = second
        (home / ".olaf/db").mkdir()
        shutil.copyfile(first / ".olaf/db/data.mdb", home / ".olaf/db/data.mdb")
        root.rename(first / "disconnected")
        after = match()
        assert after["path"] == str(dest / name), after
        assert before["match_identifier"] == after["match_identifier"] == row["id"]
        assert before["match_count"] == after["match_count"]
        run("store", dest)
        assert files("--relative") == [row]
        run("cache", dest)
        run("store_cached", "-f")
        cached, = files("--relative")
        assert all(cached[k] == row[k] for k in ("path", "id", "fingerprints"))
        assert abs(cached["duration_seconds"] - row["duration_seconds"]) < 0.001
        if args.rest:
            with socket.socket() as sock:
                sock.bind(("127.0.0.1", 0))
                address = "127.0.0.1:%d" % sock.getsockname()[1]
            url = "http://" + address
            (first / "disconnected").rename(root)
            server = subprocess.Popen([binary, "rest", "serve", "--listen", address],
                                      env=dict(os.environ, HOME=str(first)), cwd=first,
                                      stdout=subprocess.DEVNULL)
            try:
                for _ in range(100):
                    try:
                        with urllib.request.urlopen(url + "/api/healthz", timeout=1):
                            break
                    except OSError:
                        time.sleep(.1)
                saved = json.loads(run("rest", "query", url, "--format", "json", query))
                assert saved["matches"][0]["path"] == str(dest / name), saved
                short = json.loads(run("rest", "query", url, "--format", "json", "--relative", query))
                assert short["matches"][0]["path"] == name
                run("rest", "store", url, dest / name)
                with urllib.request.urlopen(url + "/api/stats") as response:
                    assert json.load(response)["summary"]["song_count"] == 1
                with urllib.request.urlopen(url + "/api/query", data=query.read_bytes(), timeout=120) as response:
                    raw = json.load(response)["summary"]["matches"][0]
                    assert raw["path"] == str(root / name) and raw["relative_path"] == name
            finally:
                server.terminate()
                server.wait(timeout=10)
        run("store", "--with-ids", query, name)
        assert len(files()) == 2
        print(args.preset, "portable store, query, duplicate skip, cache and labels passed", row["id"])


if __name__ == "__main__":
    main()
