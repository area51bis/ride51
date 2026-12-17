/*
 * z51/z51_m6502_program.c - The 6502's program (D-129): its runtime's routines, its zero
 * page, its branches.
 *
 * The runtime works on @r0-@r7 in the zero page: words as @r0 (two bytes), @r2, @r4, @r6. A
 * branch is written as a branch round a JMP (`b<not> $+5` and `jmp to`); once assembled, those
 * whose target is near become one branch (shorter code only brings the other targets nearer,
 * so each pass keeps what the last one made).
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "core/str.h"

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- the runtime */

/* A * X: A (the low byte) */
static const char RT_MUL8[] = "@mul8:\t\t\t; A * X: A\n"
                              "\tsta @r0\n\tstx @r1\n\tlda #0\n\tldx #8\n"
                              "@mul8.loop:\n\tasl a\n\tasl @r1\n\tbcc @mul8.skip\n\tclc\n"
                              "\tadc @r0\n@mul8.skip:\n\tdex\n\tbne @mul8.loop\n\trts";
/* A * X: @r4, the whole word (the multiplier's bits from the lowest, the product shifted right
 * into @r4) */
static const char RT_MUL8W[] = "@mul8w:\t\t\t; A * X: @r4\n"
                               "\tsta @r0\n\tstx @r1\n\tlda #0\n\tldx #8\n"
                               "@mul8w.loop:\n\tlsr @r1\n\tbcc @mul8w.skip\n\tclc\n"
                               "\tadc @r0\n@mul8w.skip:\n\tror a\n\tror @r4\n\tdex\n"
                               "\tbne @mul8w.loop\n\tsta @r5\n\trts";
/* A / X: A, the remainder X */
static const char RT_DIV8[] = "@div8:\t\t\t; A / X: A, the remainder X\n"
                              "\tsta @r0\n\tstx @r1\n\tlda #0\n\tldx #8\n"
                              "@div8.loop:\n\tasl @r0\n\trol a\n\tcmp @r1\n\tbcc @div8.skip\n"
                              "\tsbc @r1\n\tinc @r0\n@div8.skip:\n\tdex\n\tbne @div8.loop\n"
                              "\ttax\n\tlda @r0\n\trts";
/* signed: the quotient's sign the two's, the remainder's the dividend's (toward zero) */
static const char RT_DIV8S[] = "@div8s:\t\t\t; A / X signed: A, the remainder X\n"
                               "\tstx @r2\n\tsta @r3\n\teor @r2\n\tsta @r4\n"
                               "\tlda @r2\n\tbpl @div8s.d\n\teor #255\n\tclc\n\tadc #1\n"
                               "@div8s.d:\n\ttax\n\tlda @r3\n\tbpl @div8s.n\n\teor #255\n"
                               "\tclc\n\tadc #1\n@div8s.n:\n\tjsr @div8\n\tbit @r4\n"
                               "\tbpl @div8s.q\n\teor #255\n\tclc\n\tadc #1\n@div8s.q:\n"
                               "\tpha\n\ttxa\n\tbit @r3\n\tbpl @div8s.r\n\teor #255\n\tclc\n"
                               "\tadc #1\n@div8s.r:\n\ttax\n\tpla\n\trts";
/* @r0 * @r2: @r4, the low word (a byte's multiplier, either one or @mul16.by's in A: its 8
 * bits alone) */
static const char RT_MUL16[] = "@mul16:\t\t\t; @r0 * @r2: @r4\n"
                               "\tldy @r3\n\tbne @mul16.big\n\tlda @r2\n"
                               "@mul16.by:\n\tsta @r3\n\tlda #0\n\tsta @r4\n\tsta @r5\n"
                               "\tldx #8\n\tbne @mul16.loop\n"
                               "@mul16.big:\n\tldy @r1\n\tbne @mul16.word\n\tldy @r0\n"
                               "\tlda @r2\n\tsta @r0\n\tlda @r3\n\tsta @r1\n\ttya\n"
                               "\tjmp @mul16.by\n"
                               "@mul16.word:\n\tlda #0\n\tsta @r4\n\tsta @r5\n\tldx #16\n"
                               "@mul16.loop:\n\tasl @r4\n\trol @r5\n\tasl @r2\n\trol @r3\n"
                               "\tbcc @mul16.skip\n\tclc\n\tlda @r4\n\tadc @r0\n\tsta @r4\n"
                               "\tlda @r5\n\tadc @r1\n\tsta @r5\n@mul16.skip:\n\tdex\n"
                               "\tbne @mul16.loop\n\trts";
/* @r0 / @r2: @r0, the remainder @r4 (a byte's divisor, @div16.by's in A: the remainder in A
 * all through) */
static const char RT_DIV16[] = "@div16:\t\t\t; @r0 / @r2: @r0, the remainder @r4\n"
                               "\tldy @r3\n\tbne @div16.word\n\tlda @r2\n"
                               "@div16.by:\n\tsta @r2\n\tlda #0\n\tsta @r5\n\tldx #16\n"
                               "@div16.byte:\n\tasl @r0\n\trol @r1\n\trol a\n"
                               "\tbcs @div16.take\n\tcmp @r2\n\tbcc @div16.next\n"
                               "@div16.take:\n\tsbc @r2\n\tinc @r0\n@div16.next:\n\tdex\n"
                               "\tbne @div16.byte\n\tsta @r4\n\trts\n"
                               "@div16.word:\n\tlda #0\n\tsta @r4\n\tsta @r5\n\tldx #16\n"
                               "@div16.loop:\n\tasl @r0\n\trol @r1\n\trol @r4\n\trol @r5\n"
                               "\tlda @r4\n\tsec\n\tsbc @r2\n\ttay\n\tlda @r5\n\tsbc @r3\n"
                               "\tbcc @div16.skip\n\tsta @r5\n\tsty @r4\n\tinc @r0\n"
                               "@div16.skip:\n\tdex\n\tbne @div16.loop\n\trts";
/* 8.8 times 8.8: @r0 * @r2 / 256 in @r4 (the 32 bits' product shifted right into @r7-@r4, its
 * middle kept) */
static const char RT_MULFIX[] = "@mulfix:\t\t\t; @r0 * @r2 / 256: @r4\n"
                                "\tlda #0\n\tsta @r6\n\tsta @r7\n\tldx #16\n"
                                "@mulfix.loop:\n\tlsr @r3\n\tror @r2\n\tbcc @mulfix.skip\n"
                                "\tclc\n\tlda @r6\n\tadc @r0\n\tsta @r6\n\tlda @r7\n"
                                "\tadc @r1\n\tsta @r7\n@mulfix.skip:\n\tror @r7\n\tror @r6\n"
                                "\tror @r5\n\tror @r4\n\tdex\n\tbne @mulfix.loop\n"
                                "\tlda @r5\n\tsta @r4\n\tlda @r6\n\tsta @r5\n\trts";
/* 8.8 divided by 8.8: @r0 * 256 / @r2 in @r0 (24 bits, @r1:@r0:@r6, shifted through the
 * remainder @r5:@r4; a 17th bit taken away always) */
static const char RT_DIVFIX[] = "@divfix:\t\t\t; @r0 * 256 / @r2: @r0\n"
                                "\tlda #0\n\tsta @r6\n\tsta @r4\n\tsta @r5\n\tldx #24\n"
                                "@divfix.loop:\n\tasl @r6\n\trol @r0\n\trol @r1\n"
                                "\trol @r4\n\trol @r5\n\tbcs @divfix.big\n"
                                "\tlda @r4\n\tsec\n\tsbc @r2\n\ttay\n\tlda @r5\n"
                                "\tsbc @r3\n\tbcc @divfix.skip\n"
                                "@divfix.set:\n\tsta @r5\n\tsty @r4\n\tinc @r6\n"
                                "@divfix.skip:\n\tdex\n\tbne @divfix.loop\n"
                                "\tlda @r0\n\tsta @r1\n\tlda @r6\n\tsta @r0\n\trts\n"
                                "@divfix.big:\n\tlda @r4\n\tsbc @r2\n\ttay\n\tlda @r5\n"
                                "\tsbc @r3\n\tjmp @divfix.set";
