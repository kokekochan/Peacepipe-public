"""Send one command on the private daemon socket and ignore pushed events."""
import json
import socket
import sys


def request(path, method, params):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
        sock.settimeout(3)
        sock.connect(str(path))
        sock.sendall((json.dumps({"id": 99, "method": method, "params": params}) + "\n").encode())
        with sock.makefile("rb") as stream:
            for line in stream:
                message = json.loads(line)
                if message.get("id") != 99:
                    continue
                if not message.get("ok"):
                    raise RuntimeError(message.get("error", "IPC failed"))
                return message
    raise RuntimeError("Daemon closed the connection")


if __name__ == "__main__":
    request(sys.argv[1], sys.argv[2], json.loads(sys.argv[3]))
