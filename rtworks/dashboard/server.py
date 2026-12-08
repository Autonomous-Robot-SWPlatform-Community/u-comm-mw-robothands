#!/usr/bin/env python3
"""robothands 대시보드 — agent / micro-ROS client×2 상태 + stm32 보드 리부트.

의존성 없음(표준 라이브러리). 포트 8787.
  GET  /            대시보드 페이지
  GET  /report      진행 보고서 페이지 (dashboard/report.html 이 있을 때만)
  GET  /api/status    전체 상태 JSON (3초 캐시)
  POST /api/reboot    sonoff 파워 사이클 (백그라운드)
  POST /api/qos/build {"mode": one of QOS_MODES} — QoS 모드 빌드→배포→측정 (백그라운드)
"""
import base64
import os
import shlex
import hashlib
import json
import re
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
RTWORKS_DIR = HERE.parent


def _load_env_local(path):
    """rtworks/env.local (KEY=VALUE, # 주석) — 이미 설정된 환경변수가 우선."""
    if not path.is_file():
        return
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, _, val = line.partition("=")
        val = val.split(" #", 1)[0].strip().strip('"').strip("'")
        os.environ.setdefault(key.strip(), val)


_load_env_local(RTWORKS_DIR / "env.local")

BOARD = os.environ.get("BOARD") or f"root@{os.environ.get('SRDK2_HOST', '192.0.2.100')}"
SKILLS = RTWORKS_DIR / ".claude" / "skills"
SONOFF = shlex.quote(str(SKILLS / "sonoff-power" / "scripts" / "sonoff.sh"))
BOARD_SH = shlex.quote(str(SKILLS / "board-term" / "scripts" / "board.sh"))
BUILD_QOS_SH = shlex.quote(str(RTWORKS_DIR / "scripts" / "build_qos.sh"))

QOS_MODES = {
    "best_effort": "BEST_EFFORT",
    "reliable": "RELIABLE",
    "best_effort_async": "BEST_EFFORT_ASYNC",
    "reliable_async": "RELIABLE_ASYNC",
}
QOS_MEASURE_TIMEOUT = 240  # 부팅 후 STAT 라인 등장까지 최대 대기(초)
QOS_MIN_MEASURE_SECONDS = 40  # 리부트 후 이보다 일찍 "찾은" 결과는 stale로 간주(150회는 물리적으로 이보다 오래 걸림)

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

# UART 누적 이력 — 캡처 스냅샷을 겹침 병합으로 이어붙인다
_uart_hist = []
_uart_lock = threading.Lock()
UART_HIST_MAX = 600


def uart_merge(new_lines):
    with _uart_lock:
        if not new_lines:
            return list(_uart_hist)
        if not _uart_hist:
            _uart_hist.extend(new_lines)
        else:
            anchor = _uart_hist[-1]
            for i in range(len(new_lines) - 1, -1, -1):
                if new_lines[i] == anchor:
                    _uart_hist.extend(new_lines[i + 1:])
                    break
            else:
                if new_lines:
                    _uart_hist.append("··· (캡처 간격 사이 유실 가능) ···")
                    _uart_hist.extend(new_lines)
        del _uart_hist[:-UART_HIST_MAX]
        return list(_uart_hist)


def collect_status():
    result = {}

    def get_board():
        rc, out = sh(
            f"ssh -o ConnectTimeout=4 -o BatchMode=yes {BOARD} "
            "\"docker ps -a --filter name=microros- --filter name=rtworks- "
            "--format '{{.Names}}|{{.Status}}';"
            "echo ===AGENTLOG===;"
            "docker logs --tail 3000 microros-agent-pure 2>&1"
            " | grep -aE '(info|error|warn)[[:space:]]+[|]' | tail -30;"
            "echo ===SUBLOG===;"
            "docker logs --tail 30 \\$(docker ps --format '{{.Names}}' "
            "| grep -E 'microros-(sub|ftl|echo)|rtworks-relay' | head -1) 2>&1;"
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
            "log": agent_log[-30:],
        }
        sub_name = next((n for n in ("rtworks-relay", "microros-sub",
                                      "microros-ftl", "microros-echo")
                         if n in containers), None)
        result["sub"] = {
            "container": (f"{sub_name}: {containers[sub_name]}" if sub_name
                          else "not found"),
            "log": sections.get("SUBLOG", [])[-30:],
        }

    def get_sonoff():
        rc, out = sh(f"bash {SONOFF} state", timeout=8)
        result["power"] = out if rc == 0 else "UNKNOWN"

    def get_uart():
        rc, out = sh(f"bash {BOARD_SH} read stm32mp1 100 2>/dev/null",
                     timeout=8)
        lines = [l for l in out.splitlines()
                 if l.strip() and "Minicom" not in l and "CTRL-A" not in l] \
            if rc == 0 else []
        result["uart"] = uart_merge(lines)
        pub = [l for l in lines if "pub #" in l or "publishing" in l]
        result["stm32_last_pub"] = pub[-1].strip() if pub else ""
        result["qos_latest"] = _find_qos_result()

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


