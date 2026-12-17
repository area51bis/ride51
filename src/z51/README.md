# z51 — Z51, the Z80 language

The language's library (14-z51-language.md): its compiler, its assembler,
later the editor's language service. C99 (D-017). Prefix (D-030): `z51_` /
`Z51` / `Z51_`. Depends on `core`, `z80isa`, `m6502isa`, `w65816isa`, `spc700isa` and
`sm83isa` (the instruction sets) and `fileformat` (the Spectrum's files). Split by responsibility (14 §A,
06 §5).

The compiler (`z51.h`, the API; `z51_internal.h`, what its files share):

| File | Contents |
|------|----------|
| `z51.h` / `z51.c` | The API: create, compile, results |
| `z51_util.c` | Allocation (an arena), text, messages, the named diagnostics and `#allow` (D-11), registers in signatures |
| `z51_source.c` | Source files read through the caller's reader, units, where import finds a file |
| `z51_preprocess.c` | #define, #if, #include, import |
| `z51_command.c` | Files through external commands (D-102): the commands' words, their outputs as files |
| `z51_runner.c` | The runner of those commands for z51c and the IDE: tools/ and the PATH, the cache |
| `z51_type.c` | The types' table |
| `z51_lex.c` | The lexer |
| `z51_parse_expr.c`, `_stmt.c`, `_decl.c` | The parser: types and expressions, statements, declarations and units |
| `z51_check_type.c`, `_expr.c`, `_asm.c`, `_stmt.c`, `_fn.c` | Checking: names, expressions and constants, asm blocks, statements, functions (call graph, frames, overlays) |
| `z51_check_uninit.c` | A local read before it is written (D-10): every path through a function followed |
| `z51_gen.c`, `_expr.c`, `_stmt.c`, `_data.c` | Code generation: places, expressions, statements and functions, data and the runtime's routines |
| `z51_m6502_expr.c`, `_stmt.c`, `_program.c` | The 6502's code (D-129; the 65816's too, D-141): operands and places, values, conditions, calls and built-ins; assignments, statements, functions; its runtime (the 65816's multiplications and divisions by the 5A22's, the interrupt's code with the 6502's copies), its zero page, its branches made short |
| `z51_z80_cpu.c`, `z51_sm83_cpu.c` | The Z80 family's CPUs' own forms (D-154): what the shared generator asks each for (the sign without S and P/V, what an interrupt keeps, its return) |
| `z51_sm83_lower.c` | The SM83's lines from the Z80 family's (D-154), last: LD rr,(nn) and its store, EX DE,HL, SBC/ADC HL, NEG, DJNZ, LDIR/LDDR by its instructions, each by the registers free at its line |
| `z51_w65816_words.c` | The 65816's words (D-141): the 6502's byte pairs as instructions of 16 bits between REP and SEP, where what differs after is not read and the group gains (its lines' cycles and bytes as assembled) |
| `z51_pass.c` | The passes' lines, the peephole (with jumps to jumps threaded), relaxing jumps, assembling and the line table |
| `z51_pass_regs.c`, `_flags.c`, `_known.c`, `_ix.c`, `_unread.c`, `_hl.c` | One pass each: byte locals in registers, A and the flags still needed, values already in a register, a record's pointer in IX, locals never read, HL plus a little |
| `z51_imm_cost.c` | What `imm` costs (D-071): the program compiled again without it in Z51 functions, each function's calls and loops compared as assembled: a warning when it is slower, information otherwise |
| `z51_pass_imm.c` | `imm` parameters (D-071): their checks, their places made just before assembling (each use a label and its value's address, each call's store one store per place), each place checked once assembled (z80isa) |
| `z51_debug.c` | Debug information: types, globals, functions, each line's cost (z80isa, m6502isa, w65816isa) |
| `z51_names.c` | The program's names, for an editor (z51_analyze_file) |
| `z51_output.c` | .sna, .bin, .tap, the cartridges, .nes, .prg |
| `z51_map.c` | The map and the memory summary |
| `z51_json.c` | The debug information and the names as JSON (z51c --debug, --symbols) |
| `z51_options.c` | The compiler's options as a command line writes them (-O, -D, -I, --org, --machine): z51's and the IDE's analysis's |
| `z51_optimize.c` | B-10's modes: copies, a when's table, repeat unrolled, functions called once inlined, by the instructions' costs; functions whose body makes no code (no_code, every mode: their calls none, their code only for their address) |
| `lib/` | The library (`zx/` the Spectrum's, `cpc/` the CPC's, `msx/` the MSX's, `common/` any machine's) |

The assembler:

| File | Contents |
|------|----------|
| `z51_asm.h` | The assembler's API |
| `z51_asm_internal.h` | What its files share |
| `z51_asm.c` | Passes, lines, labels and symbols, messages, files through the caller's reader, the API |
| `z51_asm_expr.c` | Numbers, characters, expressions, operand lists |
| `z51_asm_insn.c` | The Z80's instructions: the text read into z80isa's form, encoded by z80isa |
| `z51_asm_m6502.c` | The 6502's (`CPU 6502`, D-129): ca65's syntax read into m6502isa's form, encoded by m6502isa |
| `z51_asm_sm83.c` | The SM83's (`CPU SM83`, D-154): RGBDS's brackets or the Z80's parentheses read into sm83isa's form, encoded by sm83isa |
| `z51_asm_w65816.c` | The 65816's (`CPU 65816`, D-141): ca65's syntax read into w65816isa's form, the immediates' widths by `A8`...`I16` and REP/SEP, encoded by w65816isa |
| `z51_asm_directive.c` | Directives (a table), IF / IFDEF / IFNDEF / ELSE / ENDIF |
| `z51_asm_zx.c` | Where bytes go (64K, the 128K's banks), the Spectrum's memory after BASIC, .sna files |

Design notes:
- The assembler knows syntax, not encodings: z80isa encodes (the decoder
  inverted), so what the assembler writes and what the debugger shows can
  never disagree.
- It reads files only through a reader the caller gives and writes none:
  SAVESNA / SAVEBIN are outputs whose bytes the caller asks for. The library
  touches no file system (the CLI and the IDE bring theirs).
- test_z51 checks it against SjASMPlus 1.24.0: every instruction as one
  program (the same bytes), and three programs' .sna files (48K, back to
  BASIC, 128K banks: the same bytes); the .sna files also run on the
  emulated 48K with its ROM.

Limitations:
- SjASMPlus's syntax only as far as the compiler needs it: no macros, no
  MODULE/STRUCT, no Lua, DEVICE only ZXSPECTRUM48/128 (with SLOT 3 only).
- The benchmark's programs give the reference .sna files byte for byte
  in the balanced mode (test_z51 z51_bench), so a change in the code the
  compiler writes is always seen.
- Arrays (a pointer, a count and a capacity) are grown by `z51_grow` over
  `core_realloc`, not `CoreArray`; fixed limits: 8 parameters, 32 nested
  loops, 16 nested #include.
- The command line is `apps/z51c` (step 5.1); each line's T-states come
  from `z51_line_costs`.
- Programs for the 128K are compiled and their images checked, not run:
  zxcore has no 128K yet.
- Error messages in English.
- B-10's speed and size modes weigh instructions without contention and
  without the registers a choice frees or takes (copies of up to 8 bytes
  keep BC whatever the mode, as measured); inlining only takes leaves
  called from one place.
- A function makes no code (its calls are none) when its body, as
  written, has no statements, or only blocks of none, ifs whose
  condition is a number, true / false, a `const` given one, or `!` of
  them, with the branch taken making none, whiles never entered, and a
  return without a value; code the passes remove later (x = x) does not
  count.
