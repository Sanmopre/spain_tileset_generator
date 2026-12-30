"""Who atlas listens to: its own page, not other websites.   pytest tools/atlas/tests"""
import http.client
import json
import socket
import sys
import threading
import time
from http.server import ThreadingHTTPServer
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import atlas  # noqa: E402


@pytest.fixture
def ask(monkeypatch):
    saved = []
    monkeypatch.setattr(atlas, "save_zones", lambda doc: saved.append(doc) or {"zones": 0})
    monkeypatch.setattr(atlas, "styles", lambda: {"styles": []})
    srv = ThreadingHTTPServer(("127.0.0.1", 0), atlas.Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    port = srv.server_address[1]

    def call(method, path, headers):
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
        c.request(method, path, json.dumps({"type": "FeatureCollection", "features": []}) if method == "POST" else None,
                  {k: v.replace("PORT", str(port)) for k, v in headers.items()})
        r = c.getresponse()
        r.read()
        c.close()
        return r.status, len(saved)
    call.port = port
    yield call
    srv.shutdown()
    srv.server_close()


JSON = {"Content-Type": "application/json"}


@pytest.mark.parametrize("headers", [
    {**JSON, "Origin": "http://127.0.0.1:PORT"},
    {**JSON, "Origin": "http://localhost:PORT", "Host": "localhost:PORT"},
    {**JSON, "Origin": "http://192.168.1.20:PORT", "Host": "192.168.1.20:PORT"},   # --host 0.0.0.0, from another computer
    {"Content-Type": "application/json; charset=utf-8"},                             # a script, no browser
])
def test_its_own_page_may_save(ask, headers):
    assert ask("POST", "/api/zones", headers) == (200, 1)


@pytest.mark.parametrize("headers, status", [
    ({**JSON, "Origin": "https://evil.example"}, 403),
    ({**JSON, "Origin": "null"}, 403),
    ({**JSON, "Origin": "http://127.0.0.1:1"}, 403),                                  # another program of this computer
    ({**JSON, "Origin": "http://evil.example:PORT", "Host": "evil.example:PORT"}, 403),   # DNS rebinding
    ({"Content-Type": "text/plain"}, 415),                                            # what a form of a website can send
    ({}, 415),
])
def test_other_websites_may_not(ask, headers, status):
    assert ask("POST", "/api/zones", headers) == (status, 0)


def test_reading_under_another_name_is_refused(ask):
    assert ask("GET", "/api/styles", {})[0] == 200
    assert ask("GET", "/api/styles", {"Host": "evil.example:PORT"})[0] == 403


def test_a_refusal_arrives_although_the_body_comes_late(ask):
    """Closing with the body unread resets the connection, and the answer can be lost."""
    with socket.create_connection(("127.0.0.1", ask.port), timeout=10) as s:
        s.sendall(b"POST /api/zones HTTP/1.1\r\nHost: evil.example\r\nContent-Length: 50000\r\n\r\n")
        time.sleep(0.2)
        s.sendall(b"x" * 25000)
        time.sleep(0.1)
        s.sendall(b"x" * 25000)
        answer = b""
        while got := s.recv(4096):
            answer += got
    assert b" 403 " in answer.splitlines()[0] and b"does not answer" in answer
