"""Receives a PNG the page posts (shell.html ?shot=http://localhost:PORT/name.png): python tools/web/recv.py <port> <out-dir>"""
import base64, http.server, os, sys, urllib.parse

port, out = int(sys.argv[1]), sys.argv[2]
os.makedirs(out, exist_ok=True)

class H(http.server.BaseHTTPRequestHandler):
    def _cors(self):
        self.send_header('Access-Control-Allow-Origin', '*')
        self.send_header('Access-Control-Allow-Methods', 'POST, OPTIONS')
        self.send_header('Access-Control-Allow-Headers', '*')
    def do_OPTIONS(self):
        self.send_response(204); self._cors(); self.end_headers()
    def do_POST(self):
        name = os.path.basename(urllib.parse.urlparse(self.path).path) or 'shot.png'
        body = self.rfile.read(int(self.headers.get('Content-Length', 0))).decode()
        data = base64.b64decode(body.split(',', 1)[1])
        open(os.path.join(out, name), 'wb').write(data)
        self.send_response(200); self._cors(); self.end_headers(); self.wfile.write(b'ok')
    def log_message(self, *a): pass

http.server.HTTPServer(('', port), H).serve_forever()
