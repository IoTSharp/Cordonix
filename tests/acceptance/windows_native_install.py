"""Exercise a real Windows Cordonix bootstrap and a two-phase loopback upgrade."""

import hashlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from zipfile import ZIP_DEFLATED, ZipFile


def package(executable):
    buffer = io.BytesIO()
    with ZipFile(buffer, "w", compression=ZIP_DEFLATED) as zip_file:
        zip_file.writestr("cdx.exe", executable)
        zip_file.writestr("docs/install.txt", "native installation fixture")
    return buffer.getvalue()


def run(program, *args, check=True, data=None):
    process = subprocess.Popen(
        [program, *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, encoding="utf-8", env=WINDOWS_ENV,
    )
    print(f"PID={process.pid} parent={os.getpid()} time={time.time():.3f} "
          f"command={process.args!r} deadline=25s", flush=True)
    try:
        stdout, stderr = process.communicate(data, timeout=25)
    except subprocess.TimeoutExpired:
        process.kill()
        process.communicate(timeout=4)
        raise
    if check:
        assert process.returncode == 0, (process.args, stdout, stderr)
    return process.returncode, stdout, stderr


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def await_pending(root, expected):
    deadline = time.monotonic() + 12
    for _ in range(80):
        path = root / "pending-update.json"
        if path.is_file() and read(path)["version"] == expected:
            return
        if time.monotonic() >= deadline:
            break
        time.sleep(0.15)
    raise AssertionError(f"pending {expected} not found: {read(root / 'last-update-check.json')}")


def main(executable, scratch):
    _, installed, _ = run(executable, "--version")
    version = installed.strip().split()[-1]
    match = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)", version)
    assert match, installed
    major, minor, patch = match.groups()
    alternate_digit = "8" if major[0] < "8" else "9"
    if len(major) == 1 and major == "9":
        alternate_digit = "8"
    future = f"{alternate_digit}{major[1:]}.{minor}.{patch}"
    if not tuple(map(int, future.split("."))) > tuple(map(int, version.split("."))):
        future = f"{major}.{str(int(minor) + 1).zfill(len(minor))}.{patch}"
    assert len(future) == len(version)
    content = executable.read_bytes()
    assert content.count(version.encode()) >= 2
    archives = {version: package(content), future: package(content.replace(version.encode(), future.encode()))}
    visible = [version]
    calls = []
    broken_hash = [False]

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            path = self.path
            calls.append(path)
            if path == "/offline":
                self.send_error(503)
                return
            if path in {"/catalog", "/latest"}:
                tag = visible[0]
                name = f"cordonix-{tag}-win-x64.zip"
                url = f"http://127.0.0.1:{self.server.server_port}"
                release = {"tag_name": f"v{tag}", "assets": [
                    {"name": name, "browser_download_url": f"{url}/{tag}/archive"},
                    {"name": f"{name}.sha256", "browser_download_url": f"{url}/{tag}/checksum"},
                ]}
                body = json.dumps(release if path == "/latest" else [release]).encode()
            else:
                _, tag, kind = path.split("/")
                archive = archives[tag]
                digest = "0" * 64 if broken_hash[0] else hashlib.sha256(archive).hexdigest()
                body = archive if kind == "archive" else f"{digest}  cordonix-{tag}-win-x64.zip\n".encode()
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="native install 中文 ", dir=scratch) as owned:
        root = Path(owned) / "target"
        with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as http:
            thread = threading.Thread(target=http.serve_forever, daemon=True)
            thread.start()
            try:
                url = f"http://127.0.0.1:{http.server_port}"
                params = ("--install", "--install-root", str(root), "--github-api",
                          f"{url}/offline", "--gitee-api", f"{url}/catalog")
                _, raw, _ = run(executable, *params, "--check-only")
                assert json.loads(raw)["source"] == "gitee" and not root.exists()
                _, raw, _ = run(executable, "--install", "--install-root", str(root),
                                "--github-api", f"{url}/latest", "--check-only")
                assert json.loads(raw)["source"] == "github" and not root.exists()
                broken_hash[0] = True
                code, raw, _ = run(executable, *params, check=False)
                assert code != 0 and json.loads(raw)["operation"] == "integrity_error"
                assert not (root / "current.json").exists()
                broken_hash[0] = False
                _, raw, _ = run(executable, *params)
                receipt = json.loads(raw)
                assert receipt["operation"] == "install", receipt
                launcher = Path(receipt["launcher"])
                assert launcher.is_file() and not list(root.glob("*.ps1"))
                assert read(root / "current.json")["version"] == version

                visible[0] = future
                _, output, notice = run(launcher, "--launch", "--version")
                assert version in output and not notice
                await_pending(root, future)
                assert read(root / "current.json")["version"] == version
                assert (root / "versions" / version / "cdx.exe").is_file()

                request = "\n".join((
                    '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}',
                    '{"jsonrpc":"2.0","id":2,"method":"ping"}',
                )) + "\n"
                _, output, notice = run(launcher, "--launch", "--mcp", data=request)
                responses = [json.loads(line) for line in output.splitlines()]
                assert responses[0]["result"]["serverInfo"]["version"] == future, responses
                assert responses[1] == {"jsonrpc": "2.0", "id": 2, "result": {}}
                assert f"updated from {version} to {future}" in notice
                assert not (root / "pending-update.json").exists()
                assert not (root / "versions" / version).exists()

                before = len(calls)
                run(launcher, "--launch", "--version")
                assert len(calls) == before, calls
                _, raw, _ = run(launcher, "--install", "--install-root", str(root), "--disable-auto-update")
                assert not json.loads(raw)["auto_update_enabled"]
                _, raw, _ = run(launcher, "--checkupgrade", "--install-root", str(root))
                assert json.loads(raw)["operation"] == "disabled"
                assert len(calls) == before
                print(f"PASS native Windows installer, Gitee fallback, integrity check, daily update and MCP {future}")
            finally:
                http.shutdown()
                thread.join(timeout=3)


if __name__ == "__main__":
    WINDOWS_ENV = {name: value for name, value in os.environ.items()
                   if name.upper() not in {"PATH", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY"}}
    WINDOWS_ENV["PATH"] = os.path.join(os.environ["SystemRoot"], "System32")
    main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
