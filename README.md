# C64 Fun

My origin story as a software developer began with a Commodore 64. Although I do much more modern development these days in Java, Spring, and AI, there's still a special place for that old beige bread bin that set me on the career path I've chosen.

I now own a [Commodore 64 Ultimate](https://commodore.net/computer/) which is an amazing machine. It's built on modern hardware and has a few capabilities that didn't even exist in 1982. But fundamentally it's still very much a Commodore 64.

I've been tinkering with ways to blend modern software development with retro-computing on the Commodore 64. This repository is where I'll put some of my experiments. I hope you enjoy.

## What this project is about

This repo has two goals, and they meet in the middle.

**1. Develop for a 1982 computer the way we develop software today.** Write C or BASIC as plain-text files in VS Code and build them on a Mac. Run the result in [VICE](https://vice-emu.sourceforge.io/), a free program that emulates a C64 on a modern computer, and step through C code with breakpoints. Then let an AI agent do the work: [Claude Code](https://claude.com/claude-code), Anthropic's coding agent, can build a program and run it in VICE or on real hardware, such as a C64 Ultimate on the network. It does this through MCP servers. [MCP](https://modelcontextprotocol.io/) (Model Context Protocol) is a standard way to give an AI agent tools for working with other systems, and an MCP server is a small program that provides those tools. A C64 is a small machine you can understand completely, which makes it a good place to see what modern tooling and agentic AI can do.

**2. Put AI on a Commodore 64.** A C64 starts up in BASIC V2, the built-in programming language behind the `READY.` prompt. The [`ask`](ask) project adds a new BASIC command to it:

```
READY.
ASK "WHAT IS A SPRITE?"
A SPRITE IS A SMALL MOVABLE IMAGE THE
VIC-II CHIP DRAWS OVER THE SCREEN...

READY.
```

You type a question at the `READY.` prompt and an LLM (large language model, the kind of AI model behind Claude) answers on the C64's screen.

MCP runs through both halves. It's how an AI agent gets hands on real systems, and here those systems are a C64 Ultimate and VICE. The project is a hands-on way to learn how agentic AI and MCP fit together, using a machine I already know well.

## How it works

### The development loop

![The development loop: VS Code builds C with oscar64, or BASIC with petcat, into a program file, which runs in VICE or on a C64 Ultimate. Claude Code drives both through MCP servers.](docs/images/dev-loop.svg)

- **VS64** is a VS Code extension for C64 development. It runs the build for both C and BASIC and starts programs in VICE. For C, it attaches a debugger so you can use breakpoints. Each project here includes its `.vscode` folder and `project-config.json`, so build (`Cmd+Shift+B`) and debug (`F5`) work as soon as you open the folder.
- **Oscar64** is a C compiler for the 6502, the C64's processor. It turns `src/main.c` into a `.prg`, the C64's program file format. A program can also be packaged in a `.d64`, an image of a whole floppy disk.
- **petcat** does the same job for BASIC. The C64 uses its own character set, PETSCII, which includes codes for colors and screen control as well as letters. You can't type those codes in a modern editor, so the source, `src/main.bas`, names them in braces, like `{clear}` and `{red}`. petcat turns each name into its PETSCII byte. Because the source is an ordinary text file, it works with Git and any editor. The [`petscii`](petscii) project shows how.
- **VICE** runs the program. Its C64 emulator is `x64sc`, and it also includes tools such as petcat and `c1541`, which makes `.d64` disk images. VICE has a *binary monitor*: a debugging connection (port 6502) that other programs can use to load programs, set breakpoints and read memory.
- **The C64 Ultimate** (C64U) is the modern C64 from the introduction. It has Ethernet and Wi-Fi, and a [REST API](https://1541u-documentation.readthedocs.io/en/master/api/api_calls.html) that can run programs, mount disk images, read and write memory, and reset the machine.
- **MCP servers** for the C64U and for VICE (listed below) wrap the C64U's REST API and VICE's binary monitor as tools. Claude Code can then build, deploy, run and inspect a program while you describe what you want.

### The `ASK` command

![How ASK works: on a C64, real or in VICE, the ASK wedge sends the question as an HTTP POST to an /ask server using the c64sockets library. The sample Python proxy, or your own server such as a Spring AI app, asks an LLM, locally or in the cloud, and returns short plain text.](docs/images/ask-pipeline.svg)

`ASK` works end to end in VICE. It has three parts:

1. **A BASIC wedge.** BASIC V2 has a fixed set of commands. A *wedge* is a small program that hooks the BASIC interpreter so it recognizes a new keyword and runs our code instead of printing `?SYNTAX ERROR`. The [`basic-wedge`](basic-wedge) project shows the technique with `HELLO`; [`ask`](ask) uses it for `ASK`, which reads the question from the line, sends it, and prints the answer.
2. **Networking from the C64.** A stock C64 has no network, and the add-on hardware that provides one comes in very different kinds. The [`c64sockets`](c64sockets) library in this repo gives C programs a small, Berkeley-style sockets interface, plus simple HTTP. It detects the hardware when the program starts and passes every call to a driver for it: a WiC64 Wi-Fi cartridge (which VICE emulates), the built-in networking of a C64 Ultimate, an RR-Net Ethernet cartridge, or a Wi-Fi modem. `ASK` sends each question as an HTTP `POST` to an `/ask` endpoint.
3. **An `/ask` server.** It receives the question, asks an LLM, and sends back short plain text the C64 can print. The project includes a sample server, a short Python program that passes questions to an LLM running locally in [Ollama](https://ollama.com/). Any server with a `POST /ask` endpoint can replace it, such as a [Spring AI](https://spring.io/projects/spring-ai) app that uses a cloud LLM and remembers the conversation. A server sits in between because:
   - a 1 MHz 6502 can't realistically do the encryption (TLS) that HTTPS needs, and LLM APIs require HTTPS
   - API keys stay on the server, not on a floppy
   - the server can keep answers short and convert them to text the C64 can display: plain ASCII in lines of at most 39 characters, with no markdown or emoji. It could even add PETSCII color codes, the same ones the [`petscii`](petscii) project uses.

The [`ask`](ask) README covers setup, usage and the `/ask` endpoint in detail.

### Status

| Piece | Status |
|---|---|
| Write, build and debug C for the C64 in VS Code + VICE | Working ([`c-sprite`](c-sprite), [`c-sprite-multicolor`](c-sprite-multicolor)) |
| Keep BASIC as plain text, including PETSCII control codes, and build it | Working ([`petscii`](petscii)) |
| Deploy to the C64U through its REST API and MCP servers from Claude Code | Working (tools listed below) |
| Custom BASIC command written in C | Working: `HELLO` ([`basic-wedge`](basic-wedge)) |
| Pass a string argument to the command (`ASK "..."`) | Working ([`ask`](ask)) |
| TCP and HTTP from a C program on the C64 | Working in VICE with the WiC64 driver ([`c64sockets`](c64sockets)). The UCI, Ethernet and modem drivers are written but untested on hardware |
| `/ask` server | Working: a sample Python server for Ollama ([`ask/proxy`](ask/proxy)) |
| `ASK` end to end | Working in VICE ([`ask`](ask)). Not yet tried on a C64 Ultimate |

## What's in this repo

The projects are listed in a sensible order to read them in, from simplest to most involved.

| Project | Language | What it shows |
|---|---|---|
| [`petscii`](petscii) | BASIC | A two-line "hello world" that prints `HELLO` in red and `WORLD!` in white. The source is plain text, and names like `{clear}` and `{red}` become PETSCII control codes when it's built. The README traces those bytes through `LIST` and a hex dump of the `.prg`. It needs only VICE. |
| [`c-sprite`](c-sprite) | C | The classic balloon sprite from the C64 manual, rewritten in C. A good first build to check your C toolchain. |
| [`c-sprite-multicolor`](c-sprite-multicolor) | C | The same demo with a multicolor sprite: a white balloon with a red and blue Commodore logo. Shows how 2-bit multicolor sprite data works. |
| [`basic-wedge`](basic-wedge) | C + 6502 assembly | Adds a `HELLO` command to BASIC V2. Assembly hooks the interpreter and C runs the command. It's the foundation for `ASK`. |
| [`c64sockets`](c64sockets) | C | A small, Berkeley-style sockets library with HTTP on top. It detects the C64's network hardware (WiC64, C64 Ultimate, RR-Net or a Wi-Fi modem) and passes each call to a driver for it. |
| [`ask`](ask) | C + 6502 assembly, Python | The `ASK` command: a BASIC wedge that sends your question to an LLM through c64sockets and an `/ask` server, and prints the answer. Includes a sample server for Ollama. |

The first four cover the pieces `ASK` needs: printing text in BASIC (`petscii`), C on the C64 (`c-sprite`, `c-sprite-multicolor`), and adding a BASIC command written in C (`basic-wedge`). `c64sockets` adds networking, and `ask` puts them all together.

Each project has its own README with build, run and deploy steps, including the C64 Ultimate and other real hardware.

## Trying it yourself

### Path 1: emulator only (no C64 required)

1. Install the toolchain. On macOS: `brew install oscar64 vice`. VICE alone is enough for the BASIC example.
2. Build and run the BASIC example. `petcat` expects lowercase source, hence the `tr` (the [`petscii`](petscii) README explains why):
   ```sh
   cd petscii
   mkdir -p build
   tr 'A-Z' 'a-z' < src/main.bas | petcat -w2 -o build/petscii.prg
   x64sc -autostart build/petscii.prg
   ```
3. Build and run a C demo:
   ```sh
   cd c-sprite
   mkdir -p build
   oscar64 -n -tf=prg -o=build/c-sprite.prg src/main.c
   x64sc build/c-sprite.prg
   ```
4. For editing and debugging, install VS Code and the [VS64](https://marketplace.visualstudio.com/items?itemName=rosc.vs64) extension, open a project folder, and press `F5`. Set a breakpoint in `main.c` and watch the sprite stop mid-bounce.
5. Try `ASK`. It also needs [Ollama](https://ollama.com/) and Python 3 on your computer; follow [Try it in VICE](ask/README.md#try-it-in-vice) in the `ask` README.

### Path 2: real hardware

If you have a C64 Ultimate, or a related Ultimate device with the same API (the Ultimate 64 board or the 1541 Ultimate cartridge), you can copy the `.prg` to a USB stick, or send it over the network. With the web remote control service turned on, the [REST API](https://1541u-documentation.readthedocs.io/en/master/api/api_calls.html) uploads and runs a program in one step:

```sh
curl -X POST --data-binary @build/c-sprite.prg "http://<c64u-address>/v1/runners:run_prg"
```

If you've set a network password, add `-H "X-Password: <password>"`. Running a program this way resets the machine, so anything unsaved on it is lost.

The [C64U CLI](https://github.com/fredsa/c64u) wraps these calls if you'd rather not use `curl`.

### Path 3: let an AI agent drive

Add one of the C64U or VICE MCP servers below to Claude Code, then ask it to do the work in plain English. For example:

- "Build `c-sprite-multicolor` and run it on my C64U." (or "in VICE", with a VICE MCP server; see [No hardware? Use VICE](#no-hardware-use-vice))
- "Change the balloon to bounce twice as fast, then deploy it."
- "Install the `basic-wedge` on the C64 and then type `HELLO` for me."
- "Start the `ASK` sample server, run `ask` in VICE, and ask it what a sprite is."
- "Read the sprite's X position from memory while it's running."

Watching an agent compile, deploy and check results on a 40-year-old machine is a good way to understand what MCP actually adds.

## No hardware? Use VICE

You can follow the whole project, `ASK` included, in the VICE emulator. Only one piece differs from real hardware: which network device the C64 uses.

### What works the same

| Step | On a C64 Ultimate | In VICE |
|---|---|---|
| Write, build and debug C | VS64 + Oscar64 | The same |
| Build plain-text BASIC | VS64 or petcat | The same |
| Deploy and run from Claude Code | C64U MCP servers, over the C64U REST API | VICE MCP servers, over VICE's binary monitor (start VICE with `x64sc -binarymonitor`) |
| BASIC wedges (`HELLO` and `ASK`) | Runs as-is | Runs as-is. It's pure C64 code. |
| The `/ask` server | Runs on any computer the C64 can reach | The same |

Through VICE's binary monitor, an agent can still load and run programs, reset the machine, and read and write memory. The tools have different names, but the steps are the same: build, deploy, run, inspect.

### What's different: networking

VICE doesn't emulate the C64 Ultimate's networking (UCI), but it does emulate a WiC64 Wi-Fi cartridge, which connects the emulated C64 to the network through your computer. [`c64sockets`](c64sockets) has a driver for each, and a plain build includes both, so the same program runs on either:

| | On a C64 Ultimate | In VICE |
|---|---|---|
| Network device | Built-in networking (UCI). On firmware 3.15+ it's switched on automatically; on older firmware, enable **Command Interface** in its menu | Emulated WiC64. Start VICE with `-userportdevice 23` |
| Build switch | None needed: UCI is a default | None needed: WiC64 is a default |
| Tested | Not yet | Yes |

The `ASK` code, the `/ask` server and everything else stay the same. The [`ask`](ask) README has the steps for both.

## Ideas for experiments

Some starting points, from easy to hard:

- **Write your own BASIC program.** Copy `petscii/src/main.bas` and try more control codes: other colors, reverse video, cursor movement. Check the code names with `petcat` first, since they differ between tools.
- **Change the sprite.** Redraw the balloon data in `c-sprite-multicolor/src/main.c` using the ASCII art beside each row as a guide, or add a second sprite.
- **Change what `HELLO` does.** It's one C function: `hello_command()` in `basic-wedge/src/main.c`. Make it change the border color or play a sound.
- **Add a second command.** Copy the pattern in the wedge to add something like `BORDER` or `CLS`. Remember that BASIC stores keywords as single-byte tokens, so avoid names that contain words like `TO` or `ON`.
- **Read an argument.** Make `HELLO 5` print five times, or `SAY "TEXT"` print a string. `ask/src/main.c` shows how `ASK` reads its question.
- **Combine projects.** A `SPRITE` command that starts the balloon from BASIC.
- **Talk to the network.** Use [`c64sockets`](c64sockets) in your own program: fetch a page from a local web server with `http_get` and print it.
- **Write your own `/ask` server.** Replace the sample with a Spring AI (or any other) app that uses a different LLM, remembers the conversation so follow-up questions work, or colors its answers with PETSCII codes like the ones in [`petscii`](petscii).
- **Let `ASK` take a variable.** Make `ASK Q$` send the contents of a string variable, so BASIC programs can build questions.
- **Run `ASK` on real hardware.** The default build includes the C64 Ultimate driver; point it at your server with `ASK SETSERVER`.

## My Retro-C64 Bag of Tools

Here are a few of the things I've been using and looking into using on this retro journey.

### Development Tools

- [VS64](https://marketplace.visualstudio.com/items?itemName=rosc.vs64) - Commodore 64 development environment for VS Code.

#### C Development

- [Oscar64](https://github.com/drmortalwombat/oscar64) - Optimizing C/C++ compiler for the Commodore 64.

#### Assembly Development

- [Kick Assembler](https://www.c64-wiki.com/wiki/KickAssembler) - 6502 assembler with scripting and macro capabilities.

#### Java Development

- [Java Grinder](https://github.com/mikeakohn/java_grinder) - Compiles Java bytecode to native assembly, including 6502.
- [naken_asm](https://www.mikekohn.net/micro/naken_asm.php) - Assembler used in conjunction with Java Grinder.

#### VICE Command-Line Utilities

- [petcat](https://vice-emu.sourceforge.io/vice_16.html) - Converts between plain-text BASIC source, tokenized PRG files, ASCII, and PETSCII.
- [c1541](https://vice-emu.sourceforge.io/vice_14.html) - Creates and manipulates Commodore disk images.
- [cartconv](https://vice-emu.sourceforge.io/vice_15.html) - Creates, converts, inspects, and validates cartridge images.
- [vsid](https://vice-emu.sourceforge.io/vice_2.html) - Standalone SID music player.
- [x64sc](https://vice-emu.sourceforge.io/vice_2.html) - Cycle-accurate C64 emulator with command-line support for automated execution and testing.

### VICE Emulator

- [VICE](https://vice-emu.sourceforge.io/) - Versatile Commodore emulator.

#### VICE MCP Servers

- [mcp-vice-emu](https://github.com/axewater/mcp-vice-emu) (tested)
- [ViceMCP](https://github.com/barryw/ViceMCP)
- [vice64-mcp](https://glama.ai/mcp/servers/nutshot2000/vice64-mcp)
- [vice-mcp](https://github.com/barryw/vice-mcp)

### Commodore 64 Ultimate (C64U)

#### API and Command-Line Tools

- [C64U REST API Documentation](https://1541u-documentation.readthedocs.io/en/master/api/api_calls.html)
- [C64U CLI](https://github.com/fredsa/c64u) - Command-line interface for interacting with the C64U.

#### Remote Access and Display

- [C64 Ultimate Toolbox](https://github.com/amiantos/c64-ultimate-toolbox)
- [Stream64](https://github.com/mbosschaart/Stream64)

#### C64U MCP Servers

- [Ultimate64MCP](https://github.com/mbosschaart/Ultimate64MCP)
- [C64 Ultimate Development MCP](https://github.com/azcoigreach/c64-ultimate-mcp)

### Networking Libraries

- [c64sockets](c64sockets) - This repo's own sockets and HTTP library for Oscar64, used by `ASK`. Supports WiC64, the C64 Ultimate (UCI), RR-Net Ethernet and Wi-Fi modems.

- [ultimate-uci-oscar64](https://github.com/xahmol/ultimate-uci-oscar64) - Potential HTTP and networking library for Oscar64 and the C64U.
- [libuci](https://github.com/c64uploader/libuci) - Potential TCP networking library for the C64U.
