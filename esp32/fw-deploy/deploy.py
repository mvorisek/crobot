def connectToNetworkEmulator():
    import network
    import time
    import urequests
    import socket

    # Initialize Wi-Fi in station mode
    sta_if = network.WLAN(network.STA_IF)

    # softreset handling https://share.google/aimode/T7P9fsOSGdKauWE0k

    # Activate the interface
    sta_if.active(True)

    # Connect to your wireless network
    # https://github.com/espressif/esp-emulator/blob/v0.51.0/README.md?plain=1#L377
    ssid = 'myssid'
    password = 'mypassword'

    if not sta_if.isconnected():
        print('Connecting to network...')
        sta_if.connect(ssid, password)

        # Wait until connected
        while not sta_if.isconnected():
            # with timeout https://share.google/aimode/T7P9fsOSGdKauWE0k
            time.sleep(0.1)

    print('Connected!')
    print('Network configuration:', sta_if.ifconfig())

    print(socket.getaddrinfo('www.google.com', 80))
    print()

connectToNetworkEmulator()













import esp32
import io
import sys
import gc
import micropython

class Debug:
    def __init__(self):
        self.apiBaseUrl = "https://esp32.rostiapp.cz/main.php"

    def formatException(self, e):
        buf = io.StringIO()
        sys.print_exception(e, buf)
        return buf.getvalue()

    def getFreeMemory(self) -> dict[str, int]:
        lastIdfHeapInfo = None
        lastGcTotal = None
        lastSameCount = 0
        while True:
            gc.collect()
            idfHeapInfo = esp32.idf_heap_info(esp32.HEAP_DATA)
            gcAlloc = gc.mem_alloc()
            # https://github.com/micropython/micropython/blob/v1.29.0/py/modgc.c#L69
            gcFreeWithMaxNewSplit = gc.mem_free()
            idfLargestFreeBlock = max(v[2] for v in idfHeapInfo)
            gcFree = gcFreeWithMaxNewSplit - idfLargestFreeBlock
            gcTotal = gcAlloc + gcFree

            if idfHeapInfo != lastIdfHeapInfo or gcTotal != lastGcTotal:
                lastIdfHeapInfo = idfHeapInfo
                lastGcTotal = gcTotal
                lastSameCount = 0
            else:
                lastSameCount += 1

                if lastSameCount >= 2:
                    return {
                        "idfAlloc": sum(v[0] - v[1] for v in idfHeapInfo) - (gcAlloc + gcFree),
                        "idfFree": sum(v[1] for v in idfHeapInfo),
                        "idfFreeLargestBlock": idfLargestFreeBlock,
                        "idfFreeAlltimeMin": sum(v[3] for v in idfHeapInfo),
                        "gcAlloc": gcAlloc,
                        "gcFree": gcFree,
                    }

    def dumpFreeMemory(self) -> None:
        data = self.getFreeMemory()

        print(f"# idf_alloc: {data["idfAlloc"]}, idf_free: {data["idfFree"]}, idf_free_largest_block: {data["idfFreeLargestBlock"]}, idf_free_alltime_min: {data["idfFreeAlltimeMin"]}")
        print(f"# gc_alloc: {data["gcAlloc"]}, gc_free: {data["gcFree"]}")
        # micropython.mem_info()

d = Debug()










# from https://raw.githubusercontent.com/micropython/micropython-lib/refs/tags/v1.29.0/python-ecosys/requests/requests/__init__.py
import socket

class BodyStream:
    def __init__(self, sock, remaining):
        self._sock = sock
        self._chunk = remaining < 0
        self._remaining = remaining

    def read(self, n=-1):
        buf = bytearray(n if n >= 0 else 256)
        if n >= 0:
            got = self.readinto(buf)
            return buf[:got] if got else b""
        result = b""
        while True:
            got = self.readinto(buf)
            if not got:
                return result
            result += buf[:got]

    def readinto(self, buf):
        s = self._sock
        if self._remaining <= 0:
            if self._remaining == 0:
                return 0
            self._remaining = int(s.readline().split(b";")[0], 16)
            if self._remaining == 0:
                while True:
                    l = s.readline()
                    if not l or l == b"\r\n":
                        return 0
        if len(buf) > self._remaining:
            buf = memoryview(buf)[: self._remaining]
        got = s.readinto(buf)
        if not got:
            raise ValueError("Connection closed before body complete")
        self._remaining -= got
        if self._remaining == 0 and self._chunk:
            s.readline()
            self._remaining = -1
        return got

    def close(self):
        self._sock.close()