#define NEG16(w)                                                                                   \
    "\tsec\n\tlda #0\n\tsbc " w "\n\tsta " w "\n\tlda #0\n\tsbc " w "+1\n\tsta " w "+1\n"
static const char RT_DIV16S[] = "@div16s:\t\t\t; @r0 / @r2 signed: @r0, the remainder @r4\n"
                                "\tlda @r1\n\tsta @r7\n\teor @r3\n\tsta @r6\n"
                                "\tbit @r1\n\tbpl @div16s.a\n" NEG16("@r0")
                                "@div16s.a:\n\tbit @r3\n\tbpl @div16s.b\n" NEG16("@r2")
                                "@div16s.b:\n\tjsr @div16\n\tbit @r6\n\tbpl @div16s.c\n"
                                NEG16("@r0") "@div16s.c:\n\tbit @r7\n\tbpl @div16s.d\n"
                                NEG16("@r4") "@div16s.d:\n\trts";
/* sin (X 0) or cos (X 64) of the sfix @r0 (radians), an sfix in @r4: the angle by 256/(pi/2)
 * (10430 in 8.8) in quarters and 64ths of one, a quarter's table read between its entries;
 * sin(-x) = -sin(x), cos(-x) = cos(x); the second and fourth quarters read backwards, the second
 * half negated (@r6 the sign, @r7 the quarter) */
static const char RT_SINCOS[] =
    "@sincos:\t\t\t; sin (X 0) or cos (X 64) of the sfix @r0: @r4\n"
    "\tldy #0\n\tbit @r1\n\tbpl @sincos.pos\n" NEG16("@r0")
    "\ttxa\n\tbne @sincos.pos\n\tldy #128\n"
    "@sincos.pos:\n\ttxa\n\tpha\n\ttya\n\tpha\n\tlda #190\n\tsta @r2\n\tlda #40\n"
    "\tsta @r3\n\tjsr @mulfix\n\tpla\n\tsta @r6\n\tpla\n\tclc\n\tadc @r5\n\tsta @r7\n"
    "\tand #63\n\tsta @r5\n\tbit @r7\n\tbvc @sincos.up\n"
    "\tsec\n\tlda #0\n\tsbc @r4\n\tsta @r4\n\tlda #64\n\tsbc @r5\n\tsta @r5\n"
    "@sincos.up:\n\tlda @r7\n\tand #128\n\teor @r6\n\tsta @r6\n"
    "\tlda @r5\n\tcmp #64\n\tbcc @sincos.look\n\tlda #0\n\tsta @r4\n\tlda #1\n"
    "\tsta @r5\n\tbne @sincos.sign\n"
    "@sincos.look:\n\tasl a\n\ttay\n\tldx @r4\n\tlda @sincos.table+2,y\n\tsec\n"
    "\tsbc @sincos.table,y\n\tjsr @mul8w\n\tlda @r4\n\tcmp #128\n\tlda @r5\n"
    "\tadc @sincos.table,y\n\tsta @r4\n\tlda #0\n\tadc @sincos.table+1,y\n\tsta @r5\n"
    "@sincos.sign:\n\tbit @r6\n\tbpl @sincos.done\n" NEG16("@r4") "@sincos.done:\n\trts\n"
    "@sincos.table:\n"
    "\tdw 0,6,13,19,25,31,38,44,50,56,62,68,74\n"
    "\tdw 80,86,92,98,104,109,115,121,126,132,137,142,147\n"
    "\tdw 152,157,162,167,172,177,181,185,190,194,198,202,206\n"
    "\tdw 209,213,216,220,223,226,229,231,234,237,239,241,243\n"
    "\tdw 245,247,248,250,251,252,253,254,255,255,256,256,256";
/* The square root of the fix @r0, a fix in @r2: of @r0 * 256, two bits each turn into the
 * remainder @r5:@r4, the root's next bit kept when root * 4 + 1 fits */
static const char RT_SQRTFIX[] =
    "@sqrtfix:\t\t\t; the square root of the fix @r0: @r2\n"
    "\tlda #0\n\tsta @r2\n\tsta @r3\n\tsta @r4\n\tsta @r5\n\tldx #12\n"
    "@sqrtfix.loop:\n\tasl @r0\n\trol @r1\n\trol @r4\n\trol @r5\n"
    "\tasl @r0\n\trol @r1\n\trol @r4\n\trol @r5\n\tasl @r2\n\trol @r3\n"
    "\tlda @r2\n\tasl a\n\tsta @r6\n\tlda @r3\n\trol a\n\tsta @r7\n\tinc @r6\n"
    "\tlda @r4\n\tsec\n\tsbc @r6\n\ttay\n\tlda @r5\n\tsbc @r7\n\tbcc @sqrtfix.next\n"
    "\tsta @r5\n\tsty @r4\n\tinc @r2\n@sqrtfix.next:\n\tdex\n\tbne @sqrtfix.loop\n\trts";
/* A call through a pointer: to the address in @r6 (its JSR's return there) */
static const char RT_ICALL[] = "@icall:\t\t\t; a call to @r6\n\tjmp (@r6)";
/* The signed ones: both made positive, the sign (of either's) on the stack */
#define SIGNED_FIX(name, of, res)                                                                  \
    name ":\t\t\t; signed\n\tlda @r1\n\teor @r3\n\tpha\n\tbit @r1\n\tbpl " name ".a\n"      \
    NEG16("@r0") name ".a:\n\tbit @r3\n\tbpl " name ".b\n" NEG16("@r2") name ".b:\n"           \
    "\tjsr " of "\n\tpla\n\tbpl " name ".c\n" NEG16(res) name ".c:\n\trts"
static const char RT_MULSFIX[] = SIGNED_FIX("@mulsfix", "@mulfix", "@r4");
static const char RT_DIVSFIX[] = SIGNED_FIX("@divsfix", "@divfix", "@r0");
/* @r4 bytes from @r2 to @r0, the first first */
static const char RT_COPY[] = "@copy:\t\t\t; @r4 bytes from @r2 to @r0\n"
                              "\tldy #0\n\tldx @r5\n\tbeq @copy.rest\n"
                              "@copy.page:\n\tlda (@r2),y\n\tsta (@r0),y\n\tiny\n"
                              "\tbne @copy.page\n\tinc @r3\n\tinc @r1\n\tdex\n\tbne @copy.page\n"
                              "@copy.rest:\n\tcpy @r4\n\tbeq @copy.done\n\tlda (@r2),y\n"
                              "\tsta (@r0),y\n\tiny\n\tbne @copy.rest\n@copy.done:\n\trts";
/* @r4 bytes from @r0 take @r2 */
/* with far pointers (D-142): @r0-@r2 the destination, @r3-@r5 the source (or @r3 the value),
 * @r6 the count; [dp],y */
static const char RT_COPY_FAR[] = "@copy:\t\t\t; @r6 bytes from [@r3] to [@r0]\n"
                                  "\tldy #0\n\tldx @r7\n\tbeq @copy.rest\n"
                                  "@copy.page:\n\tlda [@r3],y\n\tsta [@r0],y\n\tiny\n"
                                  "\tbne @copy.page\n\tinc @r4\n\tinc @r1\n\tdex\n"
                                  "\tbne @copy.page\n"
                                  "@copy.rest:\n\tcpy @r6\n\tbeq @copy.done\n\tlda [@r3],y\n"
                                  "\tsta [@r0],y\n\tiny\n\tbne @copy.rest\n@copy.done:\n\trts";
