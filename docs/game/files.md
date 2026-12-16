# Files and loading

How the game reads its files: the disc file layer, the ARAM file cache with its request queue, the archives, the ".lz"
decoder, the model and texture loaders, and the port's converters that turn big-endian files into native structures.
Where the files come from natively: [ARCHITECTURE](../ARCHITECTURE.md) "Data"; drawing the loaded models: [pilots,
models and motion](pilots.md); the frame in which the loader runs: [program start](program.md).

## What it does

- **Disc file layer** (dol/avfile.c): files opened by path or entry number, reads through a replaceable read function
  (plain DVD reads by default), asynchronous reads, and a current directory kept as a path string.
- **ARAM file cache** (main/load.c): code queues requests (`load_request_file`: a file or an archive, temporary or
  permanent) and `load_update` works on the request at the head of the queue. The main loop calls it once per frame;
  the waits for the loads, for example game.c's `game_wait_loading`, call it again and again while they wait.
  A file goes through a buffer in main memory in chunks of half the buffer: while one chunk is sent to ARAM, the next
  is read from the disc into the other half. `load_open` and `load_read` then serve a file from ARAM when it is cached
  there (as a file of its own or inside a cached archive) and from the disc otherwise. To make room, the cache frees
  temporary entries; permanent ones stay until they are made temporary or freed.
- **Archives** (dol/arc.c, main/archive.c): arc.c is the SDK's ARC library, read access to "U8" archives (a header, a
  table of 12-byte entries with the names, then the file data) that stay big-endian in memory. archive.c keeps up to
  64 archives (`ARCHIVE_SLOT_NUM`) in main memory, ".arc" or ".arc.lz", one of them current; while archive mode is on
  (`archive_set_enabled`), files, textures and models are taken from the current archive instead of the disc.
- **".lz" files** (main/som.c): an LZSS decoder (4 KB ring buffer, a header with the compressed and the decompressed
  size). It decodes from memory, from a file read in chunks, or from a file streamed through two buffers with
  asynchronous reads; archive.c uses the streamed decoder for ".arc.lz" archives.
- **Models and textures** (dol/avload.c, main/mdlload.c): avload.c loads GMA model files and TPL texture files and
  sets up the texture objects of the models, with replaceable memory and file functions. `objput_set_file_funcs`
  (main/font.c) makes them read through load.c. mdlload.c loads plain GMA and TPL files through avload.c and decodes
  ".lz" ones into one heap block that holds the loader's header and the file, so that freeing the model or texture
  frees everything.

## Main structures

- `AvFile` (avfile.h): an open disc file. `LoadFile` (load.h): a file opened through the cache.
- The cache's entries (`LOAD_ENTRY_NUM`, 1024; flags `LOAD_ENTRY_*` such as `LOAD_ENTRY_PERMANENT`) and its request
  queue (`LOAD_QUEUE_NUM`, 512; kinds `LOAD_REQ_*`), in a region of ARAM (`LOAD_ARAM_START` .. `LOAD_ARAM_END`).
- `ArcFileHeader`, `ArcFstEntry`, `ARCHandle`, `ARCFileInfo` (arc.h): an archive's records and an open archive.
- `ArchiveSlot` (archive.h): one loaded archive.
- `Gma`, `GmaModel`, `GmaMesh`, `GmaTexture`, `Tpl` (avload.h): a loaded model file, its models, meshes and textures,
  and a loaded texture file.

## Entry points and per-frame flow

1. At start-up `load_init` empties the cache and sets its ARAM region and buffer; `objput_init` installs the file
   functions of the model loaders ([program start](program.md)).
2. Code queues what a scene needs (`load_request_file`, and `load_request_call` for a function to run once the
   requests before it are done) and checks `load_is_loading` (true while requests are queued) before it goes on, for
   example in game.c and the sel module.
3. Each frame `load_update` moves the transfer on. Code opens files with `load_open` (or `archive_*` in archive mode)
   and reads them with `load_read` / `load_read_async`.
4. Models and textures come in through `mdlload_*`, `archive_load_model` / `archive_load_tpl` or the `avload_*`
   functions; `avdisp_init_gma` then sets up the models of a GMA file ([pilots](pilots.md)).
5. Cache entries are freed again: `load_free_temporary`, for example, frees all that are not permanent (game.c's
   `game_init` and the title module's operation.c call it).

## The port's converters

Files that the console used in place, as memory images with 32-bit pointers or offsets, are converted natively into
the game's structures in host byte order with real pointers:

- `coli_file.c`: a course collision file into a `ColiCourse` and everything it points to, in one new block
  (`coli_file_to_native`, called by stcoli.c; [collision](collision.md)).
- `mta_file.c`: ".mta" motion files into a `MotNameList` (`mta_file_measure`, `mta_file_build`, used by `mot_mta_load`
  in motasglist.c).
- `fmi_file.c`: the machine information files (".fmi") into `MachineFmi` (`fmi_file_read`, called for example by
  car.c; [machines](machines.md)).
- `fzc_file.c`: the machine state files of the arcade controls explanation (read by the title module's operation.c)
  into native `Car` records, field by field; their pointers are not taken from the file.

## Files

- `dol/avfile.c`, `avfile.h`: the disc file layer.
- `dol/arc.c`, `arc.h`: the ARC archive library.
- `dol/avload.c`, `avload.h`: the GMA and TPL loaders and the texture objects of the models.
- `main/load.c`, `load.h`: the ARAM file cache and its request queue.
- `main/archive.c`, `archive.h`: the archive slots and archive mode; the same file also holds the machine set-up
  screen's code (sel_static.c of the original), the race set-up record `g_race_setup` and scripted computer driver
  modes, which are documented in [menus](menus.md) and [computer drivers](drivers.md).
- `main/som.c`, `som.h`: the ".lz" decoder.
- `main/mdlload.c`, `mdlload.h`: model and texture loading, plain and ".lz".
- `main/coli_file.c`, `main/mta_file.c`, `main/fmi_file.c`, `main/fzc_file.c` (and their headers): the converters.

## The port's differences

- Disc paths open the files the extractor wrote from the user's disc ([ARCHITECTURE](../ARCHITECTURE.md) "Data"). ARAM
  is a host buffer and ARQ transfers are copies whose completion callbacks run at safe points
  ([ARCHITECTURE](../ARCHITECTURE.md) "Audio"); load.c's waits for them are such safe points.
- GMA files: the loaders hand the file image to the set-up as read; natively the set-up builds native model headers
  next to it instead of relocating the image in place, which costs some more memory than on the console (avload.h).
  TPL files stay as read; their descriptors are read big-endian.
- mdlload.c leaves room for the native headers, which can be larger than the console's, in front of the ".lz" data.
- The converters above replace the console's in-place use of the files.
