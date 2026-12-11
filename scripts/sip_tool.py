#!/usr/bin/env python3
import concurrent.futures
import os
import re
import socket
import sys
import time

TCP_PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 5070
UDP_PORT = int(sys.argv[3]) if len(sys.argv) > 3 else 5071


def request(method, call_id="call-1", from_tag="a1", to_tag="", cseq=1, body=""):
    to = "<sip:bob@127.0.0.1>"
    if to_tag:
        to += f";tag={to_tag}"
    return (
        f"{method} sip:bob@127.0.0.1 SIP/2.0\r\n"
        f"Via: SIP/2.0/UDP 127.0.0.1:{UDP_PORT};branch=z9hG4bK-{call_id}-{cseq}\r\n"
        f"From: <sip:alice@127.0.0.1>;tag={from_tag}\r\n"
        f"To: {to}\r\n"
        f"Call-ID: {call_id}\r\n"
        f"CSeq: {cseq} {method}\r\n"
        f"Content-Length: {len(body.encode())}\r\n\r\n{body}"
    ).encode()


def status(line):
    return int(line.split()[1])


def read_message(sock, buffer):
    while b"\r\n\r\n" not in buffer:
        chunk = sock.recv(65535)
        if not chunk:
            raise RuntimeError("connection closed before response")
        buffer += chunk
    head, rest = buffer.split(b"\r\n\r\n", 1)
    length = 0
    for line in head.split(b"\r\n")[1:]:
        if line.lower().startswith(b"content-length:"):
            length = int(line.split(b":", 1)[1].strip())
    while len(rest) < length:
        chunk = sock.recv(65535)
        if not chunk:
            raise RuntimeError("connection closed in body")
        rest += chunk
    body = rest[:length]
    rest = rest[length:]
    return head, body, rest


def read_tcp(sock, count, timeout=3.0):
    sock.settimeout(timeout)
    buffer = b""
    messages = []
    for _ in range(count):
        head, body, buffer = read_message(sock, buffer)
        messages.append(head)
    return messages


def read_udp(sock, count, timeout=3.0):
    sock.settimeout(timeout)
    messages = []
    for _ in range(count):
        data, _ = sock.recvfrom(65535)
        head, _, _ = read_message(type("S", (), {"recv": lambda self, n: data})(), b"")
        messages.append(head)
    return messages


def expect(actual, expected, label):
    got = [status(line) for line in actual]
    if got != expected:
        raise AssertionError(f"{label}: expected {expected}, got {got}")
    print(f"PASS {label}: {got}")
    return got


def to_tag(head):
    match = re.search(rb"\r\nTo:.*?;tag=([^;\r\n]+)", head)
    if not match:
        raise AssertionError("missing To tag")
    return match.group(1).decode()


def udp_flow():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(3)
    invite = request("INVITE", "call-udp")
    sock.sendto(invite, ("127.0.0.1", UDP_PORT))
    responses = read_udp(sock, 3)
    expect(responses, [100, 180, 200], "UDP INVITE")
    tag = to_tag(responses[-1])

    sock.sendto(request("ACK", "call-udp", "a1", tag), ("127.0.0.1", UDP_PORT))
    sock.settimeout(0.3)
    try:
        data, _ = sock.recvfrom(65535)
        raise AssertionError(f"ACK received a response: {data[:40]!r}")
    except socket.timeout:
        print("PASS UDP ACK has no response")

    sock.sendto(request("BYE", "call-udp", "a1", tag, 2), ("127.0.0.1", UDP_PORT))
    expect(read_udp(sock, 1), [200], "UDP BYE")


def tcp_split():
    sock = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=3)
    message = request("INVITE", "call-split")
    third = len(message) // 3
    for part in (message[:third], message[third:2 * third], message[2 * third:]):
        sock.sendall(part)
        time.sleep(0.05)
    responses = read_tcp(sock, 3)
    expect(responses, [100, 180, 200], "TCP split INVITE")
    sock.close()


