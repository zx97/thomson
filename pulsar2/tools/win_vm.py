#!/usr/bin/env python3
"""Drive the Windows VM through QEMU guest-agent: run commands and copy files.

Uses `virsh qemu-agent-command` so no network service, share or credentials
are required inside the guest.
"""
import base64
import json
import subprocess
import sys

DOMAIN = "qemu-hermes-w10"


def agent(command, **arguments):
    payload = {"execute": command}
    if arguments:
        payload["arguments"] = arguments
    out = subprocess.run(
        ["virsh", "qemu-agent-command", DOMAIN, json.dumps(payload)],
        capture_output=True, text=True, check=False)
    if out.returncode != 0:
        raise SystemExit(f"agent error: {out.stdout.strip()} {out.stderr.strip()}")
    reply = json.loads(out.stdout)
    if "error" in reply:
        raise SystemExit(f"guest error: {reply['error']}")
    return reply.get("return", {})


def run(args, timeout=120):
    """Run a command in the guest and return (exitcode, stdout, stderr)."""
    handle = agent("guest-exec", path=args[0], arg=args[1:],
                   **{"capture-output": True})["pid"]
    for _ in range(timeout * 10):
        status = agent("guest-exec-status", pid=handle)
        if status.get("exited"):
            out = base64.b64decode(status.get("out-data", "")).decode(
                "utf-8", "replace")
            err = base64.b64decode(status.get("err-data", "")).decode(
                "utf-8", "replace")
            return status.get("exitcode", 0), out, err
        subprocess.run(["sleep", "0.1"], check=False)
    raise SystemExit("timeout waiting for guest command")


def put(local_path, guest_path):
    data = open(local_path, "rb").read()
    handle = agent("guest-file-open", path=guest_path, mode="wb")
    try:
        # virsh takes the payload as one argv element: keep each chunk small
        # enough that the base64 text stays under the 128 KB per-argument cap.
        chunk = 64 * 1024
        for start in range(0, len(data), chunk):
            agent("guest-file-write",
                  **{"handle": handle,
                     "buf-b64": base64.b64encode(
                         data[start:start + chunk]).decode()})
    finally:
        agent("guest-file-close", handle=handle)
    return len(data)


def get(guest_path):
    handle = agent("guest-file-open", path=guest_path, mode="rb")
    parts = []
    try:
        while True:
            chunk = agent("guest-file-read", **{"handle": handle,
                                                "count": 256 * 1024})
            parts.append(base64.b64decode(chunk.get("buf-b64", "")))
            if chunk.get("eof"):
                break
    finally:
        agent("guest-file-close", handle=handle)
    return b"".join(parts)


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "run":
        code, out, err = run(sys.argv[2:])
        sys.stdout.write(out)
        sys.stderr.write(err)
        sys.exit(code)
    elif cmd == "put":
        print(put(sys.argv[2], sys.argv[3]))
    elif cmd == "get":
        sys.stdout.buffer.write(get(sys.argv[2]))
    else:
        raise SystemExit("usage: run|put|get")
