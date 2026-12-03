//
// The BASIC wedge: hooks BASIC's "execute statement" vector so that a
// statement starting with ASK calls ask_command() in C. All other statements
// go to BASIC as usual.
//

#ifndef WEDGE_H
#define WEDGE_H

// The command, defined by the program. On entry, BASIC_TXTPTR points to the
// 'K' of ASK. It must leave BASIC_TXTPTR on the command's last character,
// and set syntax_error if the command is malformed.
void ask_command(void);

// Set by ask_command() to make BASIC report ?SYNTAX ERROR
extern char syntax_error;

// C and BASIC both use zero page $02-$8F, so BASIC's copy is saved here while
// C code runs.
extern char basic_zeropage[0x8e];

// BASIC's text pointer ($7A/$7B), within the saved copy
#define BASIC_TXTPTR (*(const char **)&basic_zeropage[0x7a - 0x02])

// Installs the wedge, unless it's already installed. Moves the start of
// BASIC memory up to basic_start, protecting everything below it, and
// erases any BASIC program in memory.
void wedge_install(unsigned basic_start);

#pragma compile("wedge.c")

#endif