static const char RT_FILL_FAR[] = "@fill:\t\t\t; @r6 bytes from [@r0] take @r3\n"
                                  "\tlda @r3\n\tldy #0\n\tldx @r7\n\tbeq @fill.rest\n"
                                  "@fill.page:\n\tsta [@r0],y\n\tiny\n\tbne @fill.page\n"
                                  "\tinc @r1\n\tdex\n\tbne @fill.page\n@fill.rest:\n\tcpy @r6\n"
                                  "\tbeq @fill.done\n\tsta [@r0],y\n\tiny\n\tbne @fill.rest\n"
                                  "@fill.done:\n\trts";
static const char RT_FILL[] = "@fill:\t\t\t; @r4 bytes from @r0 take @r2\n"
                              "\tlda @r2\n\tldy #0\n\tldx @r5\n\tbeq @fill.rest\n"
                              "@fill.page:\n\tsta (@r0),y\n\tiny\n\tbne @fill.page\n\tinc @r1\n"
                              "\tdex\n\tbne @fill.page\n@fill.rest:\n\tcpy @r4\n"
                              "\tbeq @fill.done\n\tsta (@r0),y\n\tiny\n\tbne @fill.rest\n"
                              "@fill.done:\n\trts";

/* The 65816's, by the 5A22's multiplier (8 by 8 bits: 4202h, 4203h; the product in 4216h,
 * 8 cycles after) and divider (16 by 8: 4204h, 4205h, 4206h; the quotient in 4214h, the
 * remainder in 4216h, 16 cycles after). Its result read once that many cycles have gone
 * (between the write and the read's own instruction 5 or 13, the read taking 3 of its own
 * before its access), and the next operation started only then. Their calls from the interrupt's
 * code go to their copies of the 6502's (@i...): it could come between a write and its read. */
#define HW_WAIT_MUL "\tnop\n\tnop\n\tnop\n"
static const char HW_MUL8[] = "@mul8:\t\t\t; A * X: A\n"
                              "\tsta 0x4202\n\tstx 0x4203\n" HW_WAIT_MUL "\tlda 0x4216\n\trts";
static const char HW_MUL8W[] = "@mul8w:\t\t\t; A * X: @r4\n"
                               "\tsta 0x4202\n\tstx 0x4203\n" HW_WAIT_MUL
                               "\tlda 0x4216\n\tsta @r4\n\tlda 0x4217\n\tsta @r5\n\trts";
static const char HW_DIV8[] = "@div8:\t\t\t; A / X: A, the remainder X\n"
                              "\tsta 0x4204\n\tstz 0x4205\n\tstx 0x4206\n"
                              "\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n"
                              "\tldx 0x4216\n\tlda 0x4214\n\trts";
/* @r0 * @r2: a0*b0 + (a0*b1 + a1*b0) * 256; by a byte (@mul16.by's A): a0*b + a1*b * 256 */
static const char HW_MUL16[] = "@mul16:\t\t\t; @r0 * @r2: @r4\n"
                               "\tlda @r0\n\tsta 0x4202\n\tlda @r3\n\tsta 0x4203\n"
                               "\tlda @r2\n\tldx @r1\n\tldy 0x4216\n\tsta 0x4203\n"
                               "\tsty @r5\n\tnop\n\tldy 0x4216\n\tsty @r4\n\tldy 0x4217\n"
                               "\tstx 0x4202\n\tsta 0x4203\n\ttya\n\tclc\n\tadc @r5\n\tclc\n"
                               "\tadc 0x4216\n\tsta @r5\n\trts\n"
                               "@mul16.by:\n\tldx @r0\n\tstx 0x4202\n\tsta 0x4203\n"
                               "\tsta @r3\n\tldx @r1\n\tlda 0x4216\n\tsta @r4\n\tlda 0x4217\n"
                               "\tstx 0x4202\n\tldx @r3\n\tstx 0x4203\n\tclc\n\tnop\n\tnop\n"
                               "\tadc 0x4216\n\tsta @r5\n\trts";
/* @r0 / @r2: by a byte the divider's (@div16.by's in A: the remainder in A at the end); by a
 * word (256 up, a quotient of 8 bits) 8 turns of 16 bits, the dividend's low byte shifted out
 * of @r0's word (put high) and the quotient's bits in */
static const char HW_DIV16[] = "@div16:\t\t\t; @r0 / @r2: @r0, the remainder @r4\n"
                               "\tldy @r3\n\tbne @div16.word\n\tlda @r2\n"
                               "@div16.by:\n\tldx @r0\n\tstx 0x4204\n\tldx @r1\n\tstx 0x4205\n"
                               "\tsta 0x4206\n\tstz @r5\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n"
                               "\tlda 0x4214\n\tsta @r0\n\tlda 0x4215\n\tsta @r1\n"
                               "\tlda 0x4216\n\tsta @r4\n\trts\n"
                               "@div16.word:\n\tlda @r1\n\tldx @r0\n\tstx @r1\n\tstz @r0\n"
                               "\trep #0x20\n\tand #0x00FF\n\tldx #8\n"
                               "@div16.loop:\n\tasl @r0\n\trol a\n\tbcs @div16.take\n"
                               "\tcmp @r2\n\tbcc @div16.next\n"
                               "@div16.take:\n\tsbc @r2\n\tinc @r0\n"
                               "@div16.next:\n\tdex\n\tbne @div16.loop\n\tsta @r4\n"
                               "\tsep #0x20\n\trts";
/* 8.8 times 8.8: (a0*b0) / 256 + a0*b1 + a1*b0 + a1*b1 * 256 */
static const char HW_MULFIX[] = "@mulfix:\t\t\t; @r0 * @r2 / 256: @r4\n"
                                "\tlda @r0\n\tsta 0x4202\n\tlda @r2\n\tsta 0x4203\n"
                                "\tldx @r3\n\tldy @r1\n\tlda 0x4217\n\tsta @r4\n\tstz @r5\n"
                                "\tstx 0x4203\n\trep #0x20\n\tnop\n\tlda 0x4216\n\tclc\n"
                                "\tadc @r4\n\tsta @r4\n\tsep #0x20\n"
                                "\tsty 0x4202\n\tlda @r2\n\tsta 0x4203\n\trep #0x20\n\tclc\n"
                                "\tlda 0x4216\n\tadc @r4\n\tsta @r4\n\tsep #0x20\n"
                                "\tstx 0x4203\n\tclc\n\tlda @r5\n\tadc 0x4216\n\tsta @r5\n\trts";

/* The runtime's routines: the 6502's, the 65816's own; those each calls (bits of RUNTIME) */
#define RT(n) (1u << (n))
enum { RT_MUL8_I, RT_MUL8W_I, RT_DIV8_I, RT_DIV8S_I, RT_MUL16_I, RT_DIV16_I, RT_DIV16S_I,
       RT_MULFIX_I, RT_DIVFIX_I, RT_MULSFIX_I, RT_DIVSFIX_I, RT_SINCOS_I, RT_SQRTFIX_I,
       RT_ICALL_I, RT_COPY_I, RT_FILL_I };
static const struct {
    const char *name; /* its label */
    size_t use;       /* its Z51 flag (offsetof) */
    const char *text, *hw;
    unsigned needs;   /* (always earlier ones) */
    const char *far;  /* with far pointers (D-142); NULL: `text` */
} RUNTIME[] = {
    { "@mul8", offsetof(Z51, use_mul8), RT_MUL8, HW_MUL8, 0 },
    { "@mul8w", offsetof(Z51, m6_use_mul8w), RT_MUL8W, HW_MUL8W, 0 },
    { "@div8", offsetof(Z51, use_div8), RT_DIV8, HW_DIV8, 0 },
    { "@div8s", offsetof(Z51, use_div8s), RT_DIV8S, NULL, RT(RT_DIV8_I) },
    { "@mul16", offsetof(Z51, use_mul16), RT_MUL16, HW_MUL16, 0 },
    { "@div16", offsetof(Z51, use_div16), RT_DIV16, HW_DIV16, 0 },
    { "@div16s", offsetof(Z51, use_div16s), RT_DIV16S, NULL, RT(RT_DIV16_I) },
    { "@mulfix", offsetof(Z51, use_mulfix), RT_MULFIX, HW_MULFIX, 0 },
    { "@divfix", offsetof(Z51, use_divfix), RT_DIVFIX, NULL, 0 },
    { "@mulsfix", offsetof(Z51, use_mulsfix), RT_MULSFIX, NULL, RT(RT_MULFIX_I) },
    { "@divsfix", offsetof(Z51, use_divsfix), RT_DIVSFIX, NULL, RT(RT_DIVFIX_I) },
    { "@sincos", offsetof(Z51, use_sincos), RT_SINCOS, NULL, RT(RT_MULFIX_I) | RT(RT_MUL8W_I) },
    { "@sqrtfix", offsetof(Z51, use_sqrtfix), RT_SQRTFIX, NULL, 0 },
    { "@icall", offsetof(Z51, m6_use_icall), RT_ICALL, NULL, 0 },
    { "@copy", offsetof(Z51, m6_use_copy), RT_COPY, NULL, 0, RT_COPY_FAR },
    { "@fill", offsetof(Z51, m6_use_fill), RT_FILL, NULL, 0, RT_FILL_FAR },
};

