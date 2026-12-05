import http.server
import socketserver
import threading
import hashlib
import time
import sys
import re

PORT = 18080

# Generate 10 MB deterministic payload
PAYLOAD_10MB = bytes((i % 256) for i in range(10 * 1024 * 1024))
PAYLOAD_10MB_SHA256 = hashlib.sha256(PAYLOAD_10MB).hexdigest()

# Generate 1 MB deterministic payload
PAYLOAD_1MB = bytes(((i * 7) % 256) for i in range(1024 * 1024))
PAYLOAD_1MB_SHA256 = hashlib.sha256(PAYLOAD_1MB).hexdigest()

rate_limit_hits = 0
server_503_hits = 0
flaky_seg_hits = 0
flaky_lock = threading.Lock()

class DopeMockHttpHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        # Silent logging for tests
        pass

    def do_HEAD(self):
        self.handle_request(is_head=True)

    def do_GET(self):
        self.handle_request(is_head=False)

    def handle_request(self, is_head=False):
        global rate_limit_hits, server_503_hits, flaky_seg_hits
        path = self.path

        if path.startswith("/sha256/10mb"):
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.end_headers()
            if not is_head:
                self.wfile.write(PAYLOAD_10MB_SHA256.encode())
            return

        elif path.startswith("/auth_401"):
            self.send_response(401)
            self.send_header("Content-Type", "text/plain")
            self.send_header("WWW-Authenticate", 'Basic realm="DOPE Realm"')
            self.end_headers()
            if not is_head:
                self.wfile.write(b"Unauthorized: Credentials required")
            return

        elif path.startswith("/forbidden_403"):
            self.send_response(403)
            self.send_header("Content-Type", "text/plain")
            self.end_headers()
            if not is_head:
                self.wfile.write(b"Forbidden: Access denied")
            return

        elif path.startswith("/not_found_404"):
            self.send_response(404)
            self.send_header("Content-Type", "text/plain")
            self.end_headers()
            if not is_head:
                self.wfile.write(b"Not Found")
            return

        elif path.startswith("/range_416"):
            self.send_response(416)
            self.send_header("Content-Range", "bytes */10485760")
            self.end_headers()
            return

        elif path.startswith("/server_error_500"):
            self.send_response(500)
            self.send_header("Content-Type", "text/plain")
            self.end_headers()
            if not is_head:
                self.wfile.write(b"Internal Server Error")
            return

        elif path.startswith("/server_error_503"):
            server_503_hits += 1
            if server_503_hits <= 2:
                self.send_response(503)
                self.send_header("Content-Type", "text/plain")
                self.send_header("Retry-After", "1")
                self.end_headers()
                if not is_head:
                    self.wfile.write(b"Service Unavailable")
                return
            path = "/multi_segment"

        elif path.startswith("/invalid_content_range"):
            self.send_response(206)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Range", "bytes 500-100/1000") # start > end
            self.send_header("Content-Length", "1")
            self.end_headers()
            if not is_head:
                self.wfile.write(b"X")
            return

        elif path.startswith("/single_stream"):
            # Server that ignores Range headers and returns 200 OK
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(PAYLOAD_1MB)))
            self.send_header("Accept-Ranges", "none")
            self.send_header("ETag", '"single-stream-v1"')
            self.end_headers()
            if not is_head:
                self.wfile.write(PAYLOAD_1MB)
            return

        elif path.startswith("/no_content_length"):
            # Chunked stream without Content-Length
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            if not is_head:
                chunk = PAYLOAD_1MB[:65536]
                self.wfile.write(f"{len(chunk):X}\r\n".encode() + chunk + b"\r\n0\r\n\r\n")
            return

        elif path.startswith("/redirect"):
            # HTTP 302 Redirect
            self.send_response(302)
            self.send_header("Location", f"http://127.0.0.1:{PORT}/multi_segment")
            self.end_headers()
            return

        elif path.startswith("/broken_302"):
            # Unresolved HTTP 302 with no Location (simulates transient CDN / filehost redirect glitch)
            self.send_response(302)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", "18")
            self.end_headers()
            if not is_head:
                self.wfile.write(b"<html>302</html>\r\n")
            return

        elif path.startswith("/expired_html"):
            # Expired download link returning 200 OK HTML error page instead of binary file
            body = b"<!DOCTYPE html><html><body><h1>Download link expired</h1></body></html>"
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            if not is_head:
                self.wfile.write(body)
            return

        elif path.startswith("/rate_limit"):
            rate_limit_hits += 1
            if rate_limit_hits <= 2:
                self.send_response(429)
                self.send_header("Content-Type", "text/plain")
                self.send_header("Retry-After", "1")
                self.end_headers()
                if not is_head:
                    self.wfile.write(b"Too Many Requests")
                return
            path = "/multi_segment"

        elif path.startswith("/flaky_segment"):
            range_hdr = self.headers.get("Range", "")
            # Only inject 503 on real segment downloads (not the 0-0 capability probe)
            if range_hdr and range_hdr != "bytes=0-0" and not is_head:
                with flaky_lock:
                    flaky_seg_hits += 1
                    hit = flaky_seg_hits
                if hit <= 2:
                    self.send_response(503)
                    self.send_header("Content-Type", "text/plain")
                    self.end_headers()
                    self.wfile.write(b"Transient segment error")
                    return
            path = "/multi_segment"

        elif path.startswith("/refreshed_token"):
            path = "/multi_segment"

        if path.startswith("/changed_etag"):
            payload = PAYLOAD_1MB
            etag = '"etag-version-2"'
        else:
            payload = PAYLOAD_10MB
            etag = '"dope-etag-v1"'

        is_throttled = path.startswith("/throttled_resume") or path.startswith("/throttled_recovery")
        is_slow_first = path.startswith("/slow_first_segment")

        # Check Range header
        range_header = self.headers.get("Range")
        if range_header:
            m = re.match(r"bytes=(\d+)-(\d*)", range_header)
            if m:
                start = int(m.group(1))
                end = int(m.group(2)) if m.group(2) else len(payload) - 1

                if start >= len(payload):
                    self.send_response(416)
                    self.send_header("Content-Range", f"bytes */{len(payload)}")
                    self.end_headers()
                    return

                end = min(end, len(payload) - 1)
                content_len = end - start + 1

                self.send_response(206)
                self.send_header("Content-Type", "application/octet-stream")
                self.send_header("Content-Range", f"bytes {start}-{end}/{len(payload)}")
                self.send_header("Content-Length", str(content_len))
                self.send_header("Accept-Ranges", "bytes")
                self.send_header("ETag", etag)
                self.end_headers()

                if not is_head:
                    data = payload[start:end+1]
                    if is_throttled or (is_slow_first and start == 0):
                        chunk_sz = 32768
                        sleep_s = 0.015 if (is_slow_first and start == 0) else 0.005
                        for idx in range(0, len(data), chunk_sz):
                            try:
                                self.wfile.write(data[idx:idx+chunk_sz])
                                time.sleep(sleep_s)
                            except:
                                break
                    else:
                        self.wfile.write(data)
                return

        # Full response if no Range header
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("ETag", etag)
        self.end_headers()
        if not is_head:
            self.wfile.write(payload)

class ThreadedTCPServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True

def run_server():
    server = ThreadedTCPServer(("127.0.0.1", PORT), DopeMockHttpHandler)
    server.serve_forever()

if __name__ == "__main__":
    t = threading.Thread(target=run_server, daemon=True)
    t.start()
    print(f"DOPE Mock HTTP Server listening on port {PORT}...")
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        sys.exit(0)