def tcp_sticky():
    sock = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=3)
    sock.sendall(request("INVITE", "call-sticky-a") + request("INVITE", "call-sticky-b", "a2"))
    responses = read_tcp(sock, 6)
    got = sorted(status(line) for line in responses)
    if got != [100, 100, 180, 180, 200, 200]:
        raise AssertionError(f"TCP sticky statuses: expected two of each, got {got}")
    blobs = b"".join(responses)
    calls = set(re.findall(rb"Call-ID: ([^\r\n]+)", blobs))
    tags = set(re.findall(rb"\r\nTo:.*?;tag=([^;\r\n]+)", blobs))
    if calls != {b"call-sticky-a", b"call-sticky-b"} or len(tags) != 2:
        raise AssertionError(f"sticky dialogs: calls={calls}, tags={tags}")
    print(f"PASS TCP sticky INVITEs: statuses={got}, dialogs={len(calls)}")
    sock.close()


def reinvite():
    sock = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=3)
    sock.sendall(request("INVITE", "call-reinvite"))
    responses = read_tcp(sock, 3)
    expect(responses, [100, 180, 200], "re-INVITE first call")
    tag = to_tag(responses[-1])
    sock.sendall(request("ACK", "call-reinvite", "a1", tag))
    time.sleep(0.05)
    sock.sendall(request("INVITE", "call-reinvite", "a1", tag, cseq=2))
    expect(read_tcp(sock, 1), [200], "re-INVITE accepted")
    sock.sendall(request("ACK", "call-reinvite", "a1", tag, cseq=2))
    sock.sendall(request("BYE", "call-reinvite", "a1", tag, cseq=3))
    expect(read_tcp(sock, 1), [200], "re-INVITE BYE")
    sock.close()


def malformed():
    cases = [
        ("missing Call-ID", request("INVITE").replace(b"Call-ID:", b"X-Call-ID:")),
        ("negative Content-Length", request("INVITE").replace(b"Content-Length: 0", b"Content-Length: -1")),
        ("oversized Content-Length", request("INVITE").replace(b"Content-Length: 0", b"Content-Length: 65537")),
        ("garbage", b"this is not SIP\r\n\r\n"),
    ]
    for label, payload in cases:
        sock = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=3)
        sock.sendall(payload)
        responses = read_tcp(sock, 1)
        expect(responses, [400], f"malformed {label}")
        sock.close()

    sock = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=3)
    sock.sendall(request("INVITE", "call-after-malformed"))
    expect(read_tcp(sock, 3), [100, 180, 200], "server alive after malformed")
    sock.close()



def recv_datagram(sock):
    data, _ = sock.recvfrom(65535)
    fake = type("S", (), {"recv": lambda self, n: data})()
    head, body, _ = read_message(fake, b"")
    return head, body


def retransmit():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(5)
    sock.sendto(request("INVITE", "call-retransmit"), ("127.0.0.1", UDP_PORT))
    statuses = []
    tag = None
    first_200 = None
    while len(statuses) < 3:
        head, _ = recv_datagram(sock)
        code = status(head)
        statuses.append(code)
        if code == 200:
            tag = to_tag(head)
            first_200 = time.monotonic()
    if statuses != [100, 180, 200] or not tag or first_200 is None:
        raise AssertionError(f"retransmit INVITE statuses={statuses}")

    times = []
    for _ in range(3):
        head, _ = recv_datagram(sock)
        if status(head) != 200:
            raise AssertionError(f"expected retransmit 200, got {head[:40]!r}")
        times.append(time.monotonic())

    gaps = [times[0] - first_200, times[1] - times[0], times[2] - times[1]]
    if not (0.3 <= gaps[0] <= 0.9 and 0.7 <= gaps[1] <= 1.5 and 1.4 <= gaps[2] <= 3.0):
        raise AssertionError(f"unexpected retransmit gaps: {gaps}")
    print(f"PASS retransmit 200 at T1, 2*T1, 4*T1: gaps={[round(g, 2) for g in gaps]}")

    sock.sendto(request("ACK", "call-retransmit", "a1", tag), ("127.0.0.1", UDP_PORT))
    sock.settimeout(1.2)
    try:
        data, _ = sock.recvfrom(65535)
        raise AssertionError(f"retransmit continued after ACK: {data[:40]!r}")
    except socket.timeout:
        print("PASS retransmit stopped after ACK")


