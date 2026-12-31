"""Real loopback SSH protocol acceptance; Paramiko is a test-server dependency only."""
import argparse
import base64
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import queue
import re
import select
import socket
import subprocess
import sys
import tempfile
import threading
import time
import uuid

import paramiko

DEADLINE = time.monotonic() + 150
STOP = threading.Event()
PASSWORD = "fixture-密码-$()-" + uuid.uuid4().hex
KEY = paramiko.RSAKey.generate(2048)
CLIENT_KEY = None
BOOTSTRAP_KEY = None
ROTATING_ALIAS = None
FINGERPRINT = hashlib.sha256(KEY.asbytes()).hexdigest()
THREADS = []
TRANSPORTS = []
PROCESSES = []
EVENTS = []
SERVER_HASHES = []


def budget():
    if STOP.is_set() or time.monotonic() >= DEADLINE:
        raise TimeoutError("SSH fixture deadline/cancellation")


def worker(function, *args):
    if sum(thread.is_alive() for thread in THREADS) >= 256:
        raise RuntimeError("fixture thread bound")
    def run():
        try:
            function(*args)
        except (EOFError, OSError, TimeoutError, paramiko.SSHException):
            pass
    thread = threading.Thread(target=run, daemon=True)
    THREADS.append(thread)
    thread.start()
    return thread


class Credential(ctypes.Structure):
    _fields_ = [("Flags", wintypes.DWORD), ("Type", wintypes.DWORD),
                ("TargetName", wintypes.LPWSTR), ("Comment", wintypes.LPWSTR),
                ("LastWritten", wintypes.FILETIME), ("CredentialBlobSize", wintypes.DWORD),
                ("CredentialBlob", ctypes.POINTER(ctypes.c_ubyte)), ("Persist", wintypes.DWORD),
                ("AttributeCount", wintypes.DWORD), ("Attributes", ctypes.c_void_p),
                ("TargetAlias", wintypes.LPWSTR), ("UserName", wintypes.LPWSTR)]


VAULT = ctypes.WinDLL("advapi32", use_last_error=True)
VAULT.CredWriteW.argtypes = [ctypes.POINTER(Credential), wintypes.DWORD]
VAULT.CredDeleteW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD]


def store(alias, user, secret):
    blob = secret.encode("utf-16-le")
    data = (ctypes.c_ubyte * len(blob)).from_buffer_copy(blob)
    value = Credential(Type=1, TargetName=alias, CredentialBlobSize=len(blob),
                       CredentialBlob=data, Persist=1, UserName=user)
    if not VAULT.CredWriteW(ctypes.byref(value), 0):
        raise ctypes.WinError(ctypes.get_last_error())


def shell(script, cwd, **environment):
    budget()
    process = subprocess.Popen([r"C:\Program Files\Git\bin\bash.exe", "--noprofile", "--norc", "-s"],
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                               cwd=cwd, env={**os.environ, **environment}, creationflags=subprocess.CREATE_NO_WINDOW)
    PROCESSES.append(process)
    try:
        stdout, stderr = process.communicate(script, timeout=min(8, DEADLINE - time.monotonic()))
        return stdout, stderr, process.returncode
    except subprocess.TimeoutExpired:
        process.kill()
        process.communicate(timeout=2)
        raise


def receive_line(channel):
    data = bytearray()
    for _ in range(5000):
        budget()
        if len(data) > 70000:
            raise RuntimeError("fixture input bound")
        if channel.recv_ready():
            ch = channel.recv(1)
            if not ch:
                raise EOFError()
            if ch in (b"\n", b"\r"):
                return data.decode("utf-8")
            data.extend(ch)
        elif channel.closed:
            raise EOFError()
        else:
            STOP.wait(.01)
    raise TimeoutError("fixture line bound")


class Server(paramiko.ServerInterface):
    def __init__(self):
        self.forward = {}
        self.requests = {}
        self.auth_event = 0
        self.closed_marker = None

    def check_auth_password(self, username, password):
        EVENTS.append(("auth", username))
        self.auth_event = len(EVENTS)
        return paramiko.AUTH_SUCCESSFUL if username == "fixture" and password == PASSWORD else paramiko.AUTH_FAILED

    def check_auth_publickey(self, username, key):
        EVENTS.append(("key_auth", username))
        return paramiko.AUTH_SUCCESSFUL if username == "fixture" and key in (KEY, CLIENT_KEY) else paramiko.AUTH_FAILED

    def get_allowed_auths(self, username):
        return "password,publickey"

    def check_channel_request(self, kind, chanid):
        return paramiko.OPEN_SUCCEEDED if kind == "session" else paramiko.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED

    def check_channel_direct_tcpip_request(self, chanid, origin, destination):
        if destination[0] != "127.0.0.1":
            return paramiko.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED
        self.forward[chanid] = destination
        EVENTS.append(("forward", destination))
        return paramiko.OPEN_SUCCEEDED

    def check_channel_pty_request(self, channel, term, width, height, pxwidth, pxheight, modes):
        return True

    def check_channel_exec_request(self, channel, command):
        self.requests[channel.get_id()] = ("exec", command)
        return command == b"bash -s"

    def check_channel_shell_request(self, channel):
        self.requests[channel.get_id()] = ("shell", b"")
        return True