static bool *rt_use(Z51 *r, size_t i)
{
    return (bool *)((char *)r + RUNTIME[i].use);
}

/* Whether routine i (or one it calls) is the 65816's own: the interrupt's code has a copy */
static bool rt_own(size_t i)
{
    unsigned needs = RUNTIME[i].needs;
    for (size_t k = 0; k < i; k++) {
        if (needs >> k & 1 && rt_own(k)) {
            return true;
        }
    }
    return RUNTIME[i].hw != NULL;
}

/* Its index by `name` (@x or @x.entry) */
static size_t rt_index(const char *name)
{
    size_t n = strcspn(name, ".");
    for (size_t i = 0; i < CORE_ARRAY_COUNT(RUNTIME); i++) {
        if (strlen(RUNTIME[i].name) == n && !strncmp(RUNTIME[i].name, name, n)) {
            return i;
        }
    }
    CORE_ASSERT(false);
    return 0;
}

void z51_m6_call_rt(Z51 *r, const char *name)
{
    size_t i = rt_index(name);
    int bank = r->cur && z51_banks_apart(r) ? z51_fn_bank(r->cur) : -1;
    bool irq = r->cur && (r->cur->reach & 2 || r->cur->interrupt);
    if (bank >= 0 && i == RT_ICALL_I) {   /* (to the program's functions only) */
        r->m6_near_icall = true;
        z51_emit(r, "jsl @near.icall");
    } else if (bank >= 0) {   /* (a bank's own copy: its JSRs stay in it) */
        *(irq ? &r->m6_birt[bank] : &r->m6_brt[bank]) |= RT(i);
        z51_emit(r, "jsr @b%d%s%s", bank, irq ? "i" : "", name + 1);
    } else if (r->profile->cpu == Z51_CPU_65816 && irq && rt_own(i)) {
        r->m6_irt |= RT(i);
        z51_emit(r, "jsr @i%s", name + 1);
    } else {
        *rt_use(r, i) = true;
        z51_emit(r, "jsr %s", name);
    }
}

/* A routine as a copy of its own: the names of those copied made `prefix`... (the interrupt's
 * @i..., the 65816's own; a SNES bank's @bN..., all) */
static void out_copy(Z51 *r, const char *text, const char *prefix, bool all)
{
    CoreStrBuf b;
    core_strbuf_init(&b);
    for (const char *p = text; *p;) {
        size_t hit = 0;
        for (size_t i = 0; *p == '@' && i < CORE_ARRAY_COUNT(RUNTIME) && !hit; i++) {
            size_t n = strlen(RUNTIME[i].name);
            if ((all || rt_own(i)) && !strncmp(p, RUNTIME[i].name, n) &&
                !isalnum((unsigned char)p[n])) {
                hit = n;
            }
        }
        if (hit) {
            core_strbuf_append_cstr(&b, prefix);
            core_strbuf_append(&b, p + 1, hit - 1);
            p += hit;
        } else {
            core_strbuf_append_char(&b, *p++);
        }
    }
    z51_out_rt(r, core_strbuf_cstr(&b));
    core_strbuf_fini(&b);
}

/* The routines `used` names, with those they call */
static unsigned rt_closure(unsigned used)
{
    for (size_t i = CORE_ARRAY_COUNT(RUNTIME); i-- > 0;) {
        used |= used >> i & 1 ? RUNTIME[i].needs : 0u;
    }
    return used;
}

/* Routine i's text: the 65816's own where it has one */
/* routine i's own code, the 6502's (the interrupt's copies: `hw` NULL) */
static const char *rt_soft(const Z51 *r, size_t i)
{
    return r->far_ptrs && RUNTIME[i].far ? RUNTIME[i].far : RUNTIME[i].text;
}

static const char *rt_text(const Z51 *r, size_t i)
{
    return r->profile->cpu == Z51_CPU_65816 && RUNTIME[i].hw ? RUNTIME[i].hw : rt_soft(r, i);
}

void z51_m6_runtime(Z51 *r)
{
    unsigned used = 0, irq = rt_closure(r->m6_irt);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(RUNTIME); i++) {
        used |= *rt_use(r, i) ? RT(i) : 0u;
    }
    used = rt_closure(used);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(RUNTIME); i++) {
        if (used >> i & 1) {
            z51_out_rt(r, rt_text(r, i));
        }
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(RUNTIME); i++) {
        if (irq >> i & 1) {
            out_copy(r, rt_soft(r, i), "@i", false);
        }
    }
}

/* ---------------------------------------------------------------- the zero page */

/* The generator's bytes there besides its temporaries: @ptr, @ip (3 each with far pointers),
 * @r0-@r7, @frames */
#define ZP_FIXED(r) (2 * z51_far_size(r, Z51_T_BYTE) + 8 + 1)

void z51_m6_zero_page(Z51 *r)
{
    char buf[80];
    z51_out_line(r, "; the zero page: the temporaries, the pointers, the runtime's, the frames");
    snprintf(buf, sizeof buf, "\torg %d", (int)r->profile->zp);
    z51_out_line(r, buf);
    snprintf(buf, sizeof buf, "@t:\tds %d", r->m6_tmax[0]);
    z51_out_line(r, buf);
    snprintf(buf, sizeof buf, "@it:\tds %d", r->m6_tmax[1]);
    z51_out_line(r, buf);
    snprintf(buf, sizeof buf, "@ptr:\tds %d\n@ip:\tds %d", z51_far_size(r, Z51_T_BYTE),
             z51_far_size(r, Z51_T_BYTE));
    z51_out_text(r, buf);
    z51_out_text(r, "@r0:\tds 8\n@frames:\tds 1");
    for (int i = 0; i < 2; i++) {
        if (r->m6_fa[i]) {
            snprintf(buf, sizeof buf, "@%sfa:\tds %d", i ? "i" : "", r->m6_fa[i]);
            z51_out_line(r, buf);
        }
    }
    for (int i = 1; i < 8; i++) {
        snprintf(buf, sizeof buf, "@r%d\tequ @r0+%d", i, i);
        z51_out_line(r, buf);
    }
}

/* ---------------------------------------------------------------- the calls into a bank */

/* A call into a bank (D-134), by context (the program's, the interrupt's: their own bytes): A
 * kept in @fa round the paging when it is an argument, the bank to go back to on the stack
 * (the interrupt can page round the program's calls: @page keeps @bankm first, and the
 * interrupt's paging puts it back whole). Back through @farret, A, X, Y and the flags kept; with
 * no result, the bank before paged in by @page itself */
