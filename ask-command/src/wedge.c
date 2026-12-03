#include "wedge.h"

__export char syntax_error;
__export char basic_zeropage[0x8e];

// BASIC "execute next statement" vector
#define IGONE (*(void* volatile*) 0x0308)

// Original vector, for statements that aren't ours. Defaults to BASIC's own.
__export void* old_igone = (void*) 0xa7e4;

// C stack pointer, captured by the installer
__export unsigned c_stack;

__export char saved_txtptr[2];

// BASIC enters here before each statement. This must be assembly: it's reached
// by a jump rather than a call, and it can't use C until zero page is saved.
__asm wedge {
    lda $7a             // remember TXTPTR
    sta saved_txtptr
    lda $7b
    sta saved_txtptr + 1

    jsr $0073           // CHRGET: first character of the statement
    cmp #$41            // 'A'
    bne pass

    ldy #1              // ASK has no BASIC keywords in it, so it is
    lda ($7a), y        // not tokenized and can be compared as plain text
    cmp #$53            // 'S'
    bne pass
    iny
    lda ($7a), y
    cmp #$4b            // 'K'
    bne pass

    clc                 // move TXTPTR to the 'K'
    lda $7a
    adc #2
    sta $7a
    bcc save
    inc $7b

save:
    ldx #0
saveloop:
    lda $02, x
    sta basic_zeropage, x
    inx
    cpx #$8e
    bne saveloop

    lda c_stack         // $23/$24 is Oscar64's stack pointer
    sta $23
    lda c_stack + 1
    sta $24

    jsr ask_command

    ldx #0
restore:
    lda basic_zeropage, x
    sta $02, x
    inx
    cpx #$8e
    bne restore

    lda syntax_error
    bne error

    jsr $0073           // step past the command
    jmp $a7ae           // BASIC main loop (errors if junk follows)

error:
    jmp $af08           // ?SYNTAX ERROR

pass:
    lda saved_txtptr    // not ASK: restore TXTPTR and let BASIC handle it
    sta $7a
    lda saved_txtptr + 1
    sta $7b
    jmp (old_igone)
}

void wedge_install(unsigned basic_start)
{
    void* handler = (void*) wedge;

    // Installing twice would chain the wedge to itself and hang BASIC
    if (IGONE == handler)
        return;

    c_stack = *(volatile unsigned*) 0x23;

    // Create an empty BASIC program at the new start of BASIC memory
    volatile char* basic = (volatile char*) basic_start;
    basic[0] = 0;
    basic[1] = 0;
    basic[2] = 0;
    *(volatile unsigned*) 0x2b = basic_start + 1;   // start of program
    *(volatile unsigned*) 0x2d = basic_start + 3;   // start of variables
    *(volatile unsigned*) 0x2f = basic_start + 3;   // start of arrays
    *(volatile unsigned*) 0x31 = basic_start + 3;   // end of arrays

    old_igone = IGONE;
    IGONE = handler;
}
