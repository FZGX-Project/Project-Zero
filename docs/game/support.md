# Support library: maths, memory, GX helpers, C library

The helpers of main.dol that most of the game calls: the engine maths (angles, vectors, "matrix A", quaternions),
memory copies through the locked cache, the GX state cache, the page table, small engine helpers and the parts of the
console's C library whose results the game depends on. How the floats match the console:
[ARCHITECTURE](../ARCHITECTURE.md) "Floating point" and [FLOATS](../FLOATS.md); the GX API underneath:
[RENDERER](../RENDERER.md).

## What it does

- **Engine maths** (dol/mathutil.c): square roots that test the class of their argument, sine, cosine, tangent and
  arctangent of 16-bit angles (0x10000 is a full turn) from tables, vector helpers, quaternions and Euler angles, and
  the "matrix A" routines: build, multiply, rotate, and transform points and vectors with the current matrix (matrix
  A), a second matrix (matrix B) and a matrix stack. On the console most of it is hand-written paired-single assembly
  working on a block at the start of the locked cache (`MathutilScratch`).
- **Tables** (dol/mathutil_tables.inc): the sine, tangent and other tables of mathutil.c, written out as C
  initializers; their values are kept exactly as the game has them, since some entries differ in the last place from
  correctly rounded results.
- **More maths** (dol/mathutil_ext.c): view matrices from an eye point ("look at"), the Euler angles of matrix A, the
  projection of points to the screen, interpolation between two rotation matrices, and two string comparisons.
- **Locked-cache memory** (dol/lcmem.c): copy and fill through the free part of the locked cache, whole kilobytes and
  32-byte blocks by locked-cache DMA, the rest by the CPU. `mem_copy_fast` and `mem_set_fast` (dol/util.c) use them
  for 32-byte aligned memory; many files also call them directly.
- **GX state cache** (dol/gxutil.c): wrappers around GX calls that skip redundant state changes (fog, projection,
  channel colours, vertex formats and descriptors, display lists). Much of the drawing code of main.dol and main.rel
  sets its GX state through them.
- **Page table** (dol/mmu.c): maps console addresses page by page and protects ranges of memory.
- **Engine helpers** (dol/util.c): checks for non-finite vectors and matrices, the aligned fast copy and fill, a
  camera matrix from a position and a direction, and rotation interpolation between two matrices.
- **C library** (dol/msl_math.c, dol/msl_stdlib.c): the console C library's (Metrowerks MSL) acos, sin, cos, pow, log,
  log10 and their float wrappers, and its `rand` and `qsort`. Game code calls these (`msl_*`) instead of the host's
  functions, so that results, random numbers and the order of equal elements are the console's on every PC (the ctest
  game_libc_guard checks src/game for uses of the host's rand, srand and qsort).

## Main structures

- `MathutilScratch` (mathutil.h): matrix A, matrix B and the matrix stack pointers; `mathutil_scratch()` returns it.
  `MathutilSinCos`: the sine and cosine of one angle.
- `GxCache*` (gxutil.h): the records of the GX state cache.
- `MmuPte` (mmu.h): a page table entry.

## How the game uses it

Drawing code builds matrix A step by step and loads it into GX before a draw. For example, rob.c places the wheels of
a pilot model with `mathutil_mtxA_from_mtxB_translate`, `mathutil_mtxA_mult_right`, `mathutil_mtxA_translate` and
`mathutil_mtxA_rotate_x`, then `gxutil_load_mtxa`; its update saves and restores matrix A around its own use
(`mathutil_mtxA_push`, `mathutil_mtxA_pop`). `mathutil_init` and `mmu_init` run in main.dol's start-up (`boot_init`,
[program start](program.md)).

## Files

- `dol/mathutil.c`, `mathutil.h`, `mathutil_tables.inc`: the engine maths and its tables.
- `dol/mathutil_ext.c`, `mathutil_ext.h`: the C helpers after it.
- `dol/lcmem.c`, `lcmem.h`: copy and fill through the locked cache.
- `dol/gxutil.c`, `gxutil.h`: the GX state cache.
- `dol/mmu.c`, `mmu.h`: the page table.
- `dol/util.c`, `util.h`: the engine helpers.
- `dol/msl_math.c`, `msl_math.h`, `dol/msl_stdlib.c`, `msl_stdlib.h`: the C library functions.

## The port's differences

- Paired-single code is written as scalar C in the original order of the operations. Each fused multiply-add of the
  original is a `ppc_fmadds` (and its relatives) of game.h, rounded once as on the console; everything else is plain
  arithmetic. The reciprocal square root is the console's: the hardware estimate and two Newton steps
  ([FLOATS](../FLOATS.md)).
- The locked cache is a buffer of the port, so `MathutilScratch` lives there ([ARCHITECTURE](../ARCHITECTURE.md)
  "Memory and pointers"); the GQR set-up of `mathutil_init` is not needed.
- Where the console writes GX registers or FIFO commands itself (the fog register, matrix loads, channel colours),
  gxutil.c calls GX.
- The page table is kept as plain data so that its bookkeeping behaves as on the console, but nothing translates
  addresses with it; code that used a mapped address uses the real pointer of the mapped block.
