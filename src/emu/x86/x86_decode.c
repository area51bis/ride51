/* emu/x86/x86_decode.c - Instruction decoder (see x86_decode.h). */
#include "emu/x86/x86_decode.h"

#include "core/assert.h"
#include "emu/x86/x86_cpu.h"

#include <string.h>

/* What a byte is as a prefix (X86Decoder.prefix). Segment prefixes are
 * PREFIX_SEG + the segment register. */
enum {
    PREFIX_NONE, PREFIX_OPSIZE, PREFIX_ADSIZE, PREFIX_LOCK, PREFIX_REP, PREFIX_REPNE,
    PREFIX_SEG = 8
};

static uint8_t imm_kind(const X86Operand *o)
{
    switch (o->kind) {
    case 'I':
    case 'J':
        return o->size == 'w' ? X86_IMM_W : o->size == 'v' ? X86_IMM_V : X86_IMM_B;
    case 'O':
        return X86_IMM_A;
    default:
        return X86_IMM_NONE;
    }
}

static uint8_t segment_named(const char *name, size_t length)
{
    static const char NAMES[] = "ESCSSSDSFSGS";
    size_t i;
    CORE_ASSERT(length == 2);
    for (i = 0; i < X86_SEG_COUNT; i++) {
        if (memcmp(NAMES + i * 2, name, length) == 0) {
            return (uint8_t)i;
        }
    }
    CORE_ASSERT(!"unknown segment");
    return 0;
}

/* Fills the prefix kind of `byte` from a "!kind" entry. */
static void prefix_from(X86Decoder *d, unsigned byte, const char *mnemonic, size_t length,
                        const X86Operand *operands)
{
    static const struct { const char *name; uint8_t kind; } KINDS[] = {
        { "!opsize", PREFIX_OPSIZE }, { "!adsize", PREFIX_ADSIZE }, { "!lock", PREFIX_LOCK },
        { "!rep", PREFIX_REP },       { "!repne", PREFIX_REPNE },
    };
    size_t i;
    if (length == 4 && memcmp(mnemonic, "!seg", 4) == 0) {
        d->prefix[byte] = (uint8_t)(PREFIX_SEG +
                                    segment_named(operands[0].fixed, operands[0].fixed_length));
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(KINDS); i++) {
        if (strlen(KINDS[i].name) == length && memcmp(KINDS[i].name, mnemonic, length) == 0) {
            d->prefix[byte] = KINDS[i].kind;
        }
    }
}

/* What the operands of an entry ask of the decoder. */
static X86OpInfo info_of(const X86Operand *operands, size_t count)
{
    X86OpInfo info;
    size_t i;
    memset(&info, 0, sizeof(info));
    for (i = 0; i < count; i++) {
        const X86Operand *o = &operands[i];
        switch (o->kind) {
        case 'M':
            info.flags |= X86_INFO_MEM_ONLY;
            /* fall through */
        case 'E': case 'G': case 'S': case 'C': case 'D': case 'T':
            info.flags |= X86_INFO_MODRM;
            break;
        case 'R':
            info.flags |= X86_INFO_MODRM | X86_INFO_REG_ONLY;
            break;
        case 'A':   /* far pointer: offset of the operand size, then a selector */
            info.imm1 = X86_IMM_V;
            info.imm2 = X86_IMM_W;
            break;
        default:
            if (imm_kind(o) != X86_IMM_NONE) {
                if (info.imm1 == X86_IMM_NONE) {
                    info.imm1 = imm_kind(o);
                    if ((o->kind == 'I' && o->size == 'x') || (o->kind == 'J' && o->size == 'b')) {
                        info.flags |= X86_INFO_SEXT;
                    }
                } else {
                    info.imm2 = imm_kind(o);
                }
            }
            break;
        }
    }
    return info;
}

