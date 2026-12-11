#!/usr/bin/env python3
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
    }[command]()


if __name__ == "__main__":
    main()
