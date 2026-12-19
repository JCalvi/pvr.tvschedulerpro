"""Loopback integration test for the production WinHTTP transport."""
import json, subprocess, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

calls = []
class Recorder(BaseHTTPRequestHandler):
    def handle_request(self):
        if self.headers.get('X-TVSP') != 'a'*64 or not self.path.startswith('/api/pvr/v1/'):
            self.send_error(401)
            return
        path = self.path.removeprefix('/api/pvr/v1')
        data = self.rfile.read(int(self.headers.get('Content-Length', '0')))
        calls.append((self.command, path, json.loads(data) if data else None))
        if path == '/recordings/events':
            self.send_response(200)
            self.send_header('Content-Type', 'text/plain')
            self.end_headers()
            self.wfile.write(b'recor')
            self.wfile.flush()
            time.sleep(0.1)
            self.wfile.write(b'dings\n')
            self.wfile.flush()
            time.sleep(0.1)
            self.wfile.write(b'timers\n')
            self.wfile.flush()
            time.sleep(10)  # keep the response open during client cancellation
            return
        payload = {'/channels': b'[{"id":1076}]', '/live/1076': b'G'+bytes(186)+b'B'}.get(path, b'')
        status = int(path.split('/')[-1]) if path.startswith('/status/') else 200 if payload else 204
        self.send_response(status)
        if status == 302:
            self.send_header('Location', '/api/pvr/v1/channels')
        self.send_header('Content-Length', str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)
    do_GET = do_POST = do_PUT = do_DELETE = handle_request

with ThreadingHTTPServer(('127.0.0.1', 0), Recorder) as server:
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        subprocess.run([sys.argv[1], str(server.server_port)], check=True, timeout=30)
    finally:
        server.shutdown()
expected = [('GET','/channels',None),
    ('POST','/timers',dict(channelId=1076,title='Test',start=1800000000,end=1800000600,before=0,after=0)),
    ('POST','/timers',dict(channelId=1076,title='Guide',start=1799999940,end=1800000900,before=0,after=2)),
    ('PUT','/timers/1',dict(channelId=1076,title='Test',start=1800000000,end=1800001200,before=0,after=0)),
    ('DELETE','/timers/1',None), ('DELETE','/recordings/12345678-1234-1234-1234-123456789012?revision='+'b'*64,None), ('GET','/status/403',None), ('GET','/status/302',None),
    ('GET','/live/1076',None), ('GET','/recordings/events',None)]
if calls != expected:
    raise RuntimeError(f"Unexpected recorder calls {calls}")
print("WinHTTP integration passed: key, channels, instant and EPG timers, cancellation, rejection, redirects, live bytes, pushed recording and timer updates, recording deletion and idle cancellation")
