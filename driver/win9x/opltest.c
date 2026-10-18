/* OPL timer and audio tests for a Windows DOS session. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <conio.h>
#include <dos.h>

static unsigned base = 0x388;

static void reg_write(unsigned bank, unsigned reg, unsigned value)
{
    unsigned i;
    outp(base + bank * 2, reg);
    for (i = 0; i < 6; ++i)
        inp(base);
    outp(base + bank * 2 + 1, value);
    for (i = 0; i < 35; ++i)
        inp(base);
}

static int timer_test(unsigned timer)
{
    unsigned before, after, mask = timer == 1 ? 0xc0 : 0xa0;
    reg_write(0, 4, 0x60);
    reg_write(0, 4, 0x80);
    before = inp(base) & 0xe0;
    reg_write(0, timer == 1 ? 2 : 3, 0xff);
    reg_write(0, 4, timer == 1 ? 0x21 : 0x42);
    delay(10);
    after = inp(base) & 0xe0;
    reg_write(0, 4, 0x60);
    reg_write(0, 4, 0x80);
    printf("Timer %u: before=%02X after=%02X, expected 00/%02X: %s\n",
           timer, before, after, mask,
           before == 0 && after == mask ? "PASS" : "FAIL");
    return before == 0 && after == mask;
}

static void tone(unsigned bank)
{
    unsigned slot;
    for (slot = 0; slot <= 3; slot += 3) {
        reg_write(bank, 0x20 + slot, 0x21);
        reg_write(bank, 0x40 + slot, slot == 0 ? 0x3f : 0x18);
        reg_write(bank, 0x60 + slot, 0xf0);
        reg_write(bank, 0x80 + slot, 0x77);
        reg_write(bank, 0xe0 + slot, 0);
    }
    reg_write(bank, 0xc0, bank == 0 ? 0x11 : 0x21);
    reg_write(bank, 0xa0, 0x44);
    reg_write(bank, 0xb0, 0x32);
    delay(600);
    reg_write(bank, 0xb0, 0x12);
    reg_write(bank, 0x43, 0x3f);
}

int main(int argc, char **argv)
{
    union REGS inregs, outregs;
    unsigned i;
    int play = 0, ok1, ok2;
    char *end;
    unsigned long parsed;
    for (i = 1; i < (unsigned)argc; ++i) {
        if (stricmp(argv[i], "/T") == 0)
            play = 1;
        else if (strnicmp(argv[i], "/P:", 3) == 0) {
            parsed = strtoul(argv[i] + 3, &end, 16);
            if (*end || end == argv[i] + 3 || parsed < 0x100 || parsed > 0xfffc)
                goto usage;
            base = (unsigned)parsed;
        } else {
usage:
            puts("Usage: OPLTEST [/T] [/P:388]  (/T: audible two-bank test)");
            return 2;
        }
    }
    memset(&inregs, 0, sizeof(inregs));
    inregs.w.ax = 0x1600;
    int86(0x2f, &inregs, &outregs);
    if (outregs.h.al == 0 || outregs.h.al == 0x80) {
        puts("Run this test inside a Windows 95/98/Me DOS session.");
        return 3;
    }
    printf("OPL ports %03X-%03X.\n", base, base + 3);
    puts("Close other DOS sessions using OPL. Close this session when finished.");
    ok1 = timer_test(1);
    ok2 = timer_test(2);
    if (!ok1 || !ok2) {
        puts("No usable OPL: check driver, ownership, port conflicts and WaitCycles.");
        return 1;
    }
    if (play) {
        puts("Listen for bank 0 / left, then bank 1 / right.");
        reg_write(1, 5, 1);
        reg_write(1, 4, 0);
        reg_write(0, 0xbd, 0);
        tone(0);
        delay(250);
        tone(1);
        reg_write(1, 5, 0);
    }
    puts("Timer tests passed.");
    return 0;
}