def forward(channel, destination):
    peer = socket.create_connection(destination, timeout=2)
    try:
        for _ in range(15000):
            budget()
            ready, _, _ = select.select([channel, peer], [], [], .01)
            for source in ready:
                data = source.recv(32768)
                if not data:
                    return
                (peer if source is channel else channel).sendall(data)
    finally:
        peer.close()
        channel.close()


def exec_request(channel, cwd, server, transport):
    script = bytearray()
    for _ in range(15000):
        budget()
        if channel.recv_ready():
            script.extend(channel.recv(4096))
            if len(script) > 70000:
                raise RuntimeError("fixture script bound")
        elif channel.eof_received:
            break
        else:
            STOP.wait(.01)
    else:
        raise TimeoutError("fixture script deadline")
    EVENTS.append(("script", bytes(script)))
    if script.startswith(b"# observe shutdown\n"):
        server.closed_marker = Path(cwd, "shutdown.closed")
    if script.startswith(b"# observe expiry\n"):
        server.closed_marker = Path(cwd, "expiry.closed")
    if script.startswith(b"# rotate fixture credential\n") and ROTATING_ALIAS:
        store(ROTATING_ALIAS, "fixture", "invalid-after-rotation")
    if bytes(script).startswith(b"# cdx bootstrap key\n"):
        out, err, code = b"CDX_KEY_INSTALLED\n", b"", 0
    else:
        out, err, code = shell(bytes(script), cwd, CDX_AUTH=str(server.auth_event), CDX_CHANNEL=str(channel.get_id()))
    if script.startswith(b"# lose response\n"):
        transport.close()
        return
    if out:
        channel.sendall(out)
    if err:
        channel.sendall_stderr(err)
    channel.send_exit_status(code)
    channel.close()


def interactive_request(channel, cwd):
    channel.sendall(b"\x1b[32mGeneric jump menu\x1b[0m\r\nJump: Use :{number}<Enter> 0/26, name-asc\r\nmenu> ")
    selection = receive_line(channel)
    EVENTS.append(("selection", selection))
    if selection in (":17", ":18", ":19", ":20", ":21"):
        if selection == ":19":
            channel.sendall(b"[SSO_PERMISSION_DENIED] denied\r\n")
            return
        address = "192.0.2.8" if selection == ":18" else "192.0.2.7"
        channel.sendall(f"  0{selection[1:]}: node   {address}:22   ssh  fixture   \x1b[0m{selection[1:]}/26, name-asc".encode())
        if selection == ":18" or receive_line(channel) != "":
            return
        channel.sendall(b"\r\n| [fixture@192.0.2.7:22] Password: ")
        if receive_line(channel) != PASSWORD:
            return
        if selection == ":21":
            channel.sendall(b"\r\n| [fixture@192.0.2.7:22] Password: ")
            return
        channel.sendall(b"\r\n[fixture@asset ~]$ ")
        if receive_line(channel) != "su - root":
            return
        channel.sendall("密码：".encode())
        if receive_line(channel) != PASSWORD:
            return
        channel.sendall(b"\r\n[root@asset ~]# ")
        uid = re.search(r"'CDX_UID_' '([a-f0-9]{32})'", receive_line(channel))
        if uid:
            code = 1 if selection == ":20" else 0
            channel.sendall(f"\r\nCDX_UID_{uid.group(1)}:{code}\r\n".encode())
            if code == 0:
                interactive_script(channel, cwd, receive_line(channel), True)
        return
    if selection != ":connect fixture@127.0.0.1:2222":
        channel.close()
        return
    channel.sendall(b"Password:")
    if receive_line(channel) != PASSWORD:
        channel.close()
        return
    channel.sendall(b"fixture@asset$ ")
    line = receive_line(channel)
    if line == "su - root":
        channel.sendall(b"Password:")
        if receive_line(channel) != PASSWORD:
            channel.close()
            return
        channel.sendall(b"root@asset# ")
        line = receive_line(channel)
    interactive_script(channel, cwd, line, False)


