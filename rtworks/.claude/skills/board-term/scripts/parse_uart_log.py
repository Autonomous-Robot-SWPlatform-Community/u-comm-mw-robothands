#!/usr/bin/env python3
"""
parse_uart_log.py — UART 캡처 로그 전처리 및 필터링

사용법:
  python3 parse_uart_log.py <logfile> [--filter PATTERN] [--since LINE] [--clean] [--highlight]
  (logfile 자리에 /dev/stdin 을 주면 파이프 입력도 처리)

예시:
  python3 parse_uart_log.py /tmp/board-stm32mp1-...log --clean
  python3 parse_uart_log.py /tmp/uart.log --filter "FTL|RTT|error|panic" --highlight
"""

import sys
import re
import argparse


def clean_ansi(text):
    """ANSI 이스케이프 코드 제거 (터미널 색상/커서 제어)"""
    ansi_escape = re.compile(r'\x1B(?:[@-Z\\-_]|\[[0-?]*[ -/]*[@-~])')
    return ansi_escape.sub('', text)


def clean_minicom_ui(lines):
    """minicom UI 요소 제거 (상태바, 메뉴 등)"""
    skip_patterns = [
        r'Welcome to minicom',
        r'OPTIONS:',
        r'Compiled on',
        r'Press CTRL-A Z for help',
        r'Port /dev/',
        r'^\s*$',  # 빈 줄 과잉 제거
    ]
    skip_re = re.compile('|'.join(skip_patterns))
    return [l for l in lines if not skip_re.search(l)]


def highlight_important(lines):
    """중요 키워드를 마킹"""
    patterns = {
        'CRITICAL': r'(?i)(kernel panic|oops|BUG:|segfault|fatal error|assertion failed|TIMEOUT)',
        'ERROR':    r'(?i)(error|failed|failure|cannot|unable to)',
        'WARNING':  r'(?i)(warning|warn|deprecated)',
        'RESULT':   r'(FTL|RTT|FIRST_MSG|first_msg)',
        'INFO':     r'(?i)(starting|started|initialized|ready|ok\b|login:)',
    }
    results = []
    for line in lines:
        tag = ''
        for level, pattern in patterns.items():
            if re.search(pattern, line):
                tag = f'[{level}] '
                break
        results.append(tag + line)
    return results


def main():
    parser = argparse.ArgumentParser(description='UART 로그 파서')
    parser.add_argument('logfile', help='캡처 로그 파일 (또는 /dev/stdin)')
    parser.add_argument('--filter', '-f', help='필터 정규식 (예: "error|warn")')
    parser.add_argument('--since', '-s', type=int, default=0, help='N번째 줄부터 출력')
    parser.add_argument('--clean', '-c', action='store_true', help='ANSI 코드 및 minicom UI 제거')
    parser.add_argument('--highlight', '-H', action='store_true', help='중요 키워드 마킹')
    parser.add_argument('--output', '-o', help='출력 파일 (기본: stdout)')
    args = parser.parse_args()

    try:
        with open(args.logfile, 'r', errors='replace') as f:
            lines = f.readlines()
    except FileNotFoundError:
        print(f"[오류] 파일을 찾을 수 없습니다: {args.logfile}", file=sys.stderr)
        sys.exit(1)

    if args.clean:
        lines = [clean_ansi(l) for l in lines]
        lines = clean_minicom_ui(lines)

    if args.since > 0:
        lines = lines[args.since:]

    if args.filter:
        pattern = re.compile(args.filter, re.IGNORECASE)
        lines = [l for l in lines if pattern.search(l)]

    if args.highlight:
        lines = highlight_important(lines)

    output = ''.join(lines)

    if args.output:
        with open(args.output, 'w') as f:
            f.write(output)
        print(f"[저장] {args.output} ({len(lines)}줄)")
    else:
        sys.stdout.write(output)
        print(f"\n--- 총 {len(lines)}줄 ---", file=sys.stderr)


if __name__ == '__main__':
    main()
