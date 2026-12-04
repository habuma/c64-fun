# c64sockets

A small networking library for C programs on the Commodore 64, written for the
[Oscar64](https://github.com/drmortalwombat/oscar64) compiler. It gives a C64
program TCP connections and simple HTTP requests through a small,
Berkeley-style sockets interface, the same `socket`, `connect`, `read`, `write`
and `close` pattern used on modern systems. The program doesn't need to know
which network hardware the C64 has.

```c
if (net_init() == NET_OK) {                          // find the network hardware
    int s = net_socket(NET_AF_INET, NET_SOCK_STREAM, 0);
    struct net_addr server = { "192.168.1.20", 6464 };
    if (net_connect(s, &server) == NET_OK) {
        net_write(s, "HELLO\n", 6);
        int n = net_read(s, buf, sizeof(buf));
    }
    net_close(s);
}
```

The [`ASK`](../ask) command in this repo uses it to send questions to an LLM
server.

## Why it exists

A stock C64 has no networking. Network access comes from add-on hardware, and
each kind works completely differently:

- A **C64 Ultimate** (and the Ultimate 64 and Ultimate-II+) has networking
  built into its firmware. Programs reach it through a set of registers called
  the Ultimate Command Interface (UCI).
- A **WiC64** is a Wi-Fi cartridge on the user port with its own processor. The
  C64 sends it commands a byte at a time.
- An **RR-Net** cartridge is a plain Ethernet chip. It only sends and receives
  raw Ethernet frames, so the C64 has to do all of TCP/IP itself.
- A **Wi-Fi modem** pretends to be a telephone modem. The C64 talks to it over
  a serial line with `AT` commands, and "dials" a host and port.

Code written for one of these doesn't work on the others. c64sockets hides the
differences, so one program works with whichever of them is present.

## Design

![How c64sockets is layered: your program calls the Berkeley-style sockets API, optionally through c64http. Every call goes to the one driver net_init chose: the first built-in driver whose hardware answered. The four drivers are UCI, Ethernet, WiC64 and a Wi-Fi modem.](images/c64sockets-layers.svg)

### A small, familiar interface

The API copies the shape of Berkeley sockets, the interface behind networking
in C on Unix, Windows and most other systems. Anyone who has written
`socket()`, `connect()`, `read()`, `write()` and `close()` already knows how to
use it. The calls have a `net_` prefix so they can't clash with anything else.

It is deliberately much smaller than the real thing, to fit a 64K machine:

- **Client only.** A program connects to a server; it can't listen for
  connections.
- **One connection at a time.** `net_socket` hands out a single socket.
- **TCP only.** No UDP.
- **Host names as text.** `struct net_addr` holds the host as a string, such as
  `"192.168.1.20"` or a name, instead of a binary address. Most of the hardware
  does its own name lookup, so the library passes the text along.
- **Timeouts are built in.** `net_read` gives up after 10 seconds by default
  (`net_set_timeout` changes it), so a program can't hang forever on a dead
  connection.
- **Errors are negative numbers**, such as `NET_ECONN`, and never 0. A read
  returns at least one byte or an error.

### Detecting the hardware

A program calls `net_init()` once. It asks each driver that was built into the
program, in a fixed order, whether its hardware is present, and selects the
first one that answers. If none does, it returns `NET_ENODEV`.

The order is UCI, Ethernet, WiC64, then the modem. Checks that are least likely
to disturb other hardware come first. The modem comes last, because the only
way to find one is to send it characters. Checking for most of the hardware
means writing to it, which is why you build in only the drivers for hardware
you have. The UCI check writes only its unlock (see [UCI](#uci)), to two
addresses that are unused on other machines, but on a machine without an
Ultimate it waits 3 seconds for the interface to appear before giving up.

`net_driver_name()` reports which driver was chosen, which helps when
something doesn't work.

### Delegating to a driver

After `net_init()`, every `net_` call goes to the chosen driver. The library
itself is small: it checks that calls come in a sensible order (a socket before
a connection, a connection before a read), then passes them on. The work
happens in the driver, and how much work that is depends on the hardware:

| Driver | Hardware | Where TCP/IP runs |
|---|---|---|
| UCI | C64 Ultimate, Ultimate 64, Ultimate-II+ | In the Ultimate's firmware |
| Ethernet | RR-Net cartridge (CS8900A chip) | **On the C64**: the driver has its own small TCP/IP stack |
| WiC64 | WiC64 Wi-Fi cartridge | In the cartridge |
| Modem | Wi-Fi modem on the user port | In the modem |

Each driver fills in one small table of functions (`struct net_driver` in
[`net_driver.h`](net_driver.h)): `detect`, `connect`, `write`, `read` and
`close`. Adding support for new hardware means writing those five functions;
nothing above them changes. See [Adding a driver](#adding-a-driver).

### Paying only for what you use

Memory is tight on a C64, and the drivers differ a lot in size: the Ethernet
driver, with its TCP/IP stack, is by far the largest. So you choose which
drivers to compile in, with compiler switches. A program built for one machine
carries only that machine's driver. See [Choosing drivers](#choosing-drivers).

### HTTP on top

[`c64http.h`](c64http.h) adds HTTP `GET` and `POST` using only the sockets
calls, so it works with every driver without knowing about any of them. See
[HTTP](#http).

## Using it

Include the header from your C source. Oscar64 compiles the library into your
program, so there's nothing to build separately. The path is relative to your
source file. From a project next to `c64sockets` in this repo, such as
`ask/src/main.c`:

```c
#include "../../c64sockets/c64sockets.h"   // sockets only
#include "../../c64sockets/c64http.h"      // HTTP, which includes the sockets header
```

A complete exchange:

```c
static char buf[128];
struct net_addr server = { "127.0.0.1", 6464 };

if (net_init() == NET_OK) {
    int s = net_socket(NET_AF_INET, NET_SOCK_STREAM, 0);
    if (net_connect(s, &server) == NET_OK) {
        net_write(s, "HELLO\n", 6);
        int n = net_read(s, buf, sizeof(buf));   // > 0 bytes, or an error
    }
    net_close(s);
}
```

### The calls

| Call | Returns |
|---|---|
| `net_init()` | `NET_OK`, or `NET_ENODEV` if no built-in driver found its hardware |
| `net_driver_name()` | The chosen driver's name, or `"NONE"` |
| `net_set_timeout(seconds)` | How long `net_read` waits, 1 to 500 seconds (default 10) |
| `net_socket(NET_AF_INET, NET_SOCK_STREAM, 0)` | A socket number, or an error |
| `net_connect(s, &addr)` | `NET_OK`, or an error |
| `net_write(s, buf, len)` | Bytes written, or an error |
| `net_read(s, buf, len)` | Bytes read (at least 1), or an error |
| `net_close(s)` | `NET_OK`, or an error |

| Error | Meaning |
|---|---|
| `NET_ENODEV` | No supported network hardware |
| `NET_EINVAL` | A bad argument, or a call out of order |
| `NET_ECONN` | Could not connect, or the connection was lost |
| `NET_ETIMEDOUT` | No data in time, or the device stopped answering |
| `NET_EOVERFLOW` | The device sent more than the receive buffer holds |

A connection closed by the server shows up as `NET_ETIMEDOUT` or another error,
never as a read of 0 bytes.

## Choosing drivers

With no switch, the **UCI** and **WiC64** drivers are built in, so the same
program works on a C64 Ultimate and in VICE. With any switch, only the drivers
you name are built in:

| Switch | Hardware | Tested |
|---|---|---|
| `-dNET_WIC64` | WiC64 module, firmware 2.x (a default) | In VICE |
| `-dNET_UCI` | Built-in networking of the C64 Ultimate, Ultimate 64 and Ultimate-II+ (a default) | In [vice-gsync](#testing-in-vice-gsync), a fork of VICE with UCI emulation, and against a model on a computer |
| `-dNET_ETHERNET` | RR-Net Ethernet cartridge (CS8900A) | Only against a model on a computer |
| `-dNET_MODEM` | Wi-Fi modem on the user port | In VICE at 300 baud, with a stand-in modem |

**Nothing has been tested on real hardware yet.**

```sh
oscar64 -n -O2 -tf=prg -o=build/example.prg src/main.c                   # UCI and WiC64
oscar64 -n -O2 -dNET_UCI -tf=prg -o=build/example.prg src/main.c         # UCI only
oscar64 -n -O2 -dNET_WIC64 -tf=prg -o=build/example.prg src/main.c       # WiC64 only
```

In VS Code, add the names to the project's `project-config.json`:
`"definitions": ["NET_UCI"]`.

Building in only the driver you need saves memory, and with a default build on
a machine without an Ultimate, `net_init()` waits 3 seconds for the UCI before
it tries the WiC64. A `-dNET_WIC64` build skips that wait.

Every driver you add takes memory from your program. A program with a memory
limit, such as `ASK`, has less room left for BASIC with each driver it includes.

## HTTP

`c64http.h` adds GET and POST on top of the sockets calls:

```c
#include "../../c64sockets/c64http.h"

static char body[256];
struct http_response resp = { body, sizeof(body) };

net_init();                     // once
if (http_get("http://127.0.0.1:6464/hello", &resp) == NET_OK) {
    http_print(resp.body);      // resp.status holds 200, 404, ...
}
http_post("http://127.0.0.1:6464/ask", "text/plain", "what is a sprite?", &resp);
```

Both calls return `NET_OK` when a response arrived, even an error response;
check `resp.status`. They can also return `HTTP_EURL` (the URL wasn't
understood, or the request headers were too long) or `HTTP_EPROTO` (the reply
wasn't usable HTTP).

- `http://` only. No HTTPS, redirects or chunked encoding (requests are
  HTTP/1.0).
- The whole body is read into your buffer before you print it. A longer body is
  cut short and `resp.truncated` is set.
- Request headers, including the path, must fit in 256 bytes.
- The server should send `Content-Length`. Without it, the call only returns
  after the read timeout.
- URL and data are ASCII. `http_print` shows the reply in capitals.

## Try the examples

Both run in [VICE](https://vice-emu.sourceforge.io/), using its emulated WiC64,
so you don't need C64 hardware.

**Sockets** (`example`). It connects, sends two messages and prints each reply.
Start any TCP server that replies on port 6464 of your computer, then:

```sh
cd example
mkdir -p build
oscar64 -n -tf=prg -O2 -o=build/example.prg src/main.c
x64sc -userportdevice 23 -autostartprgmode 1 build/example.prg
```

**HTTP** (`example-http`). It sends a GET and a POST to a small Python server.
Run these in two terminals from `example-http`:

```sh
python3 server.py
```

```sh
mkdir -p build
oscar64 -n -tf=prg -O2 -o=build/example-http.prg src/main.c
x64sc -userportdevice 23 -autostartprgmode 1 build/example-http.prg
```

`-userportdevice 23` turns on VICE's WiC64 module. On real hardware, change the
server address in the example (`SERVER_HOST` or `SERVER`) to your computer's
network address.

## Limits

- One client connection at a time, TCP only.
- `net_read` waits 10 seconds by default (change it with `net_set_timeout`),
  then returns `NET_ETIMEDOUT`.
- Text is sent as is. There is no ASCII/PETSCII conversion, except that
  `http_print` prints ASCII on the C64 screen.
- Interrupts must be enabled, because timeouts use the system clock.

## The drivers in detail

### WiC64

- Uses the WiC64's firmware 2.x command protocol, following the official
  [WiC64 library](https://github.com/WiC64-Team/wic64-library).
- One chunk from the device can be at most 1024 bytes (`WIC64_RXBUF`); larger
  returns `NET_EOVERFLOW` and the data is lost. VICE 3.10 sends at most 240
  bytes per chunk, so this hasn't been exercised. A real WiC64 may send larger
  chunks.

#### Known problem in VICE 3.10

After a read, VICE's WiC64 emulation keeps reading from the connection on a
timer and discards what it gets. Data that arrives **after one read and before
the next** can be lost, if your program pauses between reads (about half a
second or more). Read a whole reply before printing it or doing other work.
Replies of 900 bytes read without pauses arrived intact in testing.

### UCI

- For the C64 Ultimate, Ultimate 64 and Ultimate-II+.
- On firmware 3.15 and later, the driver switches the interface on itself: if
  the UCI's ID register doesn't answer, it writes the unlock (`$AB` to `$D038`,
  then `$CD` to `$D036`) and waits up to 3 seconds for the interface to appear.
  This should work even when **Command Interface** is off in the Ultimate's
  menu, but that is not yet confirmed on hardware. On older firmware, turn that
  setting on yourself.
- Reads and writes at most 512 bytes per command, which the driver handles.
- Written from the firmware project's
  [network target document and source](https://github.com/GideonZ/1541ultimate).
  `test/uci_test.c` runs the driver on your computer against a model of the
  interface:

  ```sh
  cd test
  cc -funsigned-char -Wno-unknown-pragmas -o uci_test uci_test.c && ./uci_test
  ```

  The model follows our reading of the firmware, so passing says nothing certain
  about real hardware. It also runs the driver compiled by your computer's
  compiler, not Oscar64, so it can't catch problems in the C64 build. The
  vice-gsync test below found one: Oscar64 dropped reads of response bytes the
  driver didn't keep, and the driver hung on its first command. The driver now
  reads every byte through a `volatile` variable.

#### Testing in vice-gsync

Official VICE doesn't emulate the UCI, but
[vice-gsync](https://github.com/grue74/vice-gsync), a personal fork of VICE
3.10, does. Its UCI is modeled on firmware 3.15a and covers the DOS, network
and control targets, with real TCP connections to your computer. In it,
`ASK` and `example-http` work with only the UCI driver built in.

What it doesn't cover:

- **The unlock.** Its UCI is switched on from the start, so the unlock code
  never runs.
- **The HTTP target** (`$06`) of firmware 3.15. This driver doesn't use it,
  but programs built on it, such as the author's `ask-command`, report that
  the firmware is too old.
- **Real hardware.** The fork is another reading of the firmware, so passing
  in it is good evidence, not proof.

The fork ships Windows builds only. To build it on macOS, follow its README
("Build on macOS"): install the dependencies with its script, then run
`./autogen.sh`, `./configure --enable-gtk3ui --with-fastsid` and `make` in
`vice`. Run it without installing it like this:

1. Make a folder holding a copy of `vice/src/x64sc`.
2. In that folder, link `C64`, `DRIVES` and `PRINTER` to the ROM folders of an
   installed VICE (for Homebrew, `$(brew --prefix vice)/share/vice/...`), and
   `common`, `GLSL` and `Metal` to the fork's own `vice/data/...`. Without
   these, it can't find the C64 ROMs or its screen shaders, and it crashes.
3. Build with only the UCI driver, so a pass can't come from another driver,
   and start the program with `-uci`:

   ```sh
   oscar64 -n -tf=prg -O2 -dNET_UCI -o=build/example-http.prg src/main.c
   ./x64sc -default -uci -autostartprgmode 1 build/example-http.prg
   ```

In the build tested (commit `10b1630`), `-exitscreenshot` crashed the
emulator, so use the window or VICE's remote monitor to see the screen.

To try the driver on real hardware, run `example-http` on an Ultimate with
`SERVER` set to your computer's address and the test server listening on that
address (it listens on `127.0.0.1` only as written).

### Ethernet

Includes its own small TCP/IP stack: ARP, IPv4, DHCP and one TCP connection.

- Gets its address by DHCP. No DNS: give hosts as dotted addresses.
- Sends one segment at a time and ignores out of order data until it is resent.
- Uses a fixed, made-up MAC address, so use only one such C64 on a network.
- Run the model test from `test`:
  ```sh
  cc -funsigned-char -Wno-unknown-pragmas -o ethernet_test ethernet_test.c && ./ethernet_test
  ```

### Modem

- Uses the KERNAL's RS-232 support and dials with `ATDT host:port`. Other modem
  firmware may use different syntax.
- Speed: `-dNET_MODEM_BAUD=300`, `1200` (default) or `2400`. In VICE 3.10, even
  a plain BASIC program lost characters at 1200 baud, so use 300 there.
- The modem's `NO CARRIER` message arrives as ordinary data when the server
  hangs up. HTTP replies with `Content-Length` are not affected.

To try it in VICE, run `python3 test/fake_modem.py 300`, build with
`-dNET_MODEM -dNET_MODEM_BAUD=300`, and start VICE with:

```sh
x64sc -userportdevice 2 -rsuserdev 0 -rsuserbaud 300 -rsdev1 127.0.0.1:25232 \
      -autostartprgmode 1 build/example-http.prg
```

## Adding a driver

1. Write `driver_<name>.c` and `driver_<name>.h`, following an existing driver.
   Fill in a `struct net_driver` (see [`net_driver.h`](net_driver.h)):

   | Function | Must |
   |---|---|
   | `detect()` | Return nonzero if the hardware is present. Disturb other hardware as little as possible |
   | `connect(host, port)` | Open a TCP connection; return `NET_OK` or an error |
   | `write(buf, len)` | Send the bytes; return how many were sent, or an error |
   | `read(buf, len)` | Wait up to `net_read_ticks` (1/60 seconds) for data; return at least 1 byte, or an error, never 0 |
   | `close()` | Close the connection |

   The library has already checked the call order and arguments, and there is
   only ever one connection, so a driver doesn't track sockets.
2. In [`c64sockets.c`](c64sockets.c), add a `NET_<NAME>` switch and put the
   driver in the `drivers` table. Its place in the table is its place in the
   detection order, so put drivers whose check is more intrusive later.
