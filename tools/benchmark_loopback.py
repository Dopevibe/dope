"""
Reproducible Local Loopback Benchmark for DOPE Download Manager.

Measures pure engine & protocol efficiency on 127.0.0.1 with zero internet jitter:
  1. Per-connection rate-capped server (16 MB @ 1.5 MB/s/conn + 25ms RTT):
       Single-Connection Baseline (1 socket) vs DOPE Multi-Connection Engine (16 sockets)
     + optional IDM CLI check if IDMan.exe completes headlessly without modal popup.
  2. HTTP 200 Full-Body Instant-Abort Probe Latency:
       Measures exact millisecond response before workers launch.
  3. Uncapped Local Multi-Socket Throughput + Bit-Exact SHA-256 Verification (32 MB).
"""

import hashlib
import http.server
import json
import os
import shutil
import socketserver
import subprocess
import tempfile
import threading
import time
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOPE_BENCH = os.path.join(ROOT, "build", "dope_bench.exe" if os.name == "nt" else "dope_bench")
IDM_EXE = r"C:\Program Files (x86)\Internet Download Manager\IDMan.exe"
OUT_JSON = os.path.join(ROOT, "build", "benchmark_results.json")

PAYLOAD_16M = (b"DOPE_BENCH_BLOCK_1234567890ABCDEF" * (1024 // 32)) * (16 * 1024)
SHA_16M = hashlib.sha256(PAYLOAD_16M).hexdigest()

PAYLOAD_32M = PAYLOAD_16M + PAYLOAD_16M
SHA_32M = hashlib.sha256(PAYLOAD_32M).hexdigest()


class ThreadedServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


class BenchHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        pass

    def _serve(self, send_body: bool):
        path = self.path.split("?")[0]
        if path == "/capped_16mb.bin":
            data = PAYLOAD_16M
            rate_bps = 1_500_000  # 1.5 MB/s per connection cap
            rtt_s = 0.025
        elif path == "/uncapped_32mb.bin":
            data = PAYLOAD_32M
            rate_bps = 0
            rtt_s = 0.0
        elif path == "/http200_probe.bin":
            data = PAYLOAD_16M
            rate_bps = 0
            rtt_s = 0.0
        else:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return

        if rtt_s > 0:
            time.sleep(rtt_s)

        total = len(data)
        rng = self.headers.get("Range")
        if path != "/http200_probe.bin" and rng and rng.startswith("bytes="):
            spec = rng[6:].split(",")[0].strip()
            s_str, e_str = spec.split("-", 1)
            start = int(s_str) if s_str else 0
            end = int(e_str) if e_str else total - 1
            end = min(end, total - 1)
            if start > end or start >= total:
                self.send_response(416)
                self.send_header("Content-Range", f"bytes */{total}")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            length = end - start + 1
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {start}-{end}/{total}")
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(length))
            self.end_headers()
            if not send_body:
                return
            view = memoryview(data)[start : end + 1]
        else:
            self.send_response(200)
            if path != "/http200_probe.bin":
                self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(total))
            self.end_headers()
            if not send_body:
                return
            view = memoryview(data)

        chunk_sz = 65536
        offset = 0
        t_start = time.monotonic()
        try:
            while offset < len(view):
                part = view[offset : offset + chunk_sz]
                self.wfile.write(part)
                offset += len(part)
                if rate_bps > 0:
                    target_t = offset / rate_bps
                    elapsed = time.monotonic() - t_start
                    if target_t > elapsed:
                        time.sleep(target_t - elapsed)
            self.wfile.flush()
        except OSError:
            pass

    def do_HEAD(self):
        self._serve(False)

    def do_GET(self):
        self._serve(True)


def run_single_stream(url: str, dest: str):
    t0 = time.perf_counter()
    req = urllib.request.Request(url, headers={"User-Agent": "SingleStreamBaseline/1.0"})
    with urllib.request.urlopen(req, timeout=30) as resp, open(dest, "wb") as f:
        while True:
            buf = resp.read(65536)
            if not buf:
                break
            f.write(buf)
    ms = (time.perf_counter() - t0) * 1000.0
    size = os.path.getsize(dest)
    with open(dest, "rb") as f:
        sha = hashlib.sha256(f.read()).hexdigest()
    mbps = (size / (1024 * 1024)) / (ms / 1000.0)
    return {"elapsed_ms": round(ms, 1), "mbps": round(mbps, 2), "bytes": size, "sha256": sha}