void x86_decoder_init(X86Decoder *d, X86Model model)
{
    unsigned i, r;
    memset(d, 0, sizeof(*d));
    d->model = (uint8_t)model;
    for (i = 0; i < 512; i++) {
        const X86OpDef *def = &x86_opmap[i];
        const char *mnemonic;
        size_t length, count;
        X86Operand operands[X86_MAX_OPERANDS];
        if (def->text == NULL) {
            continue;
        }
        count = x86_opmap_parse(def->text, &mnemonic, &length, operands);
        if (mnemonic[0] == '!') {
            if (i < 256) {
                prefix_from(d, i, mnemonic, length, operands);
            }
            continue;
        }
        d->op[i] = info_of(operands, count);
        if (mnemonic[0] == '#') {
            d->op[i].flags |= X86_INFO_GROUP | X86_INFO_MODRM;
            d->op[i].group = (uint8_t)(mnemonic[1] - '0');
        }
    }
    for (i = 1; i < X86_OPMAP_GROUPS; i++) {
        for (r = 0; r < 8; r++) {
            const X86OpDef *def = &x86_opmap_group[i][r];
            const char *mnemonic;
            size_t length, count;
            X86Operand operands[X86_MAX_OPERANDS];
            if (def->text == NULL) {
                continue;
            }
            count = x86_opmap_parse(def->text, &mnemonic, &length, operands);
            if (count > 0) {
                d->group[i][r] = info_of(operands, count);
                d->group[i][r].flags |= X86_INFO_OPERANDS | X86_INFO_MODRM;
            }
        }
    }
}

/* Size in bytes of an immediate kind. */
static unsigned imm_size(uint8_t kind, bool op32, bool addr32)
{
    switch (kind) {
    case X86_IMM_B: return 1;
    case X86_IMM_W: return 2;
    case X86_IMM_V: return op32 ? 4 : 2;
    case X86_IMM_A: return addr32 ? 4 : 2;
    default:        return 0;
    }
}

static uint32_t read_le(const uint8_t *p, unsigned size)
{
    switch (size) {
    case 0:  return 0;
    case 1:  return p[0];
    case 2:  return (uint32_t)p[0] | (uint32_t)p[1] << 8;
    default: return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
                    (uint32_t)p[3] << 24;
    }
}

/* Base and index of the 16-bit forms, by r/m. */
static const uint8_t RM16_BASE[8] = { X86_EBX, X86_EBX, X86_EBP, X86_EBP,
                                      X86_ESI, X86_EDI, X86_EBP, X86_EBX };
static const uint8_t RM16_INDEX[8] = { X86_ESI, X86_EDI, X86_ESI, X86_EDI,
                                       X86_NO_REG, X86_NO_REG, X86_NO_REG, X86_NO_REG };

/* Decodes the memory operand after the ModR/M byte at code[*pos - 1].
 * Returns false if the bytes run out. */
static bool decode_address(const uint8_t *code, size_t avail, size_t *pos, X86Insn *in)
{
    unsigned disp_size;
    bool stack;
    in->index = X86_NO_REG;
    in->scale = 0;
    if (!in->addr32) {
        if (in->mod == 0 && in->rm == 6) {
            in->base = X86_NO_REG;
            disp_size = 2;
        } else {
            in->base = RM16_BASE[in->rm];
            in->index = RM16_INDEX[in->rm];
            disp_size = in->mod == 1 ? 1 : in->mod == 2 ? 2 : 0;
        }
        stack = in->base == X86_EBP;
    } else {
        unsigned base = in->rm;
        if (in->rm == 4) {
            unsigned sib, index;
            if (*pos >= avail) {
                return false;
            }
            sib = code[(*pos)++];
            index = (sib >> 3) & 7;
            base = sib & 7;
            in->scale = (uint8_t)(sib >> 6);
            in->index = index == 4 ? X86_NO_REG : (uint8_t)index;
        }
        if (in->mod == 0 && base == 5) {
            in->base = X86_NO_REG;
            disp_size = 4;
        } else {
            in->base = (uint8_t)base;
            disp_size = in->mod == 1 ? 1 : in->mod == 2 ? 4 : 0;
        }
        stack = in->base == X86_ESP || in->base == X86_EBP;
    }
    if (*pos + disp_size > avail) {
        return false;
    }
    in->disp = read_le(code + *pos, disp_size);
    if (disp_size == 1) {
        in->disp = (uint32_t)(int32_t)(int8_t)in->disp;
    }
    *pos += disp_size;
    in->seg = in->seg_override != X86_NO_SEG ? in->seg_override
                                             : (uint8_t)(stack ? X86_SS : X86_DS);
    return true;
}

/* The bytes ran out: the instruction is too long if 15 were there. */
static X86DecodeResult ran_out(size_t avail)
{
    return avail == X86_MAX_INSN_LENGTH ? X86_DECODE_TOO_LONG : X86_DECODE_SHORT;
}

