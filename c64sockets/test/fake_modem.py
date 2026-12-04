# Stand-in Wi-Fi modem for VICE: understands enough AT commands to dial a TCP
# server. VICE connects its emulated serial port to this program.
#
#   python3 fake_modem.py 1200
#   x64sc -userportdevice 2 -rsuserdev 0 -rsuserbaud 1200 \
#         -rsdev1 127.0.0.1:25232 -autostartprgmode 1 program.prg
import select
import socket
import sys
import time

# Speed to imitate; must match -rsuserbaud and NET_MODEM_BAUD
BAUD = int(sys.argv[1]) if len(sys.argv) > 1 else 1200


def log(*args):
    print(*args, flush=True)


def session(serial):
    remote = None
    line = b""
    last_input = 0.0
    while True:
        sources = [serial] + ([remote] if remote else [])
        for source in select.select(sources, [], [])[0]:
            data = source.recv(256)
            if source is serial:
                if not data:
                    return
                if remote:
                    quiet = time.monotonic() - last_input > 0.8
                    last_input = time.monotonic()
                    if data.startswith(b"+") and quiet:   # escape: end the call
                        remote.close()
                        remote = None
                        line = b""
                        log("hung up")
                        serial.sendall(b"\r\nOK\r\n")
                    else:
                        remote.sendall(data)
                    continue
                line += data
                while b"\r" in line:
                    command, line = line.split(b"\r", 1)
                    command = command.strip(b"+ \n").decode("ascii", "replace")
                    log("command:", command)
                    if command.upper().startswith("ATDT"):
                        host, _, port = command[4:].strip().rpartition(":")
                        try:
                            remote = socket.create_connection((host, int(port)), 5)
                            serial.sendall(b"\r\nCONNECT\r\n")
                        except (OSError, ValueError):
                            serial.sendall(b"\r\nNO CARRIER\r\n")
                    else:
                        serial.sendall(b"\r\nOK\r\n")
            elif not data:
                remote.close()
                remote = None
                serial.sendall(b"\r\nNO CARRIER\r\n")
            else:
                for i in range(0, len(data), 16):         # no faster than BAUD
                    serial.sendall(data[i:i + 16])
                    time.sleep(16 / (BAUD / 11))


server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(("127.0.0.1", 25232))
server.listen()
log("fake modem on 127.0.0.1:25232")
while True:
    connection, _ = server.accept()
    with connection:
        try:
            session(connection)
        except OSError as error:
            log("session ended:", error)
