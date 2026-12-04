# ask

`ASK` is a new BASIC command for the Commodore 64. You type a question at the
`READY.` prompt, and an LLM (a large language model, the kind of AI behind
chat assistants) answers on the C64's screen:

```
READY.
ASK WHAT IS A SPRITE?
A SPRITE IS A SMALL MOVABLE IMAGE THAT
THE VIC-II CHIP DRAWS OVER THE SCREEN.

READY.
```

The C64 can't talk to an LLM by itself, so `ASK` sends the question over the
network to a small server, and that server asks the LLM. The server can run on
any computer the C64 can reach by IP address.

A stock C64 has no networking, so `ASK` gets it from the
[c64sockets](../c64sockets/README.md) library in this repo. c64sockets gives C
programs on the C64 TCP connections and simple HTTP requests, through whichever
network hardware is present: a WiC64 cartridge, the built-in networking of a
C64 Ultimate, an RR-Net Ethernet cartridge, or a Wi-Fi modem. `ASK` makes one
HTTP request per question and leaves the hardware details to the library. You
choose which hardware drivers to include when you build.

This folder has the C64 program, in [`src/main.c`](src/main.c), and a sample
server, in [`proxy/ask_proxy.py`](proxy/ask_proxy.py). The sample is a minimal
Python server that passes questions to an LLM running in Ollama. It isn't
required: any server that answers HTTP `POST` requests on an `/ask` endpoint can
take its place, written in any language and using any LLM. [The `/ask`
endpoint](#the-ask-endpoint) describes what such a server must do, and [the
`/clear` endpoint](#the-clear-endpoint) covers the optional request that starts
a new conversation.

## What a BASIC wedge is

BASIC V2, the language behind the C64's `READY.` prompt, has a fixed set of
commands. Type anything else and you get `?SYNTAX ERROR`. A *wedge* is a small
program that hooks into the BASIC interpreter so it recognizes a new keyword and
runs your own code for it. Everything else still goes to BASIC as usual.

This program is a wedge. Once it's installed, `ASK` behaves like a built-in
command: it works at the `READY.` prompt and inside BASIC programs, and it can
share a line with other statements. It's built on the
[`basic-wedge`](../basic-wedge) project, which adds a simpler `HELLO` command
and explains the technique in more detail.

## Try it in VICE

[VICE](https://vice-emu.sourceforge.io/) is a free C64 emulator. Its WiC64
module (a Wi-Fi cartridge for the C64) gives the emulated C64 a network
connection through your computer, so you need no C64 hardware.

You need:

- [Oscar64](https://github.com/drmortalwombat/oscar64), the C compiler, and
  VICE. On macOS: `brew install oscar64 vice`.
- [Ollama](https://ollama.com/), which runs an LLM on your own computer. The
  sample server sends every question to it, so it must be running before you
  ask anything. On macOS: `brew install ollama`, or install the Ollama app.
- Python 3. The sample server uses only the standard library.

Then:

1. Start Ollama and download the model the sample server uses. If you installed
   the Ollama app, opening it starts Ollama; otherwise run `ollama serve` in its
   own terminal and leave it running. Then, in another terminal:
   ```sh
   ollama pull llama3.2
   ollama run llama3.2 "Say hello"
   ```
   If the second command prints an answer, Ollama is ready. The download is
   about 2 GB and only happens once.
2. Start the sample server in another terminal. It listens on port 8080 and
   sends questions to Ollama:
   ```sh
   python3 proxy/ask_proxy.py
   ```
3. Build the C64 program and start it in VICE from another terminal:
   ```sh
   mkdir -p build
   oscar64 -n -tf=prg -O2 -o=build/ask.prg src/main.c
   x64sc -userportdevice 23 -autostartprgmode 1 build/ask.prg
   ```
   `-userportdevice 23` turns on VICE's WiC64 module.
4. The C64 prints `ASK COMMAND INSTALLED.` and the server it will use. At the
   `READY.` prompt, type `ASK TELL ME A JOKE`.

If the C64 prints `SERVER ERROR 502` and `THE LLM DID NOT ANSWER`, the sample
server is running but can't reach Ollama. Check that Ollama is running and that
the model is downloaded.

The server prints each question and answer, which helps when something doesn't
work.

## Using ASK

| Type | What it does |
|---|---|
| `ASK TELL ME A JOKE` | Asks the rest of the line |
| `ASK "TELL ME A JOKE":PRINT "DONE"` | Quoted, so more statements can follow on the line |
| `ASK SETSERVER 192.168.1.20:8080` | Uses the server at that address. The port defaults to 8080 |
| `ASK SETSERVER` | Shows the server it uses |
| `ASK CLEAR` | Starts a new conversation |

The server starts as `127.0.0.1:8080`. In VICE that means your own computer.
The address can also be a host name, except with the Ethernet driver, which has
no DNS. The setting is lost when the C64 resets.

### Starting a new conversation

A server can remember the conversation, so that a follow-up such as
`ASK WHY?` builds on the questions before it. `ASK CLEAR` tells the server to
start a new conversation: questions after it don't build on earlier ones. It
prints `STARTING NEW CONVERSATION`.

It doesn't necessarily delete the old conversation. What happens to it is up to
the server: one that supports sessions could keep it so you can return to it
later, and another could discard it. The included sample server keeps no
history, so for it `ASK CLEAR` changes nothing.

Unlike a question, `ASK CLEAR` can be followed by more statements without
quotes, as in `ASK CLEAR:PRINT "READY FOR A NEW TOPIC"`. In quotes,
`ASK "CLEAR"` is sent to the LLM as a question.

`ASK` also works in programs:

```basic
10 PRINT "ASKING..."
20 ASK "WHAT IS THE CAPITAL OF FRANCE?"
30 PRINT "DONE"
```

The question has to be written out in the statement. `ASK` can't take it from a
variable such as `Q$` yet.

While it waits for an answer, `ASK` holds the C64 for up to two minutes. If
something goes wrong, it prints one of these:

| Message | Meaning |
|---|---|
| `NO NETWORK DEVICE` | No supported network hardware was found. In VICE, check `-userportdevice 23` |
| `CANNOT REACH SERVER` | Nothing answered at the server address. Is the server running? Check `ASK SETSERVER` |
| `NO ANSWER (TIMEOUT)` | The server took more than two minutes |
| `SERVER ERROR` and a code | The server answered with an error, such as `502` when the LLM didn't answer, or `404` from `ASK CLEAR` when the server has no `/clear` endpoint. The server's message follows |
| `(CUT SHORT)` | The answer was longer than 800 characters, so the end is missing |
| `QUESTION TOO LONG` | The question is more than about 90 characters |

## How it works

![ASK architecture: on the C64, the ASK wedge uses the c64sockets library to send the question as an HTTP POST to /ask. The included ask_proxy.py, or any other server with that endpoint, asks an LLM and returns short plain text.](images/ask-architecture.svg)

There are three parts, and each one only knows about the next:

1. **The C64** runs the wedge, which sends the question as an HTTP request to
   the `/ask` endpoint of a server.
2. **The `/ask` server** receives the question, asks an LLM, and returns a short
   plain-text answer the C64 can print.
3. **The LLM** writes the answer. Which LLM is entirely up to the server.

The C64 never talks to the LLM directly, for good reasons:

- A 1 MHz 6502 can't realistically do the encryption (TLS) that HTTPS needs,
  and LLM APIs require HTTPS.
- API keys stay on the server, not on a floppy.
- The server can shape the answer for a 40-column screen: plain ASCII, short
  lines, no markdown or emoji.

### On the C64

When BASIC runs a statement, it first jumps through a vector in memory at
`$0308`. The wedge points that vector at its own code, which checks whether the
statement starts with `ASK`. If not, it hands the statement back to BASIC. If it
does:

1. The wedge saves BASIC's working memory (its zero page) and calls the C
   function `ask_command()`.
2. That function reads the rest of the line. BASIC has already replaced keywords
   in it with one-byte codes, so `TELL ME TO STOP` holds the code for `TO`; the
   wedge turns those back into words. It then converts the question from the
   C64's character set, PETSCII, to ordinary ASCII text in lowercase.
3. It sends the question as an HTTP `POST` to `http://<server>/ask` and waits
   for the reply.
4. It prints the reply, restores BASIC's memory, and lets BASIC carry on with
   the next statement.

The networking comes from the [c64sockets](../c64sockets/README.md) library in
this repo. Its `c64http` part makes the HTTP request, and its sockets layer
sends the bytes through whichever network hardware the C64 has: a WiC64, the
built-in networking of a C64 Ultimate (UCI), an RR-Net Ethernet cartridge, or a
Wi-Fi modem. `ASK` itself doesn't know which one it's using. The build above
includes the two default drivers, UCI for a C64 Ultimate and WiC64 for VICE,
so the same program works on both. [Real hardware](#real-hardware) covers the
others. In VICE, `ASK` takes about 3 seconds to install, while it checks for a
C64 Ultimate first; build with `-dNET_WIC64` to skip that.

Installing the wedge moves the start of BASIC memory up, to protect the
program's code. That **erases any BASIC program in memory**, so install `ASK`
before loading or typing your program. BASIC keeps about 21K of memory with the
two default drivers, about 22K with one, and down to about 10K with all four.

### The `/ask` endpoint

Any server that does the following works with `ASK`:

- Accept `POST /ask` with the question as the request body, in plain text. It
  arrives as lowercase ASCII, up to about 90 characters.
- Reply with status `200` and plain ASCII text, with a `Content-Length` header.
- Keep the reply under 800 characters, in lines of at most 39 characters. A full
  40 would leave a blank line after each line on the C64.
- Send the reply in one write if possible. VICE's WiC64 emulation can lose data
  that arrives in pieces with pauses between them (see
  [c64sockets](../c64sockets/README.md#known-problem-in-vice-310)).

The C64 prints lowercase letters as uppercase, so the server doesn't need to
change case. A status other than `200` is shown as `SERVER ERROR` with the code,
followed by the text of the reply.

### The `/clear` endpoint

`ASK CLEAR` sends `POST /clear` with an empty body. The server should start a
new conversation, so later questions don't build on earlier ones, and reply
with any `2xx` status, such as `204 No Content`. The C64 ignores the body of a
`2xx` reply and prints `STARTING NEW CONVERSATION`; any other status is shown
as `SERVER ERROR`.

Starting a new conversation doesn't have to delete the old one. A server that
supports sessions can keep it. A server without conversation memory can simply
reply `204`. The endpoint is optional: without it, `ASK` still works and only
`ASK CLEAR` fails.

The C64 sends no client ID, so a server that keeps conversations for more than
one C64 has to tell them apart some other way, for example by client address.

### The included server: `ask_proxy.py`

[`proxy/ask_proxy.py`](proxy/ask_proxy.py) is a deliberately simple server, a
starting point rather than the only option. It's about 100 lines of Python with
no dependencies, and it:

- listens on `127.0.0.1:8080` for `POST /ask`
- sends each question to an LLM through an OpenAI-compatible chat API. By
  default that's Ollama on your own computer, with the `llama3.2` model
- asks the LLM, through a system prompt, for plain text under 60 words
- removes characters the C64 can't show, wraps the text at 39 columns and cuts
  it at 700 characters
- answers each question on its own, with no memory of earlier ones
- accepts `POST /clear` and replies `204 No Content`. With no memory, there is
  nothing for it to change

Its options:

| Option | Default | What it does |
|---|---|---|
| `--port` | `8080` | The port to listen on |
| `--host` | `127.0.0.1` | The address to listen on. Use `0.0.0.0` for a real C64 on your network (see the warning below) |
| `--llm-url` | `http://localhost:11434/v1` | Any OpenAI-compatible API that needs no API key |
| `--model` | `llama3.2` | The model to ask |

By default the server accepts connections only from your own computer. With
`--host 0.0.0.0`, **anyone on your network** can use it, and through it your
LLM, because there is no password.

### Using a different server

Because the C64 only knows about the `/ask` endpoint, you can replace the
server without changing anything on the C64. For example, a
[Spring AI](https://spring.io/projects/spring-ai) app could:

- use any LLM, including cloud models that need an API key, which stays on the
  server
- add **chat memory**, so follow-up questions like `ASK WHY?` make sense. The
  C64 sends only the question, so the server has to keep the conversation
  itself, for example per client address. Its `/clear` endpoint would then
  start a new conversation, and could keep the old one for later
- give the LLM tools, or a personality, through its system prompt
- add PETSCII color codes to the answer, like the ones in [`petscii`](../petscii)

Point `ASK` at it with `ASK SETSERVER <address>:<port>`.

## Real hardware

`ASK` should work on real hardware, but that is **untested**.

- **Build it as usual.** The default build includes the UCI driver for the C64
  Ultimate, as well as WiC64. On firmware 3.15 and later, `ASK` switches on the
  Ultimate's **Command Interface** itself; on older firmware, enable it in the
  Ultimate's menu. For other hardware, or to save memory, choose drivers with
  `-dNET_...` switches; the [c64sockets](../c64sockets/README.md) README lists
  them. For example, a C64 Ultimate-only build:
  ```sh
  oscar64 -n -tf=prg -O2 -dNET_UCI -o=build/ask.prg src/main.c
  ```
- **Let the C64 reach the server.** Start the server with `--host 0.0.0.0`, then
  on the C64 type `ASK SETSERVER <the server's IP address>:8080`.

## Limits

- A question can be about 90 characters, and the C64's screen editor allows 80
  per line.
- Without quotes, BASIC turns keywords in the line into one-byte codes before
  `ASK` sees them. `ASK` turns them back into words, except `PRINT`: BASIC
  stores `PRINT` and `?` as the same code, so a typed `PRINT` arrives as `?`.
  Put the question in quotes to send it exactly as typed.
- `ASK` waits up to two minutes for an answer, and `STOP` doesn't interrupt it.
- After `THEN`, write `THEN:ASK`. BASIC skips the wedge's hook after `THEN`.
- `ASK` can't take its question from a variable yet.
- Build from the command line. The VS Code build hasn't been tried.
