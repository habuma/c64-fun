# ask-command

A Commodore 64 BASIC wedge, written with [Oscar64](https://github.com/drmortalwombat/oscar64), that adds an `ASK` command to BASIC V2. `ASK` sends a question over the network from a [Commodore 64 Ultimate](https://commodore.net/computer/) (C64U) and prints the answer.

```
RUN
ASK COMMAND INSTALLED.

READY.
ASK "WHY IS THE SKY BLUE?"
The sky looks blue because air molecules scatter shorter (blue) wavelengths of sunlight more than longer wavelengths (Rayleigh scattering).

READY.
```

![The ASK command answering a question on a Commodore 64 Ultimate](images/c64u-screenshot.png)

## How it works

`ASK` sends the question as an HTTP POST with a JSON body:

```json
{"question": "why is the sky blue?"}
```

It expects a JSON response with a string `answer` property, which it prints:

```json
{"answer": "The sky looks blue because air molecules scatter shorter (blue) wavelengths..."}
```

The C64 doesn't do the networking itself. The C64U firmware (3.15 or later) has an HTTP client that programs control through the Ultimate Command Interface (UCI), at `$DF1C`-`$DF1F`. The firmware handles the connection, headers and JSON; the program builds the request body and reads the answer back. This uses the [ultimate-uci-oscar64](https://github.com/xahmol/ultimate-uci-oscar64) library (version 1.4.6, in `lib/`).

The wedge hooks BASIC's "execute statement" vector at `$0308`. For `ASK`, it saves BASIC's zero page (`$02-$8F`), calls the C function `ask_command()`, and restores it. All other statements go to the original handler.

The program stays where it loads. To protect it, the installer moves the start of BASIC memory to `$2601`, leaving about 7.5K less memory for BASIC (about 30K remains). **Installing erases any BASIC program in memory**, so install the wedge before loading or typing your program.

## Running the server

`ASK` needs a server to answer its questions. The `server/` folder holds one: a Spring Boot and [Spring AI](https://spring.io/projects/spring-ai) app that sends each question to an OpenAI model and returns the reply. Its system prompt asks the model to keep answers brief and to avoid characters the C64 can't display. Start the server before using `ASK`.

### Requirements

- Java 25. The Gradle wrapper (`gradlew`) downloads Gradle itself.
- An [OpenAI API key](https://platform.openai.com/api-keys)

### Starting it

From the `server/` folder:

```sh
export SPRING_AI_OPENAI_API_KEY=<your-api-key>
./gradlew bootRun
```

The server listens on port 8080, on all network interfaces, at `/ask`. To use a model other than Spring AI's default, also set `SPRING_AI_OPENAI_CHAT_OPTIONS_MODEL` to its name.

To check that it works before trying it from the C64, run this from another terminal:

```sh
curl -X POST -H 'Content-Type: application/json' \
     -d '{"question": "why is the sky blue?"}' \
     http://localhost:8080/ask
```

It should print `{"answer":"..."}`. Each question is also logged to the server's console.

To run it as a jar instead:

```sh
./gradlew bootJar
java -jar build/libs/c64-ask-server-0.0.1-SNAPSHOT.jar
```

`./gradlew build` also works, but its test starts the app, so it fails unless the API key is set.

### Pointing ASK at the server

The server's URL is compiled into the C64 program, in `src/main.c`:

```c
#define ASK_URL "http://192.168.4.197:8080/ask"
```

Change the address to the LAN IP address of the computer running the server, then rebuild the C64 program. On macOS, `ipconfig getifaddr en0` shows it. `localhost` doesn't work here, because to the C64U it means the C64U itself.

- **`http://` only.** The firmware accepts `https://` URLs but connects to port 443 without TLS, so they don't work.
- **The C64U must be able to reach the server**, usually on the same local network. If your computer has a firewall, allow incoming connections to Java on port 8080. macOS may ask about this the first time the server starts.
- **Status codes are ignored** if the response has an `answer`. Otherwise the program prints `Couldn't read "answer".` and the HTTP status code.

## Using the command

```basic
ASK "WHY IS THE SKY BLUE?"
10 ASK "WHAT IS A SID CHIP?":PRINT "DONE"
```

- The question must be a quoted string literal of up to 255 characters. As in BASIC, the closing quote is optional at the end of a line. Variables and expressions such as `ASK Q$` aren't supported and give `?SYNTAX ERROR`.
- Letters, digits, spaces and most punctuation are sent. Unshifted letters are sent as lowercase, and shifted letters as uppercase. Other characters (graphics symbols, `"`, `\`) give `?UNSUPPORTED CHARACTER OR TOO LONG`.
- `ASK` switches the screen to the lowercase character set so mixed-case answers read normally. Characters in the answer that aren't plain ASCII print as `?`.
- After `THEN`, a colon is required: `IF X THEN:ASK "HI"`. BASIC bypasses the wedge's hook in `IF X THEN ASK "HI"`.

## Building

### Requirements

- Oscar64 (tested with 1.32.273)
- [VICE](https://vice-emu.sourceforge.io/), for the `x64sc` emulator and the `c1541` disk tool
- Optional: VS Code with the [VS64](https://marketplace.visualstudio.com/items?itemName=rosc.vs64) extension

### VS Code

Open the project folder and run **Terminal > Run Build Task** (`Cmd+Shift+B` on macOS, `Ctrl+Shift+B` elsewhere). The program is written to `build/ask.prg`. The settings are in `project-config.json`.

### Command line

From the project folder:

```sh
mkdir -p build
oscar64 -tf=prg -O2 -i=lib/ultimate-uci-oscar64/include -o=build/ask.prg src/main.c
```

Compile only `src/main.c`. Each header, the project's and the library's, pulls in its own `.c` file, so listing those too causes duplicate-definition errors.

Code, data, heap and C stack must fit below `BASIC_START` (`$2600`). If the program grows past that, the build fails; raise `BASIC_START` in `src/main.c`, and BASIC loses the same amount of memory.

Editors that check the code with clang may report errors for `__asm` and `__export`. These are Oscar64 extensions and compile normally.

### Source files

| File | Contents |
| --- | --- |
| `src/main.c` | The `ASK` command: reading the question, `ASK_URL`, `BASIC_START` and the installer |
| `src/wedge.c` | The hook into BASIC, in assembly, and the code that installs it |
| `src/http_post.c` | Sending a JSON POST through the C64U's HTTP client and printing the `answer` |

## Running in VICE

VICE doesn't emulate the Ultimate Command Interface, so it can't send questions. It is still useful for testing the wedge itself: installing it, parsing `ASK` and error handling. After a 5-second wait for the interface, `ASK` prints:

```
Ultimate Command Interface not found.
Enable it in the Ultimate menu.
```

To load and run the program:

```sh
x64sc -autostart build/ask.prg
```

Then type `ASK "HELLO"`. In VS Code, you can also press `F5` with the **Launch Vice** configuration selected. VS64 may need the path to VICE set in its extension settings.

## Running on the Commodore 64 Ultimate

### Requirements

- C64U firmware 3.15 or later, for the HTTP client
- The C64U connected to a network that can reach your server
- The server running, with `ASK_URL` pointing at it (see [Running the server](#running-the-server))

The program turns on the Ultimate Command Interface itself if needed. If you see `Ultimate Command Interface not found.`, enable the **Command Interface** in the Ultimate menu.

### Over the network

The C64U's REST API can run a program sent from your computer. Make sure its web service is enabled in the Ultimate menu, note the C64U's IP address, then:

```sh
curl --fail-with-body -sS -X POST \
     -H 'Content-Type: application/octet-stream' \
     --data-binary @build/ask.prg \
     http://<c64u-address>/v1/runners:run_prg
```

The C64U resets, loads and runs the program, then shows `ASK COMMAND INSTALLED.` and `READY.`

In VS Code, the **run on C64U** task (**Terminal > Run Task**) builds and sends `build/ask.prg` this way, and **reset C64U** resets the machine. Both use the address `192.168.6.64`; change it in `.vscode/tasks.json` to match yours.

### From a USB stick

1. Copy the `.prg` to a USB stick and insert it in the C64U.
2. Open the Ultimate menu, select the file and choose **Run**.

To keep it on a disk image instead:

```sh
c1541 -format "ask command,01" d64 build/ask.d64 -write build/ask.prg ask
```

Mount the `.d64` on drive 8 in the Ultimate menu, then type `LOAD"ASK",8` and `RUN`.

## Notes

- **Loading BASIC programs:** after installing, use `LOAD"NAME",8`, which loads at the new start of BASIC. `LOAD"NAME",8,1` loads a program at its saved address. For one saved from the usual `$0801`, that overwrites the wedge.
- **Saved programs:** a program that uses `ASK` needs the wedge installed before it runs.
- **Removing the wedge:** reset or power-cycle the C64.
- **Compatibility:** other software that hooks `$0308` or uses the memory from `$0801` to `$25FF` may conflict with the wedge.

## AI Disclaimer

At one time--a very long time ago--I was much more skilled at working with a Commodore 64. But that space in my mind was cleared out over time and replaced with other things. What's more, I never wrote C code for a Commodore 64 back then, so that aspect of developing for Commodore 64 is all new to me.

Therefore, as I reacquaint myself with the C64 and learn how to write C programs for a C64, I am leaning on Claude Code to help me sort out how it works.