# QoS 빌드타임 선택(BEST_EFFORT / RELIABLE / BEST_EFFORT_ASYNC / RELIABLE_ASYNC)
# 빌드 → 배포 → 측정 파이프라인
_qos = {"active": False, "mode": None, "stage": "", "detail": "",
        "error": None, "result": None, "started": 0.0}
_qos_lock = threading.Lock()

STAT1_RE = re.compile(
    r"\[(BEST_EFFORT_ASYNC|RELIABLE_ASYNC|BEST_EFFORT|RELIABLE)-STAT\] n=(\d+)/(\d+) total avg=(\d+)us "
    r"min=(\d+)us p50=(\d+)us p90=(\d+)us p99=(\d+)us max=(\d+)us")
STAT2_RE = re.compile(
    r"\[(BEST_EFFORT_ASYNC|RELIABLE_ASYNC|BEST_EFFORT|RELIABLE)-STAT\] first_pong p50=(\d+)us max=(\d+)us \| "
    r"wire-rtt p50=(\d+)us max=(\d+)us \| avg_pings=(\d+)")
BOOT_RE = re.compile(r"\[micro-ROS\] QoS mode: (BEST_EFFORT_ASYNC|RELIABLE_ASYNC|BEST_EFFORT|RELIABLE)")


def _find_qos_result(tag=None, require_boot_marker=False):
    """_uart_hist 전체에서 가장 최근 STAT 두 줄을 찾아 결과 dict으로 합친다.

    tag가 주어지면 그 태그만, None이면 (트리거 주체와 무관하게) 버퍼에 있는
    가장 최근 실행 결과를 반환한다 — 대시보드 밖에서(예: 시리얼 콘솔로 직접)
    실행된 측정도 다음 UART 폴링 때 그대로 반영하기 위함이다.

    `board.sh clear`(tmux clear-history)는 tmux 스크롤백만 비우고 minicom이
    현재 화면에 그리고 있는 내용(마지막 부팅의 STAT 텍스트)은 못 지운다 — 그래서
    새 부팅의 배너/출력이 아직 하나도 안 찍힌 시점에 폴링하면, 화면에 남아있는
    "이전 부팅의" STAT 라인이 그대로 다시 잡힐 수 있다. 그래서 항상 가장 마지막
    "QoS mode: ..." 부팅 마커 이후 구간에서만 찾는다.

    `require_boot_marker=True`이면 그 마커가 아예 없을 때 "전체에서 찾기"로
    폴백하지 않고 None을 반환한다 — 방금 리부트를 요청한 do_qos_run처럼 "이번
    부팅의 새 결과인지 확실할 때만 인정"해야 하는 호출자용. 기본값(False)은
    qos_latest처럼 "버퍼에 뭐가 있든 최선을 다해 최신값을 보여주는" 표시용이다.
    """
    with _uart_lock:
        lines = list(_uart_hist)
    boot_idx = None
    for i, line in enumerate(lines):
        if BOOT_RE.search(line):
            boot_idx = i
    if boot_idx is None:
        if require_boot_marker:
            return None
        boot_idx = 0
    lines = lines[boot_idx:]
    r1 = r2 = None
    for line in lines:
        m = STAT1_RE.search(line)
        if m and (tag is None or m.group(1) == tag):
            r1 = m
        m2 = STAT2_RE.search(line)
        if m2 and (tag is None or m2.group(1) == tag):
            r2 = m2
    if not r1:
        return None
    result = {
        "tag": r1.group(1), "n": int(r1.group(2)), "n_total": int(r1.group(3)),
        "avg": int(r1.group(4)), "min": int(r1.group(5)),
        "p50": int(r1.group(6)), "p90": int(r1.group(7)),
        "p99": int(r1.group(8)), "max": int(r1.group(9)),
    }
    if r2 and r2.group(1) == r1.group(1):
        result.update(
            first_pong_p50=int(r2.group(2)), first_pong_max=int(r2.group(3)),
            wire_rtt_p50=int(r2.group(4)), wire_rtt_max=int(r2.group(5)),
            avg_pings=int(r2.group(6)))
    return result