static void gen_far(Z51 *r, const Z51Fn *f, int ctx, bool *back)
{
    char buf[300];
    const char *c = ctx ? "i" : "";
    bool a = false, ret = f->rtype != Z51_T_VOID;
    for (int i = 0; i < f->nparams; i++) {
        a |= f->params[i].reg == Z51_R_A || f->params[i].reg == Z51_R_AX;
    }
    snprintf(buf, sizeof buf, "@%sfar.%s:\t\t; %s in bank %d", c, f->s->label, f->s->name,
             z51_fn_bank(f));
    z51_out_line(r, buf);
    if (a) {
        snprintf(buf, sizeof buf, "\tsta @%sfa", c);
        z51_out_line(r, buf);
    }
    snprintf(buf, sizeof buf, "\tlda @bankm\n\tpha\n\tlda #%d\n\tjsr @page", z51_fn_bank(f));
    z51_out_text(r, buf);
    if (a) {
        snprintf(buf, sizeof buf, "\tlda @%sfa", c);
        z51_out_line(r, buf);
    }
    snprintf(buf, sizeof buf, "\tjsr %s", f->s->label);
    z51_out_line(r, buf);
    snprintf(buf, sizeof buf, ret ? "\tjmp @%sfarret" : "\tpla\n\tjmp @page", c);
    z51_out_text(r, buf);
    snprintf(buf, sizeof buf, "@%sfar.%s.@end:", c, f->s->label);   /* (the debugger's) */
    z51_out_line(r, buf);
    r->m6_fa[ctx] = CORE_MAX(r->m6_fa[ctx], ret ? 2 : a);
    *back |= ret;
}

/* ---------------------------------------------------------------- the SNES's banks (D-141) */

/* A stub's call of `to` with the data bank of the stub's bank, the caller's back after it, and
 * RTL; the flags kept round PLB going in when they come with a register's argument (`in`) and
 * coming out when they are the result (`out`: a result in Z) */
static void snes_stub(Z51 *r, const char *label, const char *to, const char *what, bool in,
                      bool out)
{
    char buf[300];
    snprintf(buf, sizeof buf, "%s:\t\t; %s\n%s\n\tjsr %s\n%s\n%s.@end:", label, what,
             in ? "\tphb\n\tphp\n\tphk\n\tplb\n\tplp" : "\tphb\n\tphk\n\tplb", to,
             out ? "\tphp\n\txba\n\tpla\n\tplb\n\tpha\n\txba\n\tplp\n\trtl" : "\tplb\n\trtl",
             label);
    z51_out_text(r, buf);
}

/* f's stub: the flags kept for its registers' arguments, a result in Z */
static void snes_fn_stub(Z51 *r, const char *label, Z51Fn *f, const char *what)
{
    bool regs = false;
    for (int i = 0; i < f->nparams; i++) {
        regs |= f->params[i].reg != Z51_R_NONE;
    }
    snes_stub(r, label, f->s->label, what, regs, f->rreg == Z51_F_ZERO);
}

void z51_m6_bank_code(Z51 *r, int bank)
{
    char buf[200];
    for (int i = 0; i < r->nfns; i++) {   /* (the check's: calls from any bank) */
        Z51Fn *f = r->fns[i];
        if (f->reach && f->far && z51_fn_bank(f) == bank) {
            snprintf(buf, sizeof buf, "%s in bank %d", f->s->name, bank);
            snes_fn_stub(r, z51_strf(r, "@far.%s", f->s->label), f, buf);
        }
    }
    unsigned used = rt_closure(r->m6_brt[bank]), irq = rt_closure(r->m6_birt[bank]);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(RUNTIME); i++) {
        if (used >> i & 1) {
            snprintf(buf, sizeof buf, "@b%d", bank);
            out_copy(r, rt_text(r, i), buf, true);
        }
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(RUNTIME); i++) {
        if (irq >> i & 1) {
            snprintf(buf, sizeof buf, "@b%di", bank);
            out_copy(r, rt_soft(r, i), buf, true);
        }
    }
}

/* The program's functions a bank's code calls (@near.f), its calls through a pointer and its
 * halt()s, in bank 0 */
static void snes_nears(Z51 *r)
{
    char buf[200];
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (f->m6_far & 4) {
            snprintf(buf, sizeof buf, "%s from a bank", f->s->name);
            snes_fn_stub(r, z51_strf(r, "@near.%s", f->s->label), f, buf);
        }
    }
    if (r->m6_near_icall) {
        r->m6_use_icall = true;
        snes_stub(r, "@near.icall", "@icall", "a call through a pointer from a bank", true, true);
    }
    if (r->m6_near_halt) {   /* (the RAM's frames: any data bank) */
        z51_out_text(r, "@near.halt:\t\t; halt() in a bank\n\tjsr @halt\n\trtl");
    }
}

void z51_m6_fars(Z51 *r)
{
    char buf[300];
    bool any = false, back[2] = { false, false };
    if (z51_banks_apart(r)) {
        snes_nears(r);
        return;
    }
    for (int i = 0; i < r->nfns; i++) {
        for (int ctx = 0; ctx < 2; ctx++) {
            if (r->fns[i]->m6_far >> ctx & 1) {
                gen_far(r, r->fns[i], ctx, &back[ctx]);
                any = true;
            }
        }
    }
    for (int ctx = 0; ctx < 2; ctx++) {
        const char *c = ctx ? "i" : "";
        if (back[ctx]) {
            snprintf(buf, sizeof buf,
                     "@%sfarret:\n\tsta @%sfa\n\tphp\n\tpla\n\tsta @%sfa+1\n\tpla\n"
                     "\tjsr @page\n\tlda @%sfa+1\n\tpha\n\tlda @%sfa\n\tplp\n\trts",
                     c, c, c, c, c);
            z51_out_text(r, buf);
        }
    }
    if (!any) {
        return;
    }
    z51_out_line(r, "; the bank paged in at 8000h: the mapper's");
    z51_out_text(r, r->profile->mapper->page);
    if (r->profile->mapper->table) {   /* each bank's number, up to the last bank { }'s */
        int last = 0;
        size_t n = (size_t)snprintf(buf, sizeof buf, "@page.banks:\n\tdb 0");
        for (int i = 0; i < r->nbds; i++) {
            last = CORE_MAX(last, r->bds[i]->bank);
        }
        for (int b = 1; b <= last && n < sizeof buf - 8; b++) {
            n += (size_t)snprintf(buf + n, sizeof buf - n, ",%d", b);
        }
        z51_out_text(r, buf);
    }
}

/* Whether the locals fit in the zero page, with the generator's bytes (its temporaries'
 * most: 32) */
bool z51_m6_locals_fit(const Z51 *r)
{
    return r->overlay + ZP_FIXED(r) + 32 <= 0x100 - r->profile->zp;
}

/* ---------------------------------------------------------------- the peephole */

/* The operand of `\t<mn> x` (NULL: another instruction); a plain address when `plain` (no
 * index, no #) */
static const char *operand_of(const char *line, const char *mn, bool plain)
{
    size_t n = strlen(mn);
    if (!line || line[0] != '\t' || strncmp(line + 1, mn, n) || line[n + 1] != ' ') {
        return NULL;
    }
    const char *x = line + n + 2;
    return plain && strpbrk(x, ",(#") ? NULL : x;
}

/* A word copied, then copied on from there (a value stored, then the runtime's argument):
 *     lda a / sta b / lda a+1 / sta b+1 / lda b / sta c / lda b+1 / sta c+1
 * becomes lda a / sta b / sta c / lda a+1 / sta b+1 / sta c+1 */
static bool copy_on(Z51Lines *L, const int *at)
{
    const char *a0 = operand_of(L->text[at[0]], "lda", false),
               *b0 = operand_of(L->text[at[1]], "sta", true),
               *a1 = operand_of(L->text[at[2]], "lda", false),
               *b1 = operand_of(L->text[at[3]], "sta", true),
               *r0 = operand_of(L->text[at[4]], "lda", true),
               *c0 = operand_of(L->text[at[5]], "sta", true),
               *r1 = operand_of(L->text[at[6]], "lda", true),
               *c1 = operand_of(L->text[at[7]], "sta", true);
    if (!a0 || !b0 || !a1 || !b1 || !r0 || !c0 || !r1 || !c1 || strcmp(r0, b0) ||
        strcmp(r1, b1) || !strcmp(c0, a1) || !strcmp(c0, b1)) {
        return false;
    }
    char *lda1 = L->text[at[2]], *sta_c0 = L->text[at[5]];
    L->text[at[2]] = sta_c0;                /* sta c */
    L->text[at[5]] = L->text[at[7]];        /* sta c+1 */
    L->text[at[7]] = NULL;
    char *sta_b1 = L->text[at[3]];
    L->text[at[3]] = lda1;                  /* lda a+1 */
    core_free(L->text[at[4]]);
    L->text[at[4]] = sta_b1;                /* sta b+1 */
    z51_drop(L, at[6]);
    return true;
}