/* The entry of instructions that do not exist (an M operand in a register). */
static const X86OpDef INVALID_DEF = { NULL, { { 0, 0 } }, 0 };

X86DecodeResult x86_decode(const X86Decoder *d, const uint8_t *code, size_t avail,
                           bool code32, X86Insn *in)
{
    size_t pos = 0;
    X86OpInfo info;
    unsigned size;
    if (avail > X86_MAX_INSN_LENGTH) {
        avail = X86_MAX_INSN_LENGTH;
    }
    in->prefixes = 0;
    in->seg_override = X86_NO_SEG;
    in->op32 = code32;
    in->addr32 = code32;
    in->has_modrm = false;
    in->mod = 3;
    in->reg = in->rm = 0;
    in->base = in->index = X86_NO_REG;
    in->scale = 0;
    in->disp = in->imm = in->imm2 = 0;
    for (;;) {
        unsigned kind;
        if (pos >= avail) {
            return ran_out(avail);
        }
        kind = d->prefix[code[pos]];
        if (kind == PREFIX_NONE) {
            break;
        }
        pos++;
        switch (kind) {
        case PREFIX_OPSIZE: in->op32 = !code32; break;
        case PREFIX_ADSIZE: in->addr32 = !code32; break;
        case PREFIX_LOCK:   in->prefixes |= X86_PREFIX_LOCK; break;
        case PREFIX_REP:    in->prefixes = (uint8_t)((in->prefixes & ~X86_PREFIX_REPNE) |
                                                     X86_PREFIX_REP); break;
        case PREFIX_REPNE:  in->prefixes = (uint8_t)((in->prefixes & ~X86_PREFIX_REP) |
                                                     X86_PREFIX_REPNE); break;
        default:            in->seg_override = (uint8_t)(kind - PREFIX_SEG); break;
        }
    }
    in->op = code[pos++];
    if (in->op == 0x0F) {
        if (pos >= avail) {
            return ran_out(avail);
        }
        in->op = (uint16_t)(0x100 | code[pos++]);
    }
    in->def = x86_opmap[in->op].model <= d->model ? &x86_opmap[in->op] : &INVALID_DEF;
    info = d->op[in->op];
    in->seg = in->seg_override != X86_NO_SEG ? in->seg_override : (uint8_t)X86_DS;
    if (info.flags & X86_INFO_MODRM) {
        unsigned modrm;
        if (pos >= avail) {
            return ran_out(avail);
        }
        modrm = code[pos++];
        in->has_modrm = true;
        in->mod = (uint8_t)(modrm >> 6);
        in->reg = (uint8_t)((modrm >> 3) & 7);
        in->rm = (uint8_t)(modrm & 7);
        if (info.flags & X86_INFO_GROUP) {
            const X86OpInfo *entry = &d->group[info.group][in->reg];
            in->def = &x86_opmap_group[info.group][in->reg];
            if (entry->flags & X86_INFO_OPERANDS) {
                info = *entry;
            }
        }
        if (in->def->model > d->model) {
            in->def = &INVALID_DEF;   /* a later model's group entry */
        } else if (info.flags & X86_INFO_REG_ONLY) {
            in->mod = 3;
        } else if (in->mod == 3 && (info.flags & X86_INFO_MEM_ONLY)) {
            in->def = &INVALID_DEF;
        } else if (in->mod != 3 && !decode_address(code, avail, &pos, in)) {
            return ran_out(avail);
        }
    }
    if (in->def->text == NULL) {
        in->length = (uint8_t)pos;
        return X86_DECODE_OK;
    }
    size = imm_size(info.imm1, in->op32, in->addr32);
    if (pos + size > avail) {
        return ran_out(avail);
    }
    in->imm = read_le(code + pos, size);
    if (info.flags & X86_INFO_SEXT) {
        in->imm = (uint32_t)(int32_t)(int8_t)in->imm;
    }
    pos += size;
    size = imm_size(info.imm2, in->op32, in->addr32);
    if (pos + size > avail) {
        return ran_out(avail);
    }
    in->imm2 = read_le(code + pos, size);
    pos += size;
    in->length = (uint8_t)pos;
    return X86_DECODE_OK;
}