def do_qos_run(mode):
    tag = QOS_MODES[mode]
    _qos.update(active=True, mode=mode, stage="building",
                detail=f"{tag} 모드로 빌드 중...", error=None, result=None,
                started=time.time())
    rc, out = sh(f"bash {BUILD_QOS_SH} {mode}", timeout=600)
    if rc != 0:
        _qos.update(active=False, stage="failed",
                     detail="빌드 실패", error=out[-2000:])
        return

    with _uart_lock:
        _uart_hist.clear()
    sh(f"bash {BOARD_SH} clear stm32mp1", timeout=10)

    _qos.update(stage="rebooting", detail="전원 재투입 중...")
    rc, out = sh(f"bash {SONOFF} cycle 5", timeout=30)
    if rc != 0:
        _qos.update(active=False, stage="failed",
                     detail="전원 재투입 실패", error=out)
        return
    reboot_issued_at = time.time()

    _qos.update(stage="booting", detail="보드 부팅 대기 중...")
    time.sleep(15)

    _qos.update(stage="measuring",
                detail=f"{tag} 측정 진행 중 (최대 {QOS_MEASURE_TIMEOUT}s)...")
    deadline = time.time() + QOS_MEASURE_TIMEOUT
    result = None
    while time.time() < deadline:
        get_status_cached()  # _uart_hist 갱신 보장(웹소켓 클라이언트 없어도 진행)
        # minicom 화면에 이전 부팅의 STAT 텍스트가 남아있으면 boot marker
        # 요구만으로는 못 걸러낼 수 있다(그 잔상 안에 이전 마커도 같이 있으므로).
        # 150회 측정은 물리적으로 최소 QOS_MIN_MEASURE_SECONDS 이상 걸리므로,
        # 리부트 후 그보다 일찍 "찾은" 결과는 무조건 stale로 보고 버린다.
        if time.time() - reboot_issued_at >= QOS_MIN_MEASURE_SECONDS:
            result = _find_qos_result(tag, require_boot_marker=True)
            if result:
                break
        time.sleep(3)

    if result:
        _qos.update(active=False, stage="done",
                     detail=f"{tag} 측정 완료", result=result)
    else:
        _qos.update(active=False, stage="failed", detail="측정 결과 시간 초과",
                     error=f"{QOS_MEASURE_TIMEOUT}s 내 [{tag}-STAT] 라인을 UART에서 찾지 못함")


def get_status_cached():
    with _cache_lock:
        if time.time() - _cache["ts"] > 3 or _cache["data"] is None:
            _cache["data"] = collect_status()
            _cache["ts"] = time.time()
        data = dict(_cache["data"])
    data["reboot"] = dict(_reboot)
    data["qos"] = dict(_qos)
    return data


WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


def ws_frame(payload: bytes) -> bytes:
    """서버→클라이언트 텍스트 프레임 (FIN=1, opcode=1, 마스킹 없음)."""
    n = len(payload)
    if n < 126:
        head = bytes([0x81, n])
    elif n < 65536:
        head = bytes([0x81, 126]) + n.to_bytes(2, "big")
    else:
        head = bytes([0x81, 127]) + n.to_bytes(8, "big")
    return head + payload


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"  # 브라우저 WebSocket 업그레이드에 필수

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
        elif self.path == "/report" or self.path.startswith("/report"):
            report = HERE / "report.html"
            if report.is_file():
                self._send(200, report.read_bytes(), "text/html; charset=utf-8")
            else:
                self._send(404, "report.html 없음 (로컬 전용 파일)\n",
                           "text/plain; charset=utf-8")
        elif self.path == "/api/status":
            self._send(200, json.dumps(get_status_cached(), ensure_ascii=False))
        elif self.path == "/ws":
            self._websocket()
        else:
            self._send(404, '{"error":"not found"}')

    def _websocket(self):
        key = self.headers.get("Sec-WebSocket-Key")
        if not key:
            self._send(400, '{"error":"not a websocket request"}')
            return
        accept = base64.b64encode(
            hashlib.sha1((key + WS_GUID).encode()).digest()).decode()
        self.send_response(101, "Switching Protocols")
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", accept)
        self.end_headers()
        self.close_connection = True
        try:
            while True:
                payload = json.dumps(
                    get_status_cached(), ensure_ascii=False).encode()
                self.connection.sendall(ws_frame(payload))
                # 리부트/QoS 빌드 진행 중엔 빠르게 푸시
                time.sleep(1.5 if (_reboot["active"] or _qos["active"]) else 3)
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass

    def do_POST(self):
        if self.path == "/api/reboot":
            if _reboot["active"]:
                self._send(409, '{"ok":false,"msg":"이미 리부트 진행 중"}')
                return
            threading.Thread(target=do_reboot, daemon=True).start()
            self._send(200, '{"ok":true}')
        elif self.path == "/api/qos/build":
            length = int(self.headers.get("Content-Length", 0))
            try:
                body = json.loads(self.rfile.read(length) or b"{}")
            except json.JSONDecodeError:
                body = {}
            mode = body.get("mode")
            if mode not in QOS_MODES:
                self._send(400, json.dumps(
                    {"ok": False, "msg": f"mode는 {list(QOS_MODES)} 중 하나"}))
                return
            if _qos["active"]:
                self._send(409, '{"ok":false,"msg":"이미 빌드/측정 진행 중"}')
                return
            threading.Thread(target=do_qos_run, args=(mode,),
                              daemon=True).start()
            self._send(200, '{"ok":true}')
        else:
            self._send(404, '{"error":"not found"}')


if __name__ == "__main__":
    port = int(os.environ.get("DASHBOARD_PORT", "8787"))
    print(f"robothands dashboard: http://0.0.0.0:{port}/")
    ThreadingHTTPServer(("0.0.0.0", port), Handler).serve_forever()