class Response:
    def __init__(self, f):
        self.raw = f
        self.encoding = "utf-8"
        self._cached = None

    def close(self):
        if self.raw:
            self.raw.close()
            self.raw = None
        self._cached = None

    @property
    def content(self):
        if self._cached is None:
            try:
                self._cached = self.raw.read()
            finally:
                self.raw.close()
                self.raw = None
        return self._cached

    @property
    def text(self):
        return str(self.content, self.encoding)

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.close()


def request(
    method,
    url,
    headers=None,
    timeout=None,
    parse_headers=True,
):
    if headers is None:
        headers = {}
    else:
        headers = headers.copy()

    proto, dummy, host, path = url.split("/", 3)
    if proto == "http:":
        port = 80
    elif proto == "https:":
        import tls

        port = 443
    else:
        raise ValueError("Unsupported protocol: " + proto)

    if "?" in host:
        host, _path = host.split("?", 1)
        path = "?" + _path + path

    ai = socket.getaddrinfo(host, port, 0, socket.SOCK_STREAM)
    ai = ai[0]

    resp_d = None
    if parse_headers is not False:
        resp_d = {}

    s = socket.socket(ai[0], socket.SOCK_STREAM, ai[2])

    if timeout is not None:
        s.settimeout(timeout)

    try:
        s.connect(ai[-1])
        if proto == "https:":
            context = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
            context.verify_mode = tls.CERT_NONE
            s = context.wrap_socket(s, server_hostname=host)
        s.write(b"%s /%s HTTP/1.1\r\n" % (method, path))

        if "Host" not in headers:
            headers["Host"] = host

        if "Connection" not in headers:
            headers["Connection"] = "close"

        # Iterate over keys to avoid tuple alloc
        for k in headers:
            s.write(k)
            s.write(b": ")
            s.write(headers[k])
            s.write(b"\r\n")

        s.write(b"\r\n")

        l = s.readline()
        print(l)
        l = l.split(None, 2)
        if len(l) < 2:
            # Invalid response
            raise ValueError("HTTP error: BadStatusLine:\n%s" % l)
        status = int(l[1])
        reason = ""
        if len(l) > 2:
            reason = l[2].rstrip()
        remaining = None
        chunked = False
        while True:
            l = s.readline()
            if not l or l == b"\r\n":
                break
            #print(l)
            lowerl = l.lower()
            if lowerl.startswith(b"transfer-encoding:"):
                if b"chunked" in l:
                    chunked = True
            elif lowerl.startswith(b"location:") and not 200 <= status <= 299:
                raise NotImplementedError("Redirect %d not yet supported" % status)
            if parse_headers is False:
                pass
            elif parse_headers is True:
                l = str(l, "utf-8")
                k, v = l.split(":", 1)
                v = v.strip()
                resp_d[k] = v
                if lowerl.startswith(b"content-length:"):
                    remaining = int(v)
            else:
                parse_headers(l, resp_d)
    except OSError:
        s.close()
        raise

    else:
        if chunked:
            resp = Response(BodyStream(s, -1))
        elif remaining is not None:
            resp = Response(BodyStream(s, remaining))
        else:
            resp = Response(s)
        resp.status_code = status
        resp.reason = reason
        if resp_d is not None:
            resp.headers = resp_d
        return resp








import binascii
import os

def downloadScript():
    rnd = binascii.hexlify(os.urandom(16)).decode()
    with request("GET", d.apiBaseUrl + '?action=get_latest_script&rnd=' + rnd, timeout=1) as resp:
        return resp.text

i = -1
while True:
    print("")
    i += 1
    #print(esp32.idf_task_info())
    d.dumpFreeMemory()
    try:
        res = downloadScript()
    except BaseException as e:
        print("\n* Unhandled exception:")
        print(d.formatException(e))
        print(str(e))
        print("*")
