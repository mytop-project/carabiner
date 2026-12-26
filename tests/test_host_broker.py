"""Exercise the real SCM_RIGHTS receiver's fail-closed admission."""
import array
import os
import socket
import subprocess
import sys
import tempfile

helper = sys.argv[1]
with tempfile.TemporaryDirectory() as root:
    for scenario in ("wrong-pid", "wrong-uid", "no-fd", "two-fds", "datagram"):
        path = os.path.join(root, scenario)
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as broker:
            broker.bind(path)
            broker.listen()
            broker.settimeout(5)
            pid = os.getpid() + (scenario == "wrong-pid")
            uid = os.getuid() + (scenario == "wrong-uid")
            proc = subprocess.Popen([helper, path, str(uid), str(pid)], stderr=subprocess.PIPE)
            try:
                with broker.accept()[0] as connection:
                    if scenario == "no-fd":
                        connection.sendall(b"W")
                    elif scenario in ("two-fds", "datagram"):
                        kind = socket.SOCK_DGRAM if scenario == "datagram" else socket.SOCK_STREAM
                        with socket.socketpair(socket.AF_UNIX, kind)[0] as invalid:
                            # Retain an independent connected stream for the extra FD case.
                            with socket.socketpair()[0] as extra:
                                fds = [invalid.fileno()]
                                if scenario == "two-fds":
                                    fds.append(extra.fileno())
                                connection.sendmsg([b"W"], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i",fds))])
                _, err = proc.communicate(timeout=5)
                assert proc.returncode == 1, (scenario, proc.returncode, err)
                expected = b"Unexpected host broker identity" if scenario.startswith("wrong-") else b"Missing connected host descriptor"
                assert expected in err, (scenario, err)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait()
print("host broker rejects wrong identity, missing/extra descriptor and wrong socket type")