/* Whether the code the interrupt runs (its fn and those it calls) calls the runtime's routines,
 * which work in @r0-@r7 (not @halt), or works in them itself (an asm fn's) */
static bool interrupt_uses_runtime(Z51 *r, Z51Lines *L)
{
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        int at = (f->reach & 2 || f->interrupt) && !f->is_inline
                     ? z51_find_label_line(L, f->s->label)
                     : -1;
        const char *end = z51_strf(r, "%s.@end:", f->s->label);
        for (int k = at; k >= 0 && k < L->n; k++) {
            const char *l = L->text[k];
            if (l && !strncmp(l, end, strlen(end))) {
                break;
            }
            if (l && ((!strncmp(l, "\tjsr @", 6) && strncmp(l + 5, "@halt", 5)) ||
                      (!strncmp(l, "\tjsl ", 5) && strncmp(l + 5, "@near.halt", 10)))) {
                return true;
            }
            const char *x = l ? strstr(l, "@r") : NULL;
            if (x && x[2] >= '0' && x[2] <= '7' && !strstr(l, Z51_M6_KEEP)) {
                return true;
            }
        }
    }
    return false;
}

/* Whether x is a generator's temporary (@t, @it and their bytes): dead once its expression is
 * worked out */
static bool temporary(const char *x)
{
    return x && (!strncmp(x, "@t", 2) || !strncmp(x, "@it", 3)) && !strchr(x, ',');
}

/* Whether y is the byte after x (`@t+2` and `@t+3`, `@t` and `@t+1`) */
static bool next_byte(const char *x, const char *y)
{
    const char *px = strchr(x, '+'), *py = strchr(y, '+');
    size_t nx = px ? (size_t)(px - x) : strlen(x), ny = py ? (size_t)(py - y) : strlen(y);
    return nx == ny && !strncmp(x, y, nx) &&
           (py ? atoi(py + 1) : 0) == (px ? atoi(px + 1) : 0) + 1;
}

/* A word worked out in a temporary only to be read into A and X (a result):
 *     sta t / lda a / adc b / sta t+1 / ldx t+1 / lda t
 * becomes tay / lda a / adc b / tax / tya (any of adc sbc and ora eor; a and b not t's low byte,
 * not by Y) */
static bool ax_result(Z51Lines *L, const int *at)
{
    static const char *const OPS[] = { "adc", "sbc", "and", "ora", "eor" };
    const char *t0 = operand_of(L->text[at[0]], "sta", true),
               *a = operand_of(L->text[at[1]], "lda", false),
               *t1 = operand_of(L->text[at[3]], "sta", true),
               *x1 = operand_of(L->text[at[4]], "ldx", true),
               *x0 = operand_of(L->text[at[5]], "lda", true), *b = NULL;
    for (size_t k = 0; k < CORE_ARRAY_COUNT(OPS) && !b; k++) {
        b = operand_of(L->text[at[2]], OPS[k], false);
    }
    if (!temporary(t0) || !a || !b || !t1 || !x1 || !x0 || strcmp(x0, t0) || strcmp(x1, t1) ||
        !next_byte(t0, t1) || strstr(a, ",y") || strstr(b, ",y") || !strcmp(a, t0) ||
        !strcmp(b, t0)) {
        return false;
    }
    core_free(L->text[at[0]]), L->text[at[0]] = core_str_dup("\ttay");
    core_free(L->text[at[3]]), L->text[at[3]] = core_str_dup("\ttax");
    z51_drop(L, at[4]);
    core_free(L->text[at[5]]), L->text[at[5]] = core_str_dup("\ttya");
    return true;
}

/* the instruction before line i (none: -1, or a label there: control may come from elsewhere) */
static int line_before(Z51Lines *L, int i)
{
    for (i--; i >= 0; i--) {
        if (L->text[i] && !z51_is_comment(L->text[i])) {
            return L->text[i][0] == '\t' ? i : -1;
        }
    }
    return -1;
}

/* Whether line is instruction mn ("\tlda"), with an operand or none */
static bool is_insn(const char *line, const char *mn)
{
    return !strncmp(line, mn, 4) && (line[4] == ' ' || !line[4]);
}

/* Whether line i reads the N and Z flags, or may (a branch, PHP; an RTS of a result in a flag
 * (Z51_M6_FLAGS) and JMP: read where they go; a label: the code there; none) */
static bool reads_nz(Z51Lines *L, int i)
{
    static const char *const READERS[] = { "\tbeq", "\tbne", "\tbmi", "\tbpl", "\tphp", "\trts",
                                           "\trti", "\tjmp" };
    if (i < 0 || !L->text[i] || L->text[i][0] != '\t') {
        return true;
    }
    if (!strcmp(L->text[i], "\trts")) {
        return false;
    }
    for (size_t k = 0; k < CORE_ARRAY_COUNT(READERS); k++) {
        if (is_insn(L->text[i], READERS[k])) {
            return true;
        }
    }
    return false;
}

/* Whether line i sets N and Z by the A it leaves */
static bool sets_nz_by_a(Z51Lines *L, int i)
{
    static const char *const SETTERS[] = { "\tlda", "\tpla", "\ttxa", "\ttya", "\tadc", "\tsbc",
                                           "\tand", "\tora", "\teor" };
    for (size_t k = 0; i >= 0 && L->text[i] && k < CORE_ARRAY_COUNT(SETTERS); k++) {
        if (is_insn(L->text[i], SETTERS[k])) {
            return true;
        }
    }
    return false;
}

/* A's N and Z flags as they were before line at[0] when the lines at[0..n-1] go: the next
 * does not read them, or they were set by A */
static bool flags_kept(Z51Lines *L, const int *at, int n, int k)
{
    return (n < k && !reads_nz(L, at[n])) || sets_nz_by_a(L, line_before(L, at[0]));
}

/* Whether line is a branch round a JMP (`b<cond> $+5`) */
static bool branch_round(const char *line)
{
    return line && strlen(line) == 8 && line[0] == '\t' && line[1] == 'b' &&
           !strcmp(line + 4, " $+5");
}

/* Lines that leave A as it is and do not write memory but through A or the registers: their
 * mnemonics; whether they set N and Z by something else than A */
static const struct {
    const char *mn;
    bool flags;
} KEEP_A[] = {
    { "sta", false }, { "stx", false }, { "sty", false }, { "clc", false }, { "sec", false },
    { "tax", false }, { "tay", false }, { "cmp", true },  { "cpx", true },  { "cpy", true },
    { "ldx", true },  { "ldy", true },  { "inx", true },  { "iny", true },  { "dex", true },
    { "dey", true },  { "bcc", false }, { "bcs", false }, { "beq", false }, { "bne", false },
    { "bmi", false }, { "bpl", false },
};

/* line's entry in KEEP_A (a branch falls through), or -1 */
static int keeps_a(const char *line)
{
    for (size_t q = 0; line && line[0] == '\t' && q < CORE_ARRAY_COUNT(KEEP_A); q++) {
        if (!strncmp(line + 1, KEEP_A[q].mn, 3) && (line[4] == ' ' || line[4] == 0)) {
            return (int)q;
        }
    }
    return -1;
}

static bool labelled(const Z51Sym *s, const char *operand, size_t n)
{
    return s->kind == Z51_S_VAR && s->label && strlen(s->label) == n &&
           !strncmp(s->label, operand, n);
}

