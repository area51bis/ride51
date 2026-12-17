# ride-dos manual

This manual describes ride-dos 0.12.0, the MS-DOS PC emulator. RIDE51 runs
and debugs DOS programs in it; it also runs on its own.

## Starting ride-dos

```
ride-dos [options] [PROGRAM [ARGUMENT...]]
```

ride-dos is a PC of the early nineties (a 386 at 25 MHz with 4 MB, an SVGA
card and a Sound Blaster 16) running a DOS of its own: no MS-DOS is
needed, and none is included. Its drives are folders of your computer.

With a program, ride-dos runs it and closes when it ends:

```
ride-dos GAME.EXE                     from the current folder, mounted as C:
ride-dos --mount C=~/games/mygame GAME.EXE -nosound
ride-dos --mount D=~/src --drive D BUILD.BAT
```

`PROGRAM` is a DOS path (`GAME.EXE`, `C:\BIN\TOOL.COM`); what follows it
is the program's command line. A bare name that is exactly a file's name
in the current drive's folder runs that file, even when its DOS name is
another (`game.exe` beside `GAME.EXE` runs `game.exe`).

Without a program, the DOS's shell starts (`C:\>`), until `EXIT`.

`ride-dos --version` prints its version; `ride-dos --describe` its settings as JSON
(what the IDE reads to offer them).

## Drives

A drive is a folder of your computer. By default the current folder is
C:. `--mount X=DIR` mounts DIR as drive X: (as many as you want),
`--read-only X` keeps the DOS from writing to it, `--drive X` chooses the
current drive.

In the window, **File ▸ Drives...** lists the mounted folders and mounts
and unmounts them at once. **File ▸ Open program...** runs a program of
your computer at once: its folder is mounted at `C:\NAME`, and the shell
goes to `C:\NAME` and runs it without showing the commands (a program
running already, it runs when that one ends; `--open FILE` does the same
from the command line).

Long names show as DOS's 8.3 names (`LONGFI~1.TXT`), always the same for
the same file. The DOS cannot reach outside a mounted folder, even
through links.

## The machine

| Part | Option | Choices |
|------|--------|---------|
| CPU | `--cpu`, `--mhz N` | 386 DX with its 387 (default), 486 DX; 8, 12, 16, 25 (default), 33, 40, 50, 66 or 100 MHz |
| Memory | `--ram KB` | 640, 1024, 2048, 4096, 8192, 16384 (default), 32768 or 65536 KB |
| Video | `--video` | SVGA: an S3 Trio64 with 4 MB and VBE 2.0 (default); VGA, EGA, CGA, MDA, Hercules |
| Monitor | `--monitor` | The CGA's: RGB (default), Composite, Composite (new CGA) |
| Sound | `--sound` | Sound Blaster 16 (default), Pro 2, Pro, 2.0, AdLib, none (the PC speaker alone) |
| Mouse | | A PS/2 mouse with the DOS's mouse driver loaded |

In the window, Options ▸ CPU, Video card and Sound card change them when
the machine restarts (the window offers to restart it at once); they are
not kept for the next run. Options ▸ Monitor changes at once: on a
composite monitor the CGA shows the colors games of the time drew with
its patterns of dots (a program turns the color burst on itself in
640 × 200). The CGA has its snow in 80-column text, as the real one.