def interactive_script(channel, cwd, line, gate):
    token = re.search(r"'CDX_READY_' '([a-f0-9]{32})'", line)
    if not token:
        channel.close()
        return
    token = token.group(1)
    channel.sendall(("\r\nCDX_READY_" + token + "\r\n").encode())
    wrapper = []
    for _ in range(3000):
        budget()
        line = receive_line(channel)
        wrapper.append(line)
        if line.startswith("cdx_result=$?;"):
            break
    else:
        raise RuntimeError("fixture heredoc bound")
    # The isolated Git Bash test account has no OS root user.
    if gate:
        wrapper.insert(0, "id() { echo 0; }; export -f id")
    out, err, code = shell(("\n".join(wrapper) + "\n").encode(), cwd)
    EVENTS.append(("interactive_wrapper", "\n".join(wrapper)))
    channel.sendall(out.replace(b"\n", b"\r\n") + err)
    channel.send_exit_status(code)
    channel.close()


def connection(sock, cwd):
    transport = paramiko.Transport(sock)
    TRANSPORTS.append(transport)
    transport.add_server_key(CLIENT_KEY if os.environ.get("CDX_ED_FIXTURE") and CLIENT_KEY else KEY)
    interface = Server()
    original_set_k_h = transport._set_K_H
    def record_set_k_h(shared_secret, exchange_hash):
        SERVER_HASHES.append(bytes(exchange_hash).hex())
        return original_set_k_h(shared_secret, exchange_hash)
    transport._set_K_H = record_set_k_h
    handshake_deadline = time.monotonic() + (0.25 if os.environ.get("CDX_SSH_PROBE_ONLY") else 5)
    try:
        transport.start_server(server=interface)
        for _ in range(512):
            budget()
            channel = transport.accept(timeout=.2)
            if channel is None:
                if not transport.is_active():
                    return
                if not interface.requests and time.monotonic() >= handshake_deadline:
                    return
                continue
            if channel.get_id() in interface.forward:
                worker(forward, channel, interface.forward[channel.get_id()])
                continue
            for _ in range(500):
                budget()
                request = interface.requests.get(channel.get_id())
                if request:
                    if request[0] == "exec":
                        worker(exec_request, channel, cwd, interface, transport)
                    else:
                        worker(interactive_request, channel, cwd)
                    break
                STOP.wait(.01)
        for _ in range(15000):
            budget()
            if not transport.is_active():
                return
            STOP.wait(.01)
    finally:
        transport.close()
        if interface.closed_marker:
            interface.closed_marker.touch(exist_ok=False)


def listen(listener, cwd):
    listener.settimeout(.2)
    for _ in range(1024 if os.environ.get("CDX_SSH_PROBE_ONLY") else 256):
        budget()
        try:
            sock, _ = listener.accept()
        except socket.timeout:
            continue
        worker(connection, sock, cwd)


