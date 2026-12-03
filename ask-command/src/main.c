//
// BASIC wedge adding the ASK command:
//
//     ASK "WHY IS THE SKY BLUE?"
//
// It sends the question in an HTTP POST from a Commodore 64 Ultimate and
// prints the answer.
//
//   main.c       the ASK command and the installer
//   wedge.c      the hook into BASIC
//   http_post.c  the HTTP request, through the Ultimate Command Interface
//
// The whole program stays where it was loaded. To protect it, the installer
// moves the start of BASIC memory up to BASIC_START.
//

#include <stdio.h>
#include <conio.h>
#include "http_post.h"
#include "wedge.h"

// Only http:// works. See post() in http_post.h.
#define ASK_URL "http://192.168.4.197:8080/ask"

static_assert(sizeof(ASK_URL) - 1 <= MAX_URL, "ASK_URL is too long");

// Everything (code, data, heap and C stack) must fit below this address.
// If the program outgrows it, the build fails; raise it (here only).
#define BASIC_START 0x2600

#pragma stacksize(0x0400)
#pragma heapsize(0)       // nothing uses malloc
#pragma region(main, 0x0880, BASIC_START, , , {code, data, bss, heap, stack})

// The longest question, plus its terminator
static char question[MAX_STRING + 1];

// Converts a typed PETSCII character to ASCII. Unshifted letters become
// lowercase and shifted letters uppercase. Returns 0 if there's no match.
static char petscii_to_ascii(unsigned char c)
{
    if (c >= 0x41 && c <= 0x5a)
        return c + 0x20;
    if (c >= 0xc1 && c <= 0xda)
        return c - 0x80;
    if ((c >= 0x20 && c <= 0x40) || c == 0x5b || c == 0x5d)
        return c;
    return 0;
}

// Reads the quoted string after ASK into question, leaving BASIC's text
// pointer on the last character read. As in BASIC, the closing quote is
// optional at the end of a line. Only characters that are safe to send
// are accepted (see post()), so the question needs no further checks.
static bool read_question(bool *supported)
{
    const char *p = BASIC_TXTPTR + 1;
    unsigned length = 0;

    while (*p == ' ')
        p++;
    if (*p != '"')
        return false;
    p++;

    *supported = true;
    while (*p && *p != '"') {
        char c = petscii_to_ascii((unsigned char)*p++);
        if (c && length < MAX_STRING)
            question[length++] = c;
        else
            *supported = false;
    }
    question[length] = 0;

    BASIC_TXTPTR = *p ? p : p - 1;
    return true;
}

// Called by the wedge for each ASK statement
__export void ask_command(void)
{
    bool supported = false;

    syntax_error = !read_question(&supported);
    if (syntax_error)
        return;

    if (!supported) {
        puts("?UNSUPPORTED CHARACTER OR TOO LONG\n");
        return;
    }

    // Answers are mixed case, so switch to the lowercase character set,
    // and translate ASCII to PETSCII on output.
    *(volatile char *)0xd018 |= 0x02;
    iocharmap(IOCHM_PETSCII_2);

    static const struct JsonField fields[] = {
        {"question", question}
    };
    static const struct JsonBody body = {fields, 1};

    post(ASK_URL, &body);

    // Back to no translation, for the next command's error messages
    iocharmap(IOCHM_ASCII);
}

int main(void)
{
    wedge_install(BASIC_START);
    puts("ASK COMMAND INSTALLED.\n");
    return 0;
}