**Memory managers.** As most PCs of the time, ride-dos boots with the
equivalent of HIMEM and EMM386 RAM: XMS, EMS 4.0 (frame at E000h), VCPI
and upper memory, and a built-in DPMI host. Protected-mode programs (with
DOS/4GW, PMODE/W, DJGPP's) run under it.

- `--emm386 ram|noems|none`: EMS, no EMS (more upper memory), or no
  EMM386 at all (the DOS in real mode, for programs that take the machine
  over themselves).
- `--no-dpmi`: no built-in DPMI host (extenders then use VCPI or XMS).

Options ▸ Memory manager and DPMI host change them in CONFIG.SYS; they
take effect at the next reset, which the window offers at once.

**CONFIG.SYS and AUTOEXEC.BAT** are `config/ride-dos/CONFIG.SYS` and
`config/ride-dos/AUTOEXEC.BAT` beside the program (C:\CONFIG.SYS and
C:\AUTOEXEC.BAT to the DOS). The DOS boots with the first and runs the
second before your program.

## The window

The picture keeps the 4:3 shape of a monitor. Keys go to the PC by their
position on the keyboard (the DOS's own layout applies: see `KEYB`), Left
Ctrl included. The mouse moves the PC's mouse.

**Right Ctrl** opens the menus (Esc gives the keyboard back to the PC).
**Ctrl+Alt+G** captures the keyboard and the mouse: every key goes to the
PC, even those your desktop keeps, and only the mouse's movement counts;
Ctrl+Alt+G again or Right Ctrl releases them.

| Menu | Items |
|------|-------|
| File | Open program..., Drives..., Exit |
| Machine | Capture keyboard and mouse, Pause, Reset |
| Options | Sound, Full speed; CPU; Video card; Monitor; Sound card; Memory manager; DPMI host; Input... |
| View | Style (retro or modern), Theme, Zoom (Auto: as the desktop says; or 100% to 400%: the window's text and menus that many times as large), Font (the modern style's: System, the emulator's own, or a monospaced font installed in the system) and Font Size (a system font's, 8 to 32); Monitor... (where the GPU draws the window; a dialog that stays open, each change seen at once: the type, Default (the machine's own screen), CRT, LCD (TFT), LCD (STN: its slow pixels' trail), Pixel perfect (each pixel sharp, no shader) or Custom; the color, any type's: color, or a monochrome tube, white, green or amber; with Custom, the persistence (how much of the picture before stays) and the shader: Sharp, Smooth with its sharpness, CRT with its scan lines, beam width, phosphor mask with its strength and size, curvature, glow and brightness, or LCD with its pixel grid and brightness, Default putting them back; `--shader`) |

**Joysticks**: the game port at 201h, with joysticks A and B (two axes
and two buttons each), read through the port with IBM's timing or through
the BIOS (INT 15h, AH=84h). A gamepad's stick moves a joystick through
its whole range; the D-pad and keys move it to its ends. A joystick is
there only while one of its controls is: a gamepad connected, or a key
given to it. By default the first gamepad is joystick A and the second
joystick B.

**Options ▸ Input...** chooses what moves each controller: a tab a
controller, and each direction and button takes up to three of your keys
or a gamepad's controls (its D-pad, sticks, buttons and triggers; up to
four gamepads). Click a box and press the key or the control (Esc: none);
Delete clears it; **Default** puts the controller's own back. A key
given to a controller no longer reaches the PC's keyboard. The choice is
kept in `config/ride-dos/input.json`.

Full speed runs the PC as fast as your computer can instead of at real
time. The window's style, theme and zoom are kept in
`config/ride-dos/settings.json`.

## The shell

The shell (`C:\COMMAND.COM`) is ride-dos's own. Its commands (`HELP` lists
them): CALL, CD (CHDIR), CLS, COPY, DEL (ERASE), DIR, ECHO, EXIT, FOR,
GOTO, HELP, IF, KEYB, LH (LOADHIGH), MD (MKDIR), PATH, PAUSE, PROMPT,
RD (RMDIR), REM, REN (RENAME), SET, SHIFT, TYPE, VER, and `X:` to change
drive. It runs `.COM`, `.EXE` and `.BAT` files.

`KEYB` loads a keyboard layout, as MS-DOS's does: US, UK, SP (Spanish),
LA (Latin American), FR, GR, IT, PO (Portuguese). Put it in
AUTOEXEC.BAT to keep it.

## Debugging with RIDE51

RIDE51 runs and debugs DOS programs in ride-dos: it starts it with a
debugging port, stopped at the program's first instruction, and drives
it from there. See the RIDE51 manual, *Running and debugging*.

## Without a window

`--headless` runs without a window: what the program writes to the
console goes to standard output. It stops after `--max-seconds N`
emulated seconds or `--timeout N` real seconds (60 each by default).
`--input TEXT` types keys as the program runs (`\n` is Enter, `\w` waits
a second). `--screenshot FILE` saves a PNG after `--screenshot-at`
emulated seconds (2 by default) and ends: the window, or headless the
video card's picture.

The exit status is the program's; 124 when a limit is reached; 125 when
ride-dos cannot run (the reason is printed).

## Command line reference

| Option | Meaning |
|--------|---------|
| `--mount X=DIR` | A folder as drive X: (repeatable; default C: = the current folder) |
| `--read-only X` | Drive X: cannot be written |
| `--drive X` | The current drive |
| `--open FILE` | Without PROGRAM: run a program of your computer from the shell |
| `--cpu 386\|486`, `--mhz N`, `--ram KB` | The CPU, its clock, the memory |
| `--video svga\|vga\|ega\|cga\|mda\|hercules` | The video card |
| `--monitor rgb\|composite\|composite-new` | The CGA's monitor |
| `--sound sb16\|sbpro2\|sbpro\|sb2\|adlib\|none` | The sound card |
| `--emm386 ram\|noems\|none`, `--no-dpmi` | The memory managers for this run |
| `--input TEXT` | Keys typed as the program runs |
| `--mute`, `--unlimited` | No sound; full speed |
| `--style retro\|modern` | The window's style |
| `--headless`, `--max-seconds N`, `--timeout N` | Without a window |
| `--screenshot FILE`, `--screenshot-at SECONDS` | Save the picture and end |
| `--debug-port N`, `--debug-token TEXT` | Used by RIDE51 to debug |
| `--version` | The version |
| `--describe` | The settings, as JSON (for the IDE) |

## Limits

- Drives are folders only: no disk images, floppies or CD-ROMs.
- The DOS is ride-dos's own: one country (US, code page 437), no long file
  names.
- No serial mouse, printer or network.
- The MDA and the Hercules show grey, not a monitor's green or amber.