/* the variable (a global, a local) whose label `operand` begins with (to its + or ,), or NULL */
static const Z51Sym *variable_of(const Z51 *r, const char *operand)
{
    size_t n = strcspn(operand, "+,");
    for (int i = 0; i < r->nsyms; i++) {
        if (labelled(r->syms[i], operand, n)) {
            return r->syms[i];
        }
    }
    for (int i = 0; i < r->nfns; i++) {
        for (int k = 0; k < r->fns[i]->nlocals; k++) {
            if (labelled(r->fns[i]->locals[k], operand, n)) {
                return r->fns[i]->locals[k];
            }
        }
    }
    return NULL;
}

/* whether a store by an index into `w` leaves `v` as it was: v one of the compiler's variables
 * (not placed) or its own temporaries (@...), w a variable placed by @ past the memory the
 * program's variables take (the hardware's registers: the SNES's DMA channels at 4300h) or
 * another of the compiler's arrays (its elements, by an index inside it) */
static bool apart(const Z51 *r, const char *w, const char *v)
{
    const Z51Sym *ws = variable_of(r, w), *vs = *v == '@' ? NULL : variable_of(r, v);
    if (!ws || !(*v == '@' || (vs && !vs->at))) {
        return false;
    }
    return ws->at ? (uint32_t)ws->addr >= r->profile->top
                  : ws != vs && z51_kind_of(r, ws->type) == Z51_TY_ARRAY;
}

/* A known to be v (`lda v` or `sta v`: v a number, or a variable, not a register's address)
 * read again (`lda v`) past lines that keep it (KEEP_A's, none writing v but STA): that read
 * dropped, when the flags it would set are not read or are what they were. Or A pushed and
 * pulled at once (pha / pla): both dropped, as the flags allow. */
static bool reread(const Z51 *r, Z51Lines *L, const int *at, int k)
{
    if (!strcmp(L->text[at[0]], "\tpha") && !strcmp(L->text[at[1]], "\tpla")) {
        if (!flags_kept(L, at, 2, k)) {
            return false;
        }
        z51_drop(L, at[0]);
        z51_drop(L, at[1]);
        return true;
    }
    bool loaded = operand_of(L->text[at[0]], "lda", false) != NULL;
    const char *v = loaded ? operand_of(L->text[at[0]], "lda", false)
                           : operand_of(L->text[at[0]], "sta", true);
    const char *ix = v && !loaded && !strchr(v, '(') ? strchr(v, ',') : NULL;
    if (ix && !strcmp(ix, ",x")) {
        const char *again = operand_of(L->text[at[1]], "lda", false);   /* sta v,x / lda v,x */
        const Z51Sym *s = variable_of(r, v);                             /* (RAM's v) */
        if (!again || strcmp(again, v) || !s || s->at ||
            (!sets_nz_by_a(L, line_before(L, at[0])) && (k < 3 || reads_nz(L, at[2])))) {
            return false;
        }
        z51_drop(L, at[1]);
        return true;
    }
    if (!v || strpbrk(v, ",(") || (*v >= '0' && *v <= '9')) {
        return false;
    }
    bool by_a = loaded || sets_nz_by_a(L, line_before(L, at[0]));
    for (int j = 1; j < k; j++) {
        const char *again = operand_of(L->text[at[j]], "lda", false);
        if (again && !strcmp(again, v)) {
            if (!by_a && (j + 1 >= k || reads_nz(L, at[j + 1]))) {
                return false;
            }
            z51_drop(L, at[j]);
            return true;
        }
        int q = keeps_a(L->text[at[j]]);
        if (q < 0 && !strncmp(L->text[at[j]], "\tjmp ", 5) && branch_round(L->text[at[j - 1]])) {
            continue;   /* (a branch round a JMP: past it only when the branch is taken) */
        }
        const char *w = operand_of(L->text[at[j]], KEEP_A[q < 0 ? 0 : q].mn, false);
        bool store = q >= 0 && KEEP_A[q].mn[0] == 's' && KEEP_A[q].mn[1] == 't';
        if (q < 0 || (store && *v != '#' && (q > 0 || strchr(w, '(') ||
                                             (strchr(w, ',') && !apart(r, w, v))))) {
            return false;   /* (X or Y stored, or A by a pointer or an index: maybe into v, a
                             * variable sharing its memory) */
        }
        by_a = by_a && !KEEP_A[q].flags;
    }
    return false;
}

/* the target of `\tjmp x` (x a label), or NULL */
static const char *jump_target(const char *line)
{
    const char *x = operand_of(line, "jmp", true);
    return x && *x != '$' ? x : NULL;
}

/* The instruction a label's code begins with (past labels and comments), or -1 */
static int code_at(Z51Lines *L, const char *label)
{
    int i = z51_find_label_line(L, label);
    while (i >= 0 && (i = z51_next_line(L, i)) >= 0 && L->text[i][0] != '\t') {
        if (z51_piece_marker(L->text[i])) {
            return -1;   /* (what follows is another piece: the layout may move it) */
        }
    }
    return i;
}

/* Jumps threaded: a JMP to a JMP goes to where that one goes; to an RTS, an RTS (not the JMP of
 * a branch round it: its $+5); to the next line in its piece, none */
static void thread_jumps(Z51Lines *L, const bool *own)
{
    for (int i = 0; i < L->n; i++) {
        const char *x = own[i] ? NULL : jump_target(L->text[i]);
        if (!x) {
            continue;
        }
        int b = line_before(L, i);
        bool round = b >= 0 && branch_round(L->text[b]);
        for (int hops = 0; hops < 8; hops++) {
            int t = code_at(L, x);
            const char *y = t >= 0 && !own[t] ? jump_target(L->text[t]) : NULL;
            if (!y || !strcmp(y, x)) {
                break;
            }
            x = y;
        }
        char buf[300];
        snprintf(buf, sizeof buf, "\tjmp %s", x);
        int t = code_at(L, x), next = z51_next_line(L, i);
        while (next >= 0 && L->text[next][0] != '\t' && !z51_piece_marker(L->text[next]) &&
               strncmp(L->text[next], x, strlen(x))) {
            next = z51_next_line(L, next);
        }
        if (next >= 0 && L->text[next][0] != '\t' && !z51_piece_marker(L->text[next])) {
            /* to the next line (not in another piece: the layout may move that one) */
            z51_drop(L, i);
            if (round) {
                z51_drop(L, b);
            }
            continue;
        }
        if (!round && t >= 0 && !own[t] && !strcmp(L->text[t], "\trts")) {
            snprintf(buf, sizeof buf, "\trts");
        }
        core_free(L->text[i]);
        L->text[i] = core_str_dup(buf);
    }
}

/* X set from v at line i: `ldx v`, or `lda v` / `asl a` (any) / `tax`; its lines (0: neither) */
static int x_from(Z51Lines *L, int i, const char **v)
{
    if ((*v = operand_of(L->text[i], "ldx", true)) != NULL) {
        return 1;
    }
    if ((*v = operand_of(L->text[i], "lda", true)) == NULL) {
        return 0;
    }
    int n = 1;
    for (i = z51_next_line(L, i); i >= 0 && !strcmp(L->text[i], "\tasl a");
         i = z51_next_line(L, i)) {
        n++;
    }
    return i >= 0 && !strcmp(L->text[i], "\ttax") && n > 1 ? n + 1 : 0;
}

/* Whether line i leaves X and memory but A's stores by X and the absolute ones (none writes v
 * then) as they are, and falls through */
static bool keeps_x(const char *line, const char *v)
{
    static const char *const CHANGE[] = { "ldx", "tax", "inx", "dex", "txs", "jsr", "jmp", "rts",
                                          "rti", "brk", "inc", "dec", "stx", "sty", "plp",
                                          "jsl", "rtl", "rep", "sep" };
    if (!line || line[0] != '\t' || line[1] == 'b') {
        return false;   /* (a label, a branch: another way in or out) */
    }
    for (size_t k = 0; k < CORE_ARRAY_COUNT(CHANGE); k++) {
        if (!strncmp(line + 1, CHANGE[k], 3)) {
            return false;
        }
    }
    const char *w = operand_of(line, "sta", false);
    w = w ? w : operand_of(line, "stz", false);   /* (the 65816's) */
    return !w || (strcmp(w, v) && !strchr(w, '(') && !strstr(w, ",y"));
}