def run_dope(mode: str, url: str, dest: str, conns: int = 16):
    res = subprocess.run(
        [DOPE_BENCH, mode, url, dest, str(conns)],
        capture_output=True,
        text=True,
        timeout=45,
        check=True,
    )
    return json.loads(res.stdout.strip().splitlines()[-1])


def try_idm(url: str, tmp_dir: str):
    if not os.path.exists(IDM_EXE):
        return {"tested": False, "reason": "IDMan.exe not installed"}
    dest = os.path.join(tmp_dir, "idm_16mb.bin")
    t0 = time.perf_counter()
    try:
        subprocess.run(
            [IDM_EXE, "/d", url, "/p", tmp_dir, "/f", "idm_16mb.bin", "/n", "/q"],
            timeout=5,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
    except subprocess.TimeoutExpired:
        pass

    deadline = time.perf_counter() + 20.0
    while time.perf_counter() < deadline:
        if os.path.exists(dest) and os.path.getsize(dest) == len(PAYLOAD_16M):
            ms = (time.perf_counter() - t0) * 1000.0
            with open(dest, "rb") as f:
                sha = hashlib.sha256(f.read()).hexdigest()
            mbps = (len(PAYLOAD_16M) / (1024 * 1024)) / (ms / 1000.0)
            return {
                "tested": True,
                "elapsed_ms": round(ms, 1),
                "mbps": round(mbps, 2),
                "sha_ok": sha == SHA_16M,
            }
        time.sleep(0.1)
    return {"tested": False, "reason": "IDM did not complete headless CLI transfer within 20s"}


def main():
    srv = ThreadedServer(("127.0.0.1", 0), BenchHandler)
    port = srv.server_address[1]
    th = threading.Thread(target=srv.serve_forever, daemon=True)
    th.start()

    tmp_dir = tempfile.mkdtemp(prefix="dope_bench_")
    try:
        base = f"http://127.0.0.1:{port}"
        # Warm up DOPE binary once
        _ = run_dope("probe", f"{base}/http200_probe.bin", os.path.join(tmp_dir, "warm.bin"))

        single_capped = run_single_stream(f"{base}/capped_16mb.bin", os.path.join(tmp_dir, "single_16m.bin"))
        dope_capped = run_dope("download", f"{base}/capped_16mb.bin", os.path.join(tmp_dir, "dope_16m.bin"), 16)
        probe_200 = run_dope("probe", f"{base}/http200_probe.bin", os.path.join(tmp_dir, "probe.bin"))
        dope_uncapped = run_dope("download", f"{base}/uncapped_32mb.bin", os.path.join(tmp_dir, "dope_32m.bin"), 16)
        idm_res = try_idm(f"{base}/capped_16mb.bin", tmp_dir)

        speedup = round(single_capped["elapsed_ms"] / max(1.0, dope_capped["elapsed_ms"]), 2)
        results = {
            "methodology": "Local 127.0.0.1 HTTP/1.1 loopback server eliminating internet variance",
            "scenario_capped_16mb": {
                "payload_mb": 16,
                "per_connection_cap_mbps": 1.5,
                "rtt_ms": 25,
                "single_connection": single_capped,
                "dope_16_connections": {
                    "elapsed_ms": round(dope_capped["elapsed_ms"], 1),
                    "mbps": round(dope_capped["mbps"], 2),
                    "sha_ok": dope_capped["sha256"] == SHA_16M,
                },
                "speedup_vs_single": speedup,
                "idm": idm_res,
            },
            "scenario_http200_probe": {
                "elapsed_ms": round(probe_200["elapsed_ms"], 1),
                "ok": probe_200["ok"],
            },
            "scenario_uncapped_32mb": {
                "payload_mb": 32,
                "elapsed_ms": round(dope_uncapped["elapsed_ms"], 1),
                "mbps": round(dope_uncapped["mbps"], 2),
                "sha_ok": dope_uncapped["sha256"] == SHA_32M,
            },
        }
        os.makedirs(os.path.dirname(OUT_JSON), exist_ok=True)
        with open(OUT_JSON, "w", encoding="utf-8") as f:
            json.dump(results, f, indent=2)
        print(json.dumps(results, indent=2))
    finally:
        srv.shutdown()
        shutil.rmtree(tmp_dir, ignore_errors=True)


if __name__ == "__main__":
    main()
