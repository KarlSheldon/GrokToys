# The JIT: 68020 to 68060 code as code of the PC

*CPU > 68060 at 66 MHz, 110 MIPS (JIT)* and *CPU > As fast as this PC can (JIT)* translate the program of the Amiga into x86-64 code, block by block, the first time it runs. The other three speeds interpret one instruction after another. All five can be changed while the Amiga runs.

## How fast

Measured on a PC with a Xeon processor, a loop of integer instructions in Fast RAM, with Workbench and all chips running:

| Speed | MIPS in the Amiga | The PC needs for a frame of 20 ms |
| --- | --- | --- |
| Normal, without JIT | 5.7 | 8 ms |
| Fast, without JIT | 11.4 | 10 to 16 ms |
| Turbo, without JIT | 22.9 | 19 to 25 ms |
| 68060 at 66 MHz (JIT) | 110 | 4 ms |
| As fast as this PC can (JIT) | 1400 to 1900 | 14 ms |

The first JIT speed is always the same, so programs behave alike on every PC. The second measures each busy frame and leaves the chips, the sound and Windows about a third of the time.

The demo scene of Nyx3D in 320x256 takes 122 seconds at Turbo, 21 at 110 MIPS, and 6 to 14 at the highest speed. The picture is the same to the last bit.

The emulation of one processor is one thread, so a faster core counts and more cores do not. They are free for Windows, the display and the sound.

While a disk is busy, a fast CPU (Turbo or the JIT) runs the Amiga ahead of time, so that it starts and loads sooner. Those frames are not heard, so it stops as soon as something plays.

## When it works

- With every 68020, 68030, 68040, 68060 and 68060-64. The speeds are there for a 68000 too, but it is always interpreted.
- While the MMU is off. When a program turns it on (Enforcer, VMM, or an operating system with virtual memory), the interpreter takes over by itself at the speed of Turbo, and hands back when the MMU is off.
- While a program is not traced by a debugger.
- On an x86-64 PC that lets programs make code. Otherwise everything is interpreted.

## How it works

`src/cpu/m68k_jit.cpp` has all of it; `M68kJit::run()` is the way in, and `Machine::run_jit()` in `src/sys/machine.cpp` the loop around it.

**Blocks.** Up to 48 instructions, to the next branch. Blocks jump to each other directly once they have met. Returns and computed jumps look in a table of 65536 addresses.

**Registers.** D0 to D4, A0 to A2, A6 and A7 are in registers of the PC while translated code runs, the others in memory next to them. The condition codes are saved as the PC makes them, and only where something may look at them.

**Memory.** Two tables have the distance from an Amiga page of 4 KB to the memory of the PC, one for reading and one for writing. `Machine::plain_page()` fills them: Fast RAM, Chip RAM and Kickstart. Everything else has no entry: custom chips, CIAs, expansion cards, the ports of disks and of `PC:`. An instruction that reaches there has not begun yet when the block ends, and the interpreter does it, with all side effects. `Machine::memory_map()` notices when memory moves, and the tables start again.

**Time.** Translated code runs for at most 16 colour clocks, 4.5 microseconds, and the chips follow. So interrupts, the beam and the blitter are where a program expects them. An access to a chip ends such a slice at once, after everything before it has taken its time.

**Changed code.** There is a bit for each 64 bytes with translated code. A write there, by the processor, drops the blocks. What DMA or a loader puts into memory is noticed when the program clears the instruction cache (`CINV`, `CPUSH`, `CACR`), as it has to on a real 68040 or 68060: the blocks are compared with what is in memory now.

**Rare instructions.** Packed decimals, `MOVEP`, `BFFFO`, `CAS2`, transcendental functions and some more are done by the interpreter in the middle of a block. When one of them reaches a chip, what it has written so far is taken back and it is done again outside.

## Tests

`jit_tests` runs the same random programs translated and interpreted, and compares all registers, the flags, the order of accesses to hardware, and memory. Then it runs each of the difficult families, such as divisions, bit fields, `FMOVEM` and the 64-bit instructions, with operands that make sense, and checks that they really were translated. `jit_tests 5000 300` takes another 300 programs.