/* Whether the carry is set before it is read from line i on (its next lines) */
static bool carry_dead(Z51Lines *L, int i)
{
    static const char *const SETS[] = { "clc", "sec", "cmp", "cpx", "cpy", "asl", "lsr" };
    for (int n = 0; i >= 0 && n < 6; n++, i = z51_next_line(L, i)) {
        const char *l = L->text[i];
        if (!strcmp(l, "\trts")) {
            return true;
        }
        if (l[0] != '\t' || l[1] == 'b' || !strncmp(l, "\tadc", 4) || !strncmp(l, "\tsbc", 4) ||
            !strncmp(l, "\trol", 4) || !strncmp(l, "\tror", 4) || !strncmp(l, "\tj", 2) ||
            !strncmp(l, "\trt", 3)) {
            return false;
        }
        for (size_t k = 0; k < CORE_ARRAY_COUNT(SETS); k++) {
            if (!strncmp(l + 1, SETS[k], 3)) {
                return true;
            }
        }
    }
    return false;
}

/* Whether N and Z are set before they are read from line i on (its next lines, in a straight
 * run: stores and pushes pass) */
static bool nz_dead(Z51Lines *L, int i)
{
    static const char *const PASS[] = { "\tsta", "\tstx", "\tsty", "\tstz", "\tclc", "\tsec",
                                        "\tpha" };
    static const char *const SET[] = { "\tldx", "\tldy", "\tinx", "\tdex", "\tiny", "\tdey",
                                       "\tcmp", "\tcpx", "\tcpy", "\ttax", "\ttay", "\tasl",
                                       "\tlsr", "\trol", "\tror", "\tbit" };
    for (int n = 0; i >= 0 && n < 6; n++, i = z51_next_line(L, i)) {
        const char *l = L->text[i];
        if (!strcmp(l, "\trts") || sets_nz_by_a(L, i)) {
            return true;
        }
        bool pass = false;
        for (size_t k = 0; k < CORE_ARRAY_COUNT(SET); k++) {
            if (is_insn(l, SET[k])) {
                return true;
            }
        }
        for (size_t k = 0; k < CORE_ARRAY_COUNT(PASS); k++) {
            pass = pass || is_insn(l, PASS[k]);
        }
        if (!pass) {
            return false;
        }
    }
    return false;
}

/* X set from v again as it was (an element's index for its next field), nothing between
 * changing X or v: the second dropped, when what it leaves in A and the flags is not read (the
 * next line loads A; the carry its ASLs set set again first) */
static void x_again(Z51Lines *L, const bool *own)
{
    for (int i = 0; i < L->n; i++) {
        const char *v, *w;
        int n = L->text[i] && !own[i] ? x_from(L, i, &v) : 0;
        if (!n) {
            continue;
        }
        int j = i;
        for (int k = 0; k < n; k++) {
            j = z51_next_line(L, j);
        }
        for (int steps = 0; j >= 0 && steps < 24 && !own[j]; steps++) {
            int m = x_from(L, j, &w);
            if (m == n && !strcmp(v, w)) {
                int after = j;
                for (int k = 0; k < m; k++) {
                    after = z51_next_line(L, after);
                }
                bool a_loaded = after >= 0 && (operand_of(L->text[after], "lda", false) ||
                                               !strcmp(L->text[after], "\tpla"));
                if (m == 1 ? !a_loaded && !nz_dead(L, after)   /* (LDX: A as it was) */
                           : !a_loaded || !carry_dead(L, z51_next_line(L, after))) {
                    break;
                }
                for (int k = 0; k < m; k++) {   /* (and on: X is still v's) */
                    int next = z51_next_line(L, j);
                    z51_drop(L, j);
                    j = next;
                }
                continue;
            }
            if (!keeps_x(L->text[j], v)) {
                break;
            }
            j = z51_next_line(L, j);
        }
    }
}

/* the rules on each window of lines (not the program's own assembly) */
static void rules_pass(const Z51 *r, Z51Lines *L, const bool *own)
{
    static const struct {
        int n;   /* its lines */
        bool (*apply)(Z51Lines *L, const int *at);
    } RULES[] = { { 8, copy_on }, { 6, ax_result } };
    for (int i = 0; i < L->n; i++) {
        int at[8], k = 0;
        for (int j = i; k < 8 && j >= 0; j = z51_next_line(L, j)) {
            if (k == 0 && (!L->text[j] || z51_is_comment(L->text[j]))) {
                break;
            }
            if (own[j]) {
                break;
            }
            at[k++] = j;
        }
        bool done = false;
        for (size_t q = 0; q < CORE_ARRAY_COUNT(RULES) && !done; q++) {
            done = k >= RULES[q].n && RULES[q].apply(L, at);
        }
        if (!done && k >= 2) {
            reread(r, L, at, k);
        }
    }
}

void z51_m6_peephole(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L), keep = interrupt_uses_runtime(r, &L);
    for (int i = 0; i < L.n && !keep; i++) {
        if (L.text[i] && strstr(L.text[i], Z51_M6_KEEP)) {
            z51_drop(&L, i);
        }
    }
    rules_pass(r, &L, own);
    x_again(&L, own);
    rules_pass(r, &L, own);   /* (what X's again left: A's reads again) */
    thread_jumps(&L, own);
    core_free(own);
    z51_join_out(r, &L);
}

/* ---------------------------------------------------------------- branches */

static const struct {
    const char *cond, *not;
} CONDS[] = {
    { "eq", "ne" }, { "ne", "eq" }, { "cc", "cs" }, { "cs", "cc" },
    { "mi", "pl" }, { "pl", "mi" }, { "vc", "vs" }, { "vs", "vc" },
};

static const char *not_cond(const char *cond)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(CONDS); i++) {
        if (!strcmp(CONDS[i].cond, cond)) {
            return CONDS[i].not;
        }
    }
    return NULL;
}

void z51_m6_branch(Z51 *r, const char *cond, const char *to)
{
    z51_emit(r, "b%s $+5", not_cond(cond));
    z51_emit(r, "jmp %s", to);
}

bool z51_m6_relax(Z51 *r)
{
    int32_t *addr = z51_line_addrs(r);
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    Z51PieceLines P = z51_piece_lines(r, &L);
    bool changed = false;
    for (int i = 0; i < L.n; i++) {
        char *t = L.text[i], cond[3];
        int j = i + 1;
        if (!t || own[i] || addr[i] < 0 || strlen(t) != 8 || t[0] != '\t' || t[1] != 'b' ||
            strcmp(t + 4, " $+5")) {
            continue;
        }
        snprintf(cond, sizeof cond, "%.2s", t + 2);
        while (j < L.n && (!L.text[j] || z51_is_comment(L.text[j]))) {
            j++;
        }
        int32_t to;
        if (j >= L.n || strncmp(L.text[j], "\tjmp ", 5) || !not_cond(cond) ||
            !z51_asm_symbol(r->as, L.text[j] + 5, &to)) {
            continue;
        }
        int32_t d = to - (addr[i] + 2);
        if (d < -128 || d > 127 || !z51_may_shorten(&P, &L, i, L.text[j] + 5)) {
            continue;
        }
        char buf[300];
        snprintf(buf, sizeof buf, "\tb%s %s", not_cond(cond), L.text[j] + 5);
        core_free(L.text[i]);
        L.text[i] = core_str_dup(buf);
        z51_drop(&L, j);
        changed = true;
    }
    core_free(addr), core_free(own);
    z51_piece_lines_free(&P);
    z51_join_out(r, &L);
    return changed;
}
