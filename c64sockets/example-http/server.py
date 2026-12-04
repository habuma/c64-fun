# Test server for the HTTP example: python3 server.py
from http.server import BaseHTTPRequestHandler, HTTPServer


class Handler(BaseHTTPRequestHandler):
    def reply(self, text):
        data = text.encode("ascii", "replace")
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        self.reply("Hello from your computer")

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        self.reply("You asked: " + body.decode("ascii", "replace"))


HTTPServer(("127.0.0.1", 6464), Handler).serve_forever()
