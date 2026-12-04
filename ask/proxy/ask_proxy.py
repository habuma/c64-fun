#!/usr/bin/env python3
"""Proxy between the C64 ASK command and an OpenAI-compatible LLM API.

POST /ask with the question as plain text; the reply is plain ASCII text,
wrapped for a 40-column screen. POST /clear starts a new conversation and
replies 204 No Content. Uses only the Python standard library.
"""
import argparse
import json
import textwrap
import unicodedata
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SYSTEM_PROMPT = (
    "You are answering on a Commodore 64 screen. Reply in plain ASCII text, "
    "with no markdown, emoji or lists. Keep it under 60 words."
)
WIDTH = 39        # a full 40 columns would add a blank line on the C64
MAX_CHARS = 700   # ASK has an 800 byte buffer
MAX_QUESTION = 500

PUNCTUATION = str.maketrans({
    "‘": "'", "’": "'", "“": '"', "”": '"',
    "–": "-", "—": "-", "…": "...",
    "{": "(", "}": ")", "_": "-", "`": "'", "~": "-", "|": "/", "\\": "/",
})


def for_c64(text):
    text = unicodedata.normalize("NFKD", text.translate(PUNCTUATION))
    text = text.encode("ascii", "ignore").decode().replace("*", "")
    lines = []
    for paragraph in text.splitlines():
        lines.extend(textwrap.wrap(paragraph, WIDTH))
    return "\n".join(lines)[:MAX_CHARS].rstrip()


def ask_llm(question, args):
    payload = {
        "model": args.model,
        "messages": [
            {"role": "system", "content": SYSTEM_PROMPT},
            {"role": "user", "content": question},
        ],
        "max_tokens": 150,
    }
    request = urllib.request.Request(
        args.llm_url.rstrip("/") + "/chat/completions",
        data=json.dumps(payload).encode(),
        headers={"Content-Type": "application/json"},
    )
    with urllib.request.urlopen(request, timeout=100) as response:
        return json.load(response)["choices"][0]["message"]["content"]


def make_handler(args):
    class Handler(BaseHTTPRequestHandler):
        timeout = 30

        def reply(self, status, text):
            body = for_c64(text).encode("ascii")
            head = (
                f"HTTP/1.0 {status} {self.responses[status][0]}\r\n"
                "Content-Type: text/plain\r\n"
                f"Content-Length: {len(body)}\r\n\r\n"
            ).encode("ascii")
            self.log_request(status)
            self.wfile.write(head + body)   # one write, kind to VICE

        def do_POST(self):
            if self.path == "/clear":
                return self.clear()
            if self.path != "/ask":
                return self.reply(404, "Not found")
            try:
                length = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                length = -1
            if not 0 < length <= MAX_QUESTION:
                return self.reply(400, "Bad question length")

            question = self.rfile.read(length).decode("ascii", "replace")
            print("Q:", question, flush=True)
            try:
                answer = ask_llm(question, args)
            except Exception as error:
                print("LLM error:", error, flush=True)
                return self.reply(502, "The LLM did not answer")
            print("A:", answer, flush=True)
            self.reply(200, answer)

        def clear(self):
            # Start a new conversation. This server keeps no history, so
            # there is nothing to do. A server with chat memory would begin
            # a new conversation here, and could keep the old one for later.
            # Any request body is ignored.
            try:
                length = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                length = 0
            if 0 < length <= MAX_QUESTION:
                self.rfile.read(length)
            print("Starting new conversation", flush=True)
            self.reply(204, "")

    return Handler


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1",
                        help="use 0.0.0.0 to accept a real C64 on your network")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--llm-url", default="http://localhost:11434/v1")
    parser.add_argument("--model", default="llama3.2")
    args = parser.parse_args()

    server = ThreadingHTTPServer((args.host, args.port), make_handler(args))
    print(f"ASK proxy on {args.host}:{args.port}, model {args.model}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
