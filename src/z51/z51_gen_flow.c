/*
 * z51/z51_gen_flow.c - Code generation, any CPU's: the flow of control (if, while, loop, do,
 * break, continue, a loop's body and its context) made by the CPU's own conditions, jumps and
 * blocks (Z51Flow).
 */
#include "z51/z51_internal.h"

#include <string.h>

Z51LoopContext *z51_find_loop(Z51 *r, const char *name)
{
    for (int i = r->nloops - 1; i >= 0; i--) {
        if (!name || (r->loops[i].name && !strcmp(r->loops[i].name, name))) {
            return &r->loops[i];
        }
    }
    return NULL;
}

void z51_loop_body(Z51 *r, const Z51Flow *f, const Z51Stmt *s, const char *brk, const char *cont,
                   int times)
{
    bool pushed = r->nloops < Z51_MAX_LOOPS;
    if (pushed) {
        r->loops[r->nloops++] = (Z51LoopContext){ s->label, brk, cont };
    }
    for (int i = 0; i < times; i++) {
        f->block(r, s->body);
    }
    if (pushed) {
        r->nloops--;
    }
}

/* if c { } else { }; if c { break } (or continue): one conditional jump */
static void flow_if(Z51 *r, const Z51Flow *f, Z51Stmt *s)
{
    const Z51Stmt *only = s->body->first;
    if (!s->els && only && !only->next &&
        (only->kind == Z51_ST_BREAK || only->kind == Z51_ST_CONTINUE)) {
        Z51LoopContext *l = z51_find_loop(r, only->label);
        if (l) {
            f->cond(r, s->cond, only->kind == Z51_ST_BREAK ? l->brk : l->cont, true);
            return;
        }
    }
    const char *no = z51_new_label(r);
    f->cond(r, s->cond, no, false);
    f->block(r, s->body);
    if (!s->els) {
        z51_label(r, no);
        return;
    }
    const char *end = z51_new_label(r);
    if (!z51_ends_flow(s->body)) {
        f->jump(r, end);
    }
    z51_label(r, no);
    (s->els->kind == Z51_ST_BLOCK ? f->block : f->stmt)(r, s->els);
    z51_label(r, end);
}

/* while, loop, do: the test at the end (a while's entered by a jump to it), one jump a turn */
static void flow_loop(Z51 *r, const Z51Flow *f, Z51Stmt *s)
{
    const char *top = z51_new_label(r), *cont = s->kind != Z51_ST_LOOP ? z51_new_label(r) : top,
               *end = z51_new_label(r);
    if (s->kind == Z51_ST_WHILE) {
        f->jump(r, cont);
    }
    z51_label(r, top);
    z51_loop_body(r, f, s, end, cont, 1);
    if (s->kind != Z51_ST_LOOP) {
        z51_label(r, cont);
        z51_at_line(r, s->cond->line);
        if (f->test_start) {
            f->test_start(r);
        }
        f->cond(r, s->cond, top, true);
    } else {
        f->jump(r, top);
    }
    z51_label(r, end);
}

/* break, continue: a jump to the loop's end or its next turn */
static void flow_leave(Z51 *r, const Z51Flow *f, Z51Stmt *s)
{
    Z51LoopContext *l = z51_find_loop(r, s->label);
    if (l) {
        f->jump(r, s->kind == Z51_ST_BREAK ? l->brk : l->cont);
    }
}

bool z51_flow(Z51 *r, const Z51Flow *f, Z51Stmt *s)
{
    switch (s->kind) {
    case Z51_ST_IF: flow_if(r, f, s); return true;
    case Z51_ST_WHILE:
    case Z51_ST_LOOP:
    case Z51_ST_DO: flow_loop(r, f, s); return true;
    case Z51_ST_BREAK:
    case Z51_ST_CONTINUE: flow_leave(r, f, s); return true;
    case Z51_ST_FALL: return true; /* the next case's code follows */
    default: return false;
    }
}