def cancel():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(3)
    sock.sendto(request("INVITE", "call-cancel"), ("127.0.0.1", UDP_PORT))
    ringing = read_udp(sock, 2)
    expect(ringing, [100, 180], "CANCEL INVITE ringing")
    tag = to_tag(ringing[-1])
    sock.sendto(request("CANCEL", "call-cancel", "a1", tag), ("127.0.0.1", UDP_PORT))
    responses = read_udp(sock, 2)
    expect(responses, [200, 487], "CANCEL 200 + 487")
    sock.sendto(request("ACK", "call-cancel", "a1", tag), ("127.0.0.1", UDP_PORT))


def slowloris():
    sock = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=3)
    cut = False
    for _ in range(20):
        try:
            sock.sendall(b"A" * 600)
        except (BrokenPipeError, ConnectionResetError):
            cut = True
            break
        time.sleep(0.01)
    sock.settimeout(2)
    closed = cut
    try:
        data = sock.recv(1024)
        closed = closed or not data or b"400" in data
    except (socket.timeout, ConnectionResetError):
        closed = True
    sock.close()
    if not closed:
        raise AssertionError("slowloris connection was not cut")
    print("PASS slowloris cut at 8 KiB header cap")

    sock = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=3)
    sock.sendall(request("INVITE", "call-after-slowloris"))
    expect(read_tcp(sock, 3), [100, 180, 200], "server alive after slowloris")
    sock.close()


def drop():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(3)
    sock.sendto(request("INVITE", "call-drop"), ("127.0.0.1", UDP_PORT))
    responses = read_udp(sock, 3)
    expect(responses, [100, 180, 200], "drop INVITE")
    tag = to_tag(responses[-1])
    sock.sendto(request("ACK", "call-drop", "a1", tag), ("127.0.0.1", UDP_PORT))

    wait = int(os.environ.get("TIMEOUT", "5")) + int(os.environ.get("LINGER", "2")) + 0.5
    time.sleep(wait)
    sock.sendto(request("OPTIONS", "call-drop", "a1"), ("127.0.0.1", UDP_PORT))
    response, body = recv_datagram(sock)
    expect([response], [200], "drop OPTIONS")
    text = body.decode(errors="replace")
    if "sessions=0" not in text or "active=0" not in text:
        raise AssertionError(f"dropped BYE session was not swept: {text}")
    print(f"PASS dropped BYE swept after {wait:.1f}s: {text}")


def burst():
    def one(index):
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.settimeout(3)
        sock.sendto(request("INVITE", f"call-burst-{index}", f"a-{index}"), ("127.0.0.1", UDP_PORT))
        seen = read_udp(sock, 3)
        sock.close()
        return [status(line) for line in seen]

    with concurrent.futures.ThreadPoolExecutor(max_workers=20) as pool:
        results = list(pool.map(one, range(100)))
    bad = [result for result in results if result != [100, 180, 200]]
    if bad:
        raise AssertionError(f"{len(bad)} burst calls failed, first={bad[0]}")
    print("PASS 100 burst INVITEs returned 100/180/200")

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(3)
    sock.sendto(request("OPTIONS", "call-burst-options", "a-options"), ("127.0.0.1", UDP_PORT))
    response, body = recv_datagram(sock)
    expect([response], [200], "burst OPTIONS")
    text = body.decode(errors="replace")
    handled = re.search(r"handled=(\d+)", text)
    active = re.search(r"active=(\d+)", text)
    if not handled or handled.group(1) != "100" or not active or active.group(1) != "100":
        raise AssertionError(f"burst stats mismatch: {text}")
    print(f"PASS burst stats: {text}")


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: sip_tool.py COMMAND TCP_PORT UDP_PORT")
    command = sys.argv[1]
    {
        "udp": udp_flow,
        "tcp-split": tcp_split,
        "tcp-sticky": tcp_sticky,
        "reinvite": reinvite,
        "malformed": malformed,
        "retransmit": retransmit,
        "cancel": cancel,
        "slowloris": slowloris,
        "drop": drop,
        "burst": burst,
    }[command]()


if __name__ == "__main__":
    main()
