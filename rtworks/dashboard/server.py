#!/usr/bin/env python3
"""robothands 대시보드 — agent / micro-ROS client×2 상태 + stm32 보드 리부트.

의존성 없음(표준 라이브러리). 포트 8787.
  GET  /            대시보드 페이지
  GET  /api/status  전체 상태 JSON (3초 캐시)
  POST /api/reboot  sonoff 파워 사이클 (백그라운드)
"""
import json
import re
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

BOARD = "root@192.0.2.100"
SONOFF = "/home/swkim/robothands/.claude/skills/sonoff-power/scripts/sonoff.sh"
BOARD_SH = "/home/swkim/robothands/.claude/skills/board-term/scripts/board.sh"
HERE = Path(__file__).parent

ANSI_RE = re.compile(r"\x1b\[[0-9;]*m|\r")


def sh(cmd, timeout=12):
    try:
        out = subprocess.run(
            cmd, shell=True, capture_output=True, text=True, timeout=timeout)
        return out.returncode, ANSI_RE.sub("", out.stdout).strip()
    except subprocess.TimeoutExpired:
        return -1, "(timeout)"


_cache = {"ts": 0.0, "data": None}
_cache_lock = threading.Lock()
_reboot = {"active": False, "started": 0.0, "msg": ""}


def collect_status():
    result = {}

    def get_board():
        rc, out = sh(
            f"ssh -o ConnectTimeout=4 -o BatchMode=yes {BOARD} "
            "\"docker ps -a --filter name=microros- "
            "--format '{{.Names}}|{{.Status}}';"
            "echo ===AGENTLOG===;"
            "docker logs --tail 3000 microros-agent-pure 2>&1"
            " | grep -aE '(info|error|warn)[[:space:]]+[|]' | tail -6;"
            "echo ===SUBLOG===;"
            "docker logs --tail 6 microros-sub 2>&1;"
            "echo ===PORT===;"
            "netstat -ulpn 2>/dev/null | grep -w 8888 || echo NOLISTEN\"")
        if rc != 0:
            result["board_error"] = "SRDK-II ssh 접속 실패"
            return
        sections = {"head": []}
        cur = "head"
        for line in out.splitlines():
            m = re.match(r"===(\w+)===", line)
            if m:
                cur = m.group(1)
                sections[cur] = []
            else:
                sections.setdefault(cur, []).append(line)
        containers = {}
        for line in sections.get("head", []):
            if "|" in line:
                name, status = line.split("|", 1)
                containers[name] = status
        agent_log = sections.get("AGENTLOG", []) \
            or ["(최근 info/error 이벤트 없음)"]
        result["agent"] = {
            "container": containers.get("microros-agent-pure", "not found"),
            "listening": any("8888" in l for l in sections.get("PORT", [])
                             if "NOLISTEN" not in l),
            "log": agent_log[-6:],
        }
        result["sub"] = {
            "container": containers.get("microros-sub", "not found"),
            "log": sections.get("SUBLOG", [])[-6:],
        }

    def get_sonoff():
        rc, out = sh(f"bash {SONOFF} state", timeout=8)
        result["power"] = out if rc == 0 else "UNKNOWN"

    def get_uart():
        rc, out = sh(f"bash {BOARD_SH} read stm32mp1 2>/dev/null | tail -10",
                     timeout=8)
        lines = [l for l in out.splitlines()
                 if l.strip() and "Minicom" not in l and "CTRL-A" not in l] \
            if rc == 0 else []
        result["uart"] = lines[-6:]
        pub = [l for l in lines if "pub #" in l or "publishing" in l]
        result["stm32_last_pub"] = pub[-1].strip() if pub else ""

    threads = [threading.Thread(target=f) for f in (get_board, get_sonoff, get_uart)]
    for t in threads:
        t.start()
    for t in threads:
        t.join(timeout=15)

    result["reboot"] = dict(_reboot)
    result["time"] = time.strftime("%H:%M:%S")
    return result


def do_reboot():
    _reboot.update(active=True, started=time.time(), msg="파워 사이클 중...")
    rc, out = sh(f"bash {SONOFF} cycle 5", timeout=30)
    _reboot["msg"] = "전원 재투입 완료 — 부팅 대기 (~30초)" if rc == 0 else f"실패: {out}"
    time.sleep(40)
    _reboot.update(active=False, msg="")


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def _send(self, code, body, ctype="application/json; charset=utf-8"):
        data = body if isinstance(body, bytes) else body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/" or self.path.startswith("/index"):
            self._send(200, (HERE / "index.html").read_bytes(),
                       "text/html; charset=utf-8")
        elif self.path == "/api/status":
            with _cache_lock:
                if time.time() - _cache["ts"] > 3 or _cache["data"] is None:
                    _cache["data"] = collect_status()
                    _cache["ts"] = time.time()
                data = _cache["data"]
            data["reboot"] = dict(_reboot)
            self._send(200, json.dumps(data, ensure_ascii=False))
        else:
            self._send(404, '{"error":"not found"}')

    def do_POST(self):
        if self.path == "/api/reboot":
            if _reboot["active"]:
                self._send(409, '{"ok":false,"msg":"이미 리부트 진행 중"}')
                return
            threading.Thread(target=do_reboot, daemon=True).start()
            self._send(200, '{"ok":true}')
        else:
            self._send(404, '{"error":"not found"}')


if __name__ == "__main__":
    port = 8787
    print(f"robothands dashboard: http://0.0.0.0:{port}/")
    ThreadingHTTPServer(("0.0.0.0", port), Handler).serve_forever()
