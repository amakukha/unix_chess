<img src="icon/unix-chess-240.png" width="120" alt="A chess knight on the screen of an old computer">

# Unix chess

This repository contains Ken Thompson's chess program from Version 7 Unix (1979)
and its faithful port to modern C. The original was written for the PDP-11 in a
mix of early C and assembly language, so today it only runs in an emulator. The
port runs on any Unix-like system and plays exactly the same moves.

## Structure

```
unix_chess/
├── ABOUT.md         article: the algorithms, the opening book, the history
├── build.sh         compiles the port
├── icon/            icon of the engine for graphical chess programs
├── src/
│   ├── chess.c      the port: the whole program in a single C99 file
│   └── uci.c        lets graphical chess programs use the port as an engine
├── test/            recorded games, to check that the port plays like the original
└── orig/
    ├── chess/       original sources from Version 7 Unix
    ├── chess_book/  text files from which the opening book was made
    └── book         compiled opening book, used by the original and by the port
```

To learn how the program works and where it came from, read
[About Ken Thompson's Unix chess](ABOUT.md).

## Playing

    ./build.sh
    ./chess

Type `alg` to use algebraic notation (`e2e4`), otherwise moves are written in the
descriptive notation (`p/k2-k4` or `p/k4`). Type `first` to let the program play
White. An empty line prints the board, where White pieces are in lowercase. Other
commands are `score`, `hint`, `remove`, `repeat`, `clock`, `save`, `restore`,
`setup`, `manual`, `test`, `resign` and `exit`.

Two quirks come from the original. Capturing en passant is entered as a move onto
the captured pawn, e.g., `e5d5`. Pawns can be promoted only to queens.

The path to the opening book is set during compilation. The environment variable
`CHESS_BOOK` overrides it (an empty value turns the book off).

The build script also creates `chess-pio`, a version with the second user interface
found among the original sources (`pio.c`). It spells everything out in words. The
original makefile doesn't use it.

## Playing with a graphical board

The build script also creates `chess-uci`, which speaks UCI, the common language of chess
engines. Add this file as an engine to any graphical chess program that supports UCI, e.g.,
[En Croissant](https://encroissant.org) or [Banksia GUI](https://banksiagui.com).

It chooses the same moves as `chess`. The limits of time and depth set in the graphical
program are ignored, because the original has nothing like that, but it answers almost
instantly anyway.

## How faithful is it?

Everything that influences the choice of a move is kept: the order in which moves
are generated, the unstable sorting algorithm, the evaluation, and the bugs. For
example, one of the eight knight directions is missing in `ctrl.s`, so it is
missing in the port too. Another example: if the program announces "Forced mate"
and you escape by taking moves back, it may start playing for the wrong side. Such
places are commented in the code. Intentional differences are marked with `PORT:`;
they concern overflowing buffers, truncated files, and pawns standing on their last
rank after `setup`.

The original keeps almost everything in 16-bit words. The port uses the smallest
suitable types for the board, several other tables, and the stack of made moves, to
make it easier to port the program to microcontrollers, such as ATtiny. The sizes of
the two largest buffers, `LMBUF_SIZE` and `AMBUF_SIZE`, can be reduced during
compilation. This doesn't affect the moves played, as long as the buffers are large
enough.

The program `orig/chess` was compiled with the original V7 compiler and assembler,
running in the [Apout](https://github.com/DoctorWkt/Apout) PDP-11 simulator. It
was then given the same input as the port, and the output was compared. Many of
the games use the `test` command, which prints every evaluation term for every
move considered. Files `test/*.out` were produced by that original program, except for
`test/uci_*.out`:

    ./test/run_tests.sh

In the games `test/v7_not_v6_*`, the older version of the program from V6 chooses
different moves, so they check that the port plays like V7.

Notes for reproducing this:

 - Apout (as of version 2.4) divides negative numbers incorrectly on 64-bit
   machines, because `s_long` in `branch.c` is declared as `long` instead of
   `int32_t`. This has to be fixed first.
 - The line `setbuf(stdout, 0);` was added to `init.c`. Without it, the output of
   `printf` and `putchar` comes in a different order when it is not a terminal.

## Where the sources come from

Files in `orig/chess` are identical to `/usr/src/games/chess` of Version 7 Unix for
the PDP-11. The V6 distribution included only a binary, but sources from the V6
era (1977) survived on two tapes in the
[Unix Archive](https://www.tuhs.org/Archive/):
`Applications/Usenix_77/ug091377.tar.gz` (directory `3/ken/chess`) and
`Applications/Spencer_Tapes/unsw3.tar.gz` (directory `usr/source/chess`). Their
playing logic is the same as in V7.

The binary included in V6 itself is an older version of the program. In tests, it
often chose different moves. It also prints the time spent after every move, and has
no `setup`, `alg` and `test` commands.

The sources of the opening book are from the same tapes. `orig/book` was compiled from
them by the original PDP-11 compiler. It is the book from V6 with 25 more moves. See
[the article](ABOUT.md#versions-of-the-book) for details.

## Plans

- add V7 image to the [PyPDP11](https://github.com/amakukha/PyPDP11) project
- evaluate the strength of the chess engine
- restore the V6 version from the binary