class Client:
    def __init__(self, binary):
        self.process = subprocess.Popen([str(binary), "--mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=subprocess.PIPE, creationflags=subprocess.CREATE_NO_WINDOW)
        PROCESSES.append(self.process)
        self.lines = queue.Queue()
        def read():
            for _ in range(256):
                line = self.process.stdout.readline(2**21)
                if not line:
                    return
                self.lines.put(json.loads(line))
        worker(read)
        self.sequence = 1
        self.send({"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {}})
        self.response()

    def send(self, request):
        self.process.stdin.write((json.dumps(request, ensure_ascii=False) + "\n").encode())
        self.process.stdin.flush()

    def response(self):
        budget()
        return self.lines.get(timeout=min(15, DEADLINE - time.monotonic()))

    def call(self, arguments, cancel=False):
        self.sequence += 1
        self.send({"jsonrpc": "2.0", "id": self.sequence, "method": "tools/call",
                   "params": {"name": "ssh", "arguments": arguments}})
        if cancel:
            time.sleep(.2)
            self.send({"jsonrpc": "2.0", "method": "notifications/cancelled",
                       "params": {"requestId": self.sequence}})
        response = self.response()
        if "error" in response:
            raise AssertionError(response)
        return json.loads(response["result"]["content"][0]["text"])

    def close(self):
        if self.process.poll() is None:
            self.process.stdin.close()
            self.process.wait(timeout=5)
        assert self.process.returncode == 0


def openssh_fixture(driver, binary, cwd, port, pilot, native, sftp=False, rotating_alias=None):
    """Supply the native driver with a temporary Ed25519 identity and isolated trust files."""
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
    global CLIENT_KEY, ROTATING_ALIAS
    identity = Path(cwd, "client key")
    # The build directory can inherit OWNER RIGHTS, which Windows OpenSSH rejects.
    identity.touch(exist_ok=False)
    acl = Path(os.environ["SystemRoot"], "System32", "icacls.exe")
    owner = os.environ["USERDOMAIN"] + "\\" + os.getlogin()
    subprocess.run([str(acl), str(identity), "/inheritance:r", "/grant:r", owner + ":F"],
                   creationflags=subprocess.CREATE_NO_WINDOW, check=True, timeout=5, stdout=subprocess.DEVNULL)
    key = Ed25519PrivateKey.generate()
    identity.write_bytes(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.OpenSSH,
                                           serialization.NoEncryption()))
    CLIENT_KEY = paramiko.Ed25519Key.from_private_key_file(str(identity))
    environment = dict(os.environ)
    if environment.get("CDX_GATE_FIXTURE"):
        environment["CDX_FIXTURE_ALIAS"] = native["credential"]
    if environment.get("CDX_IDENTITY_FIXTURE"):
        agent_key = CLIENT_KEY if environment.get("CDX_ED_FIXTURE") or environment.get("CDX_ED_AGENT") else KEY
        environment["SSH_AUTH_SOCK"] = start_agent(agent_key)
    hosts, empty = Path(cwd, "known hosts"), Path(cwd, "empty hosts")
    host_key = CLIENT_KEY if environment.get("CDX_ED_FIXTURE") else KEY
    row = f"{host_key.get_name()} {host_key.get_base64()}\n"
    address = f"[127.0.0.1]:{port}"
    hosts.write_bytes(f"{address} {row}".encode("ascii"))
    empty.touch()
    target = {"host": "127.0.0.1", "port": port, "user": "fixture", "private_key_path": str(identity)}
    profiles = Path(cwd, "SSH profiles.json")
    entries = {"system": {"target": target, "known_hosts_path": str(hosts)}, "pinned": {"target": native}}
    if not sftp:
        ROTATING_ALIAS = rotating_alias
        store(ROTATING_ALIAS, "fixture", PASSWORD)
        pem = Path(cwd, "rotation.pem")
        KEY.write_private_key_file(str(Path(cwd, "fixture.pem")))
        if environment.get("CDX_IDENTITY_FIXTURE"):
            agent = {"host": "127.0.0.1", "port": port, "user": "fixture", "agent": True}
            agent_pin = hashlib.sha256(agent_key.asbytes()).hexdigest()
            file_target = target if environment.get("CDX_ED_FIXTURE") else dict(target, private_key_path=str(Path(cwd, "fixture.pem")))
            for label, entry in [("exact", address + " " + row), ("hashed", paramiko.HostKeys.hash_host(address) + " " + row),
                                 ("wrong-port", "127.0.0.1 " + row), ("revoked", address + " " + row + "@revoked " + address + " " + row)]:
                trust = Path(cwd, label + ".hosts")
                trust.write_text(entry, encoding="ascii")
                entries[label] = {"backend": "native", "known_hosts_path": str(trust), "target": file_target}
            for label, peer in [("agent", agent), ("selected", dict(agent, agent_key_sha256=agent_pin)),
                                ("missing", dict(agent, agent_key_sha256="0" * 64))]:
                entries[label] = {"backend": "native", "known_hosts_path": str(hosts), "target": peer}
            entries["ed-key"] = {"backend": "native", "known_hosts_path": str(hosts),
                                 "target": {"host": "127.0.0.1", "port": port, "user": "fixture",
                                            "private_key_path": str(identity)}}
        entries.update({
            "rotating": {"target": dict(native, credential=ROTATING_ALIAS)},
            "key": {"target": {**{k: v for k, v in native.items() if k != "credential"},
                               "user": "fixture", "private_key_path": str(pem)}},
            "bad-pin": {"target": dict(native, host_key_sha256="0" * 64)},
            "other-user": {"target": dict(native, user="different")},
            "direct": {"target": native, "proxy": "direct"},
            "jump": {"target": native, "route": "jump", "bastion": native},
            "bad-jump": {"target": native, "route": "jump", "bastion": dict(native, host_key_sha256="0" * 64)},
        })
    profiles.write_text(json.dumps(entries), encoding="utf-8")
    args = [str(driver.resolve()), "--ssh-loopback", str(binary.resolve()), json.dumps(target),
            json.dumps(str(hosts)), json.dumps(str(empty)), json.dumps(str(profiles))]
    if sftp:
        args = [args[0], "--sftp-loopback", args[2], json.dumps(str(profiles))]
    if pilot:
        args.append("--pilot")
    budget()
    SERVER_HASHES.clear()
    process = subprocess.Popen(args, cwd=cwd, creationflags=subprocess.CREATE_NO_WINDOW,
                               env=environment,
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                               text=True, encoding="utf-8", errors="replace")
    PROCESSES.append(process)
    print(f"SSH driver pid={process.pid} parent={os.getpid()} started={time.time()} args={args}", flush=True)
    try:
        child_stdout, child_stderr = process.communicate(
            timeout=min(420 if sftp else 45, DEADLINE - time.monotonic()))
    except subprocess.TimeoutExpired:
        process.kill()
        child_stdout, child_stderr = process.communicate(timeout=3)
        raise RuntimeError("native OpenSSH loopback driver timed out")
    print(child_stdout, end="", flush=True)
    print(child_stderr, end="", file=sys.stderr, flush=True)
    probe_hashes = {}
    for line in child_stdout.splitlines():
        match = re.search(r"Handshake hash sample (\d+): ([0-9a-f]+)", line)
        if not match:
            match = re.search(r"Handshake sample (\d+):.*?hash=([0-9a-f]+)", line)
        if match:
            probe_hashes[int(match.group(1))] = match.group(2)
    print(f"Paramiko exchange hashes={len(SERVER_HASHES)} client failure hashes={len(probe_hashes)}", flush=True)
    for sample, client_hash in sorted(probe_hashes.items()):
        server_hash = SERVER_HASHES[sample - 1] if sample <= len(SERVER_HASHES) else ""
        print(f"Paramiko exchange hash sample {sample} matches client={server_hash == client_hash} "
              f"server_prefix={server_hash[:16]} client_prefix={client_hash[:16]}", flush=True)
    if process.returncode:
        raise RuntimeError("native OpenSSH loopback driver failed")


def start_agent(key):
    """Serve a single ephemeral key on an isolated local Windows test pipe."""
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateNamedPipeW.restype = wintypes.HANDLE
    name = r"\\.\pipe\cdx-fixture-" + uuid.uuid4().hex
    pipe = wintypes.HANDLE(kernel.CreateNamedPipeW(name, 3, 9, 1, 65536, 65536, 0, None))
    if pipe.value == wintypes.HANDLE(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())

    def serve():
        try:
            connected = False
            pending = bytearray()
            count = wintypes.DWORD()
            buf = ctypes.create_string_buffer(8192)
            for _ in range(1600):
                budget()
                if not connected:
                    connected = kernel.ConnectNamedPipe(pipe, None) or ctypes.get_last_error() == 535
                if connected and kernel.ReadFile(pipe, buf, len(buf), ctypes.byref(count), None):
                    pending.extend(buf.raw[:count.value])
                elif connected and ctypes.get_last_error() in (109, 233):
                    kernel.DisconnectNamedPipe(pipe)
                    connected = False
                    pending.clear()
                if len(pending) >= 4:
                    size = int.from_bytes(pending[:4], "big")
                    if size > 32768:
                        return
                    if len(pending) == size + 4:
                        message = paramiko.Message(bytes(pending[4:]))
                        pending.clear()
                        kind = message.get_byte()
                        if kind == b"\x0b":
                            reply = paramiko.Message().add_byte(b"\x0c").add_int(1).add_string(key.asbytes()).add_string("fixture")
                        elif kind == b"\x0d" and message.get_string() == key.asbytes():
                            data, flags = message.get_string(), message.get_int()
                            algorithm = {2: "rsa-sha2-256", 4: "rsa-sha2-512"}.get(flags, key.get_name())
                            signature = key.sign_ssh_data(data, algorithm=algorithm)
                            reply = paramiko.Message().add_byte(b"\x0e").add_string(signature.asbytes())
                        else:
                            return
                        packet = paramiko.Message().add_string(reply.asbytes()).asbytes()
                        if not kernel.WriteFile(pipe, packet, len(packet), ctypes.byref(count), None):
                            return
                if STOP.wait(.01):
                    return
        finally:
            kernel.CloseHandle(pipe)
    worker(serve)
    return name


def xshell_rc4(key, data):
    state = list(range(256))
    j = 0
    for index in range(256):
        j = (j + state[index] + key[index % len(key)]) & 255
        state[index], state[j] = state[j], state[index]
    x = y = 0
    output = bytearray()
    for value in data:
        x = (x + 1) & 255
        y = (y + state[x]) & 255
        state[x], state[y] = state[y], state[x]
        output.append(value ^ state[(state[x] + state[y]) & 255])
    return bytes(output)


def xshell_password_cipher(password):
    username = os.environ.get("USERNAME") or "fixture-user"
    whoami = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32" / "whoami.exe"
    output = subprocess.check_output([str(whoami), "/user"], creationflags=subprocess.CREATE_NO_WINDOW,
                                     text=True, encoding="utf-8", errors="replace")
    sid = re.search(r"S-\d-\d+(?:-\d+)+", output)
    if not sid:
        raise RuntimeError("current Windows SID not found")
    plain = password.encode("utf-8")
    key = hashlib.sha256((username + sid.group(0)).encode("utf-8")).digest()
    return base64.b64encode(xshell_rc4(key, plain) + hashlib.sha256(plain).digest()).decode("ascii")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=Path)
    parser.add_argument("--openssh-driver", type=Path)
    parser.add_argument("--pilot", action="store_true")
    options = parser.parse_args()
    results = []
    aliases = ["cordonix-ssh-fixture-" + uuid.uuid4().hex + suffix for suffix in ("", "-wrong", "-root")]
    listener = socket.socket()
    listener.bind(("127.0.0.1", 0))
    listener.listen(16)
    port = listener.getsockname()[1]
    client = None
    def check(name, condition, value=None):
        results.append({"name": name, "passed": bool(condition)})
        print(("PASS " if condition else "FAIL ") + name, flush=True)
        if not condition:
            raise AssertionError(name + ": " + repr(value))
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "build",
                                     prefix="cordonix-ssh-fixture-") as cwd:
        try:
            global CLIENT_KEY
            store(aliases[0], "fixture", PASSWORD)
            store(aliases[1], "fixture", "wrong-secret")
            store(aliases[2], "root", PASSWORD)
            worker(listen, listener, cwd)
            client = Client(options.binary.resolve())
            endpoint = {"host": "127.0.0.1", "port": port, "credential": aliases[0]}
            probe = client.call({"target": endpoint})
            check("native SSH probe observes the actual server key before authentication",
                  probe["status"] == "completed" and probe["host_key_sha256"] == FINGERPRINT and not EVENTS, probe)
            target = dict(endpoint, host_key_sha256=FINGERPRINT)
            xshell_root = Path(cwd) / "Xshell Sessions"
            xshell_root.mkdir()
            xshell_file = xshell_root / "fixture.xsh"
            xshell_file.write_text("[CONNECTION]\nHost=127.0.0.1\nPort=2222\nProtocol=SSH\n[AUTHENTICATION]\nUserName=fixture\nMethod=Password\nPassword=opaque-encrypted-value\nSavePassword=1\n", encoding="utf-8")
            result = client.call({"action": "xshell_scan", "xshell_root_path": str(xshell_root), "xshell_max_entries": 10000})
            check("xshell_scan returns bounded session metadata without password material",
                  result["status"] == "completed" and result["count"] == 1 and
                  result["sessions"][0]["host"] == "127.0.0.1" and result["sessions"][0]["port"] == 2222 and
                  result["sessions"][0]["user"] == "fixture" and result["sessions"][0]["auth_method"] == "Password" and
                  result["sessions"][0]["password_status"] == "stored_in_xshell" and
                  "opaque-encrypted-value" not in json.dumps(result), result)
            native_xshell = xshell_root / "native-login.xsh"
            native_cipher = xshell_password_cipher(PASSWORD)
            native_xshell.write_text("[SessionInfo]\nVersion=7.0\n[CONNECTION]\nHost=127.0.0.1\nPort=" + str(port) + "\nProtocol=SSH\n[CONNECTION:AUTHENTICATION]\nUserName=fixture\nMethod=Password\nPassword=" + native_cipher + "\nSavePassword=1\n", encoding="utf-8")
            result = client.call({"action": "xshell_connect", "xshell_session_path": str(native_xshell), "xshell_host_key_sha256": FINGERPRINT})
            check("xshell_connect uses the saved Xshell password in native Cordonix SSH",
                  result["status"] == "completed" and result["target_authenticated"] and result["target_ssh_verified"] and
                  result["remote_outcome"] == "known" and PASSWORD not in json.dumps(result) and any(e[0] == "auth" for e in EVENTS), result)
            result = client.call({"action": "xshell_connect", "xshell_session_path": str(Path(cwd) / "missing.xsh"), "xshell_host_key_sha256": FINGERPRINT})
            check("xshell_connect refuses a missing session before native login",
                  result["status"] == "not_found" and result["remote_outcome"] == "not_run", result)
            bootstrap_private = Path(cwd) / "bootstrap-key.pem"
            bootstrap_public = Path(cwd) / "bootstrap-key.pub"
            CLIENT_KEY = paramiko.RSAKey.generate(2048)
            CLIENT_KEY.write_private_key_file(str(bootstrap_private))
            bootstrap_public.write_text(f"{CLIENT_KEY.get_name()} {CLIENT_KEY.get_base64()}\n", encoding="ascii")
            bootstrap_target = dict(target, private_key_path=str(bootstrap_private))
            result = client.call({"action": "bootstrap_key", "target": bootstrap_target,
                                  "public_key_path": str(bootstrap_public)})
            check("bootstrap_key installs a public key and verifies an independent key login",
                  result["status"] == "completed" and result["key_installed"] and result["key_auth_verified"] and
                  result["target_authenticated"] and result["remote_outcome"] == "known", result)
            result = client.call({"action": "diagnose", "target": target})
            check("diagnose reports one bounded authenticated connection check",
                  result["status"] == "completed" and result["target_authenticated"] and
                  result["remote_outcome"] == "known" and result["stdout"] == "CDX_KEY_AUTH_OK\n", result)
            script = "printf '%s\\n' 'two words' '中文' '$(literal)' 'a\"b'; printf 'err\\n' >&2; exit 7\n"
            direct = {"action": "execute", "target": target, "script": script}
            result = client.call(direct)
            check("native password authentication, literal script, Unicode, stderr and real exit status",
                  result["status"] == "failed" and result["exit_code"] == 7 and result["stdout"] == 'two words\n中文\n$(literal)\na"b\n'
                  and result["stderr"] == "err\n" and result["remote_outcome"] == "known" and result["target_ssh_verified"] and result["cleanup_complete"], result)
            check("remote script bytes arrive unchanged", ("script", script.encode()) in EVENTS)
            if not options.pilot:
                before = len([e for e in EVENTS if e[0] == "auth"])
                result = client.call(dict(direct, target=dict(target, host_key_sha256="0" * 64)))
                check("host-key mismatch stops before authentication or command dispatch",
                      result["status"] == "host_key_mismatch" and result["remote_outcome"] == "not_run" and
                      len([e for e in EVENTS if e[0] == "auth"]) == before, result)
                result = client.call(dict(direct, target=dict(endpoint)))
                check("execute requires a pinned host key", result["status"] == "host_key_required" and not result["remote_command_started"], result)
                result = client.call(dict(direct, target=dict(target, credential=aliases[1])))
                check("authentication failure is explicit", result["status"] == "authentication_failed" and result["remote_outcome"] == "not_run", result)
                result = client.call(dict(direct, target=dict(target, credential="missing-" + uuid.uuid4().hex)))
                check("missing credential is explicit", result["status"] == "credential_error", result)
                key_path = Path(cwd) / "中文 key.pem"
                KEY.write_private_key_file(str(key_path))
                result = client.call(dict(direct, target={"host": "127.0.0.1", "port": port, "user": "fixture",
                                                         "host_key_sha256": FINGERPRINT, "private_key_path": str(key_path)}))
                check("native CNG key authentication reads a Unicode private-key path", result["exit_code"] == 7 and result["status"] == "failed", result)
                result = client.call(dict(direct, route="jump", bastion=target))
                check("native SSH direct-tcpip carries an independently authenticated second SSH session",
                      result["exit_code"] == 7 and result["host_key_sha256"] == FINGERPRINT and
                      result["bastion_host_key_sha256"] == FINGERPRINT and any(e[0] == "forward" for e in EVENTS), result)
                result = client.call(dict(direct, route="jump", bastion=dict(target, host_key_sha256="1" * 64)))
                check("jump rejects a changed bastion key", result["status"] == "host_key_mismatch" and result["remote_outcome"] == "not_run", result)
                interaction = {"ready_prompt": "menu> ", "selection_prefix": ":",
                               "selection": "connect {user}@{host}:{port}", "shell_prompt": "fixture@asset$ "}
                interactive = dict(direct, route="interactive", bastion=target,
                                   target=dict(endpoint, port=2222), interaction=interaction)
                result = client.call(interactive)
                check("generic PTY menu selects the exact IP/user/port with no product binding",
                      result["exit_code"] == 7 and result["combined_output"] and not result["target_ssh_verified"] and
                      ("selection", ":connect fixture@127.0.0.1:2222") in EVENTS and PASSWORD not in json.dumps(result), result)
                result = client.call(dict(interactive, interaction=dict(interaction, su_credential=aliases[2], root_prompt="root@asset# ")))
                check("generic interactive root elevation uses its separate credential", result["exit_code"] == 7, result)
                result = client.call(dict(direct, script="printf should-not-run\n", require_root=True))
                check("root guard verifies the UID before user code", result["exit_code"] == 77 and "should-not-run" not in result["stdout"], result)
                result = client.call(dict(direct, script="printf '\\377'\n"))
                check("decoding failure preserves raw bytes and independent remote outcome",
                      result["status"] == "encoding_error" and result["transport_status"] == "completed" and
                      base64.b64decode(result["stdout_base64"]) == b"\xff" and result["remote_outcome"] == "known", result)
                result = client.call(dict(direct, script="printf '\\304\\343\\272\\303'\n", output_encoding="cp936"))
                check("explicit CP936 remote output decodes without loss", result["status"] == "completed" and result["stdout"] == "你好", result)
                result = client.call(dict(direct, script="printf '12345678901234567890'\n", output_limit_bytes=8))
                check("output limit retains unknown remote outcome", result["status"] == "output_limit" and result["remote_outcome"] == "unknown" and len(result["stdout"]) <= 8, result)
                result = client.call(dict(direct, script="yes x | head -c 131072\n", output_limit_bytes=131072, timeout_ms=10000))
                check("long SSH stdout drains in chunks and returns", result["status"] == "completed" and result["remote_outcome"] == "known" and len(result["stdout"]) == 131072, result)
                result = client.call(dict(direct, script="yes x | head -c 300000\n", output_limit_bytes=300000, timeout_ms=10000))
                check("SSH capture accepts output above the former 256 KiB limit", result["status"] == "completed" and result["remote_outcome"] == "known" and len(result["stdout"]) == 300000, result)
                result = client.call(dict(direct, script="sleep 1\nprintf late\n", timeout_ms=500))
                check("timeout closes local resources and retains unknown remote outcome", result["status"] == "timed_out" and result["remote_outcome"] == "unknown" and result["cleanup_complete"], result)
                result = client.call(dict(direct, script="sleep 1\nprintf late\n"), cancel=True)
                check("MCP cancellation reaches native SSH", result["status"] == "cancelled" and result["remote_outcome"] == "unknown" and result["cleanup_complete"], result)
                for name, arguments in [
                    ("code-shaped host", dict(direct, target=dict(target, host="$(hostname)"))),
                    ("invalid port", dict(direct, target=dict(target, port=0))),
                    ("plaintext password", dict(direct, target=dict(target, password="not-allowed"))),
                    ("multiline selection", dict(interactive, interaction=dict(interaction, selection="connect {host}\necho unexpected"))),
                    ("missing target placeholder", dict(interactive, interaction=dict(interaction, selection="1"))),
                    ("oversized PTY line", dict(interactive, script="x" * 2049)),
                    ("local key for interactive asset", dict(interactive, target=dict(endpoint, credential="", private_key_path=str(key_path), user="fixture"))),
                    ("unenforceable interactive asset key pin", dict(interactive, target=dict(endpoint, host_key_sha256=FINGERPRINT))),
                ]:
                    budget()
                    result = client.call(arguments)
                    check("validation rejects " + name, result["status"] == "validation_error" and result["remote_outcome"] == "not_run", result)
            client.close()
            check("MCP session shuts down cleanly", client.process.returncode == 0)
            if options.openssh_driver:
                openssh_fixture(options.openssh_driver, options.binary, cwd, port, options.pilot, target, rotating_alias=aliases[1])
        finally:
            STOP.set()
            listener.close()
            for transport in TRANSPORTS[:128]:
                transport.close()
            for process in PROCESSES[:128]:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=3)
            cleanup_deadline = time.monotonic() + 5
            for _ in range(100):
                if not any(t.is_alive() for t in THREADS) or time.monotonic() >= cleanup_deadline:
                    break
                for thread in THREADS[:256]:
                    thread.join(timeout=.01)
            for alias in aliases:
                if not VAULT.CredDeleteW(alias, 1, 0) and ctypes.get_last_error() != 1168:
                    raise ctypes.WinError(ctypes.get_last_error())
            print(json.dumps({"checks": len(results), "passed": sum(r["passed"] for r in results),
                              "processes_reaped": all(p.poll() is not None for p in PROCESSES),
                              "fixture_threads_stopped": all(not t.is_alive() for t in THREADS)}, ensure_ascii=False), flush=True)
            if any(t.is_alive() for t in THREADS) or any(p.poll() is None for p in PROCESSES):
                raise RuntimeError("SSH fixture cleanup incomplete")


if __name__ == "__main__":
    main()
