# About Ken Thompson's Unix chess

This is a guided tour of the chess program from Version 7 Unix (1979): how it sees
the board, how it chooses a move, where its opening book came from, and what else
Ken Thompson managed to fit into about 3,400 lines of C and PDP-11 assembly. The
compiled program is 19 KB, and it needed about 25 KB of memory, plus the stack.

By 1975 that was easy to afford, because a PDP-11 program could address 64 KB. Only a few
years earlier it would have been impossible: the first PDP-11 with Unix had 24 KB of memory,
of which [8 KB were left for user programs][evolution]. Only one of them could be in memory
at a time, and the others had to wait on the disk.

Small as it is, the program has a full-width search with quiescence, a separate search for
forced mates, a positional evaluation, an opening book with almost ten thousand
moves, two chess notations, two user interfaces (one of them apparently meant for a
telephone), saved games, a position editor, hints, taking moves back, clocks, and a
debugging mode.

Everything below was checked against the original sources in `orig/chess`, and most
of it against the original program running in a simulator. Names in parentheses are
functions, which have the same or similar names in the port, `src/chess.c`. Where
something is a guess, the text says so.

## Background

Thompson's interest in computer chess began early: a chess program is mentioned in
the first edition of the Unix manual, from 1971 ([Ritchie, 2001][ritchie]). According
to [Wikipedia][belle-wiki], he started the PDP-11 program that would become Belle in
the summer of 1972. Belle grew into special-purpose hardware, built with Joe Condon,
and won the World Computer Chess Championship in 1980.

In a [2005 interview][oral-history], Thompson recalled writing a chess program for the PDP-11
around 1972 or 1973 and entering it in the New Jersey Open, where it won one game and
drew two. He called it very weak, about 1200 points, and said that it was distributed
with early Unix as `chess`. So this is the family of programs that Belle grew out of,
although the versions we have were changed along the way. The README makes sure that
nobody expects too much:

> This program is not the one that won the U. S. championship.

The manual is equally modest. It promises "class D chess", which agrees with Thompson's
estimate, and warns that "over-use of this program will cause it to go away".

The program exists in at least three versions:

| Version | What survives |
|---|---|
| V6 Unix (1975) | only the binary; it often plays differently and lacks some commands |
| User group tapes (1977) | sources, with the same playing logic as in V7 |
| V7 Unix (1979) | sources and the binary; this is the version ported here |

The first two had a charming feature that V7 lost: when the program quit, it mailed the
moves of the game to a user called `chess`.

## The board

The board is an array of 64 numbers, one for each square, from a8 (0) to h1 (63).
Black pieces are positive, and White pieces are negative:

| Pawn | Knight | Bishop | Rook | Queen | King |
|---|---|---|---|---|---|
| 1 | 2 | 3 | 4 | 5 | 6 |

Going down the board adds 8, going right adds 1, so every kind of move is a constant
offset. The usual problem with such a board is to notice that a piece has reached the
edge. Many programs put a border around the board for this purpose. Thompson's solution
is a second array, `dir`. For every square, it has 12 bits which tell how close the
square is to each edge:

    row bits:     8th  7th  6th  -  -  3rd  2nd  1st
    column bits:  a    b    c    -  -  f    g    h

Every direction has a mask of the rows and columns from which it leads off the board.
For a knight jumping two squares up and one to the right, these are the 8th rank, the
7th rank and the h-file. One AND instruction answers the question.

## Making moves

A move is a pair of bytes, *from* and *to*. Special moves don't need flags, because
they can be recognized: a king that moves two squares from its initial position is
castling, and a pawn on the last rank becomes a queen (always a queen). En passant is
the odd one. It is encoded as a pawn moving *sideways*, onto the pawn it captures,
which is why `e5d6` has to be typed as `e5d5`.

To take a move back, the program needs to know what was there before. Everything that
a move can destroy is pushed on a stack (`ambuf`): the evaluation, castling rights,
the en passant square, both squares, the captured piece, and the type of the move.
The same stack also serves as the record of the game. Printing the score, repeating the
last move and detecting repetitions all work by unwinding and replaying it.

The material balance is updated with every move, so it is always at hand. It also
includes a few small bonuses:

 - a pawn gets 25 (a quarter of a pawn) for reaching the 6th rank, 75 for the 7th, and
   700 for the 8th, which adds up to exactly the difference between a queen and a pawn;
 - in the opening, moving the queen costs 1, moving the king costs 2, and castling
   gains 1.

## Choosing a move

For every move, the program goes through the same steps (`play`):

1. If the game is still in the opening book, play the book move.
2. Otherwise, look for a forced mate.
3. Otherwise, search.

### The search

This is a classic brute-force program, what Claude Shannon called type A: it looks at
every move up to a fixed depth. To save time, it uses a simplified form of alpha-beta
pruning, the method that chess engines still use today. There is one function for each
side (`bplay1` and `wplay1`), calling each other. Black tries to maximize the score, and
White tries to minimize it.

The depth is the computer's move and two more half-moves. In the endgame, it grows by
one, if a move took less than a minute. After that, only captures are followed
(`bquies`, `wquies`), up to eight half-moves deeper.

Alpha-beta pruning skips the moves that can't change the result: once the opponent has a
good enough reply to a move, its other replies don't matter. Here it is simplified: each
position only knows the best score found so far one level above it, and not two or more
levels above. Knuth and Moore analysed this variant in 1975 as procedure F1, as opposed
to the full F2. The missing "deep cutoffs" would save relatively little.

Good moves should be tried first for the pruning to work, so moves are sorted by
material gain. Illegal moves, which leave the king in check, are only discovered after
they have been made.

The search of captures has two features that are still used today:

 - **Standing pat.** A side doesn't have to capture. The current balance is already an
   acceptable score.
 - **Skipping hopeless captures.** A capture is only considered if it brings the score
   to within half a pawn of what the previous search promised. Today this is called
   delta pruning.

On average, in the test games, the program looked at about 1,900 positions in the full
search, 4,700 in the search of captures, and 800 while looking for mates, for each move.

What it doesn't have: a transposition table, iterative deepening, or any other memory
between searches, except for the expected score.

### Position only matters at the root

This is the most unusual decision in the program, and the one that made it practical.
The search only counts material. Positional judgement is applied once, to the moves
that the computer can make right now.

Before the search, every possible move is evaluated by six heuristics, and the list is
sorted by the result (`statl`). Then the moves are searched in this order, and a move
only replaces the current choice if its score is *strictly* better. Therefore, among
all the moves that lead to the same material, the program plays the one with the best
position. An expensive evaluation is done about 30 times per move instead of thousands.

There is one more safeguard: a move isn't chosen if it lets the opponent force a mate
in three.

### The six heuristics

The command `test` makes the program print all of them for every move it considers:

     19    0   22    0   31    0 =  72      0 e7e5
     23    0   22    0   22    0 =  67     -1 d8d6
      9    9   22    0   25    0 =  65      0 b8c6

The columns are the six terms, their sum, the result of the search, and the move.
Here, all three moves keep the material almost equal, and `e7e5` has the best position.

1. **Mobility:** the difference between the numbers of moves available to each side.
2. **Opening:** 9 for each knight and 8 for each bishop that left its initial square,
   minus 10 for a blocked central pawn. Black also gets 30 for castling, and loses 20
   for other king moves.
3. **Castling:** 20 for keeping the right to castle with an intact pawn shield, 22 if
   it is possible on both sides, and 40 for the shield after castling.
4. **"Prance"**, in Thompson's words: a penalty if the piece that has just moved can be
   driven back by a smaller piece.
5. **Control:** each piece that attacks an important square is counted, and cheap pieces
   count more than expensive ones. Until the middlegame, squares closer to the center are
   important. So are the squares around the opponent's king, once it can't castle any
   more. Pieces standing behind each other on the same line all count.
6. **Mate threat:** 15 if the move threatens to force a mate in two.

### Trading when ahead

Before each search, the values of all the pieces are shifted by one point in favour of
the side which is ahead by more than 1.5 pawns (`stage`). If Black is winning, capturing
a White pawn brings 101 points, and losing a Black pawn costs 99. Thus, every equal
trade gains two points, and the winning side is happy to simplify. All of this takes
one subtraction.

### Forced mates

The normal search would never see a long combination. For that, there is a separate one
(`mate`, `mater`, `xmater`), which only considers moves that give check, and all the
replies to them. It looks for a mate in four moves, with a twist: if there is only one
legal reply, the move is free and doesn't count towards the limit, unless the position
is repeated. Later, this idea became known as the one-reply extension.

As a result, the program can follow very long sequences. In the test games, it examined
lines of up to 22 consecutive checks. When it finds a mate, it announces it:

    Forced mate

### Time

There is no clock management in the modern sense. The program knows how much time each
side has used (in seconds), and adjusts the depth between moves, but never interrupts
itself. The user can: Ctrl+C stops the search and takes the user's last move back.

## The opening book

### The format

The book is a binary file (`orig/book`, 57,844 bytes) which contains a tree of moves. A
position is a list of entries, 4 bytes each: *from*, *to*, and the offset of the position
after the move. The list ends with -1, and the first two bytes of the file point to the
initial position. The same position reached in different ways is stored only once.

The program never loads the book into memory. It only remembers one number, the offset
of the current position, and reads a few bytes from the disk for each move.

It always plays the first move on the list. That makes it predictable: as White, it
always starts with 1. e4, and 1... e5 is always answered with 2. Nc3, because the file
with the Vienna Game comes first.

| | |
|---|---|
| Positions with book moves | 8,987 |
| Moves | 9,843 |
| Lines, counting different move orders | 1,245 |
| Longest line | 42 moves (Sicilian) |
| Illegal moves | none |

According to a quick check with Stockfish, two thirds of the lines end in a position
which is equal to within one pawn. In about 10%, one side is already winning by more
than three pawns. Probably, many of them are there to punish typical mistakes.

### Hidden names

The book knows the names of 25 openings, from "Ruy Lopez" to "Gorin Gambit". If the
lowest bit of an offset is set, the two bytes in front of that position point to its name.
The program clears this bit and never looks at the name. An earlier or a planned version
must have been able to print it.

### The sources

The book was compiled from text files, which are now in `orig/chess_book`. They look like
pages of a chess manual, in the descriptive notation:

      3	b-b4		"Giuoco Piano
      3		b-b4
    :gp
      4	p-b3
      4		n-b3
      5	p-q4
      5		pxp
      6	pxp
      6		b-n5+
      7	n-b3		 _ mco 59.1

White moves are in the first column, and Black moves are in the second one. A new
variation simply starts from an earlier move number. The name of an opening follows a
quotation mark, a colon defines a label, and an asterisk jumps to it. References follow
an underscore: `mco` and `pco` must be *Modern Chess Openings* and *Practical Chess
Openings*, the standard reference books of the time.

The third one, `wa`, is used more often than the others. It is almost certainly Weaver Adams,
an American master who spent decades trying to prove that White wins by force after 1. e4. Two
lines are [named after him][adams], and both are in the book, marked with `wa`:

 - the Adams Gambit in the Vienna Game: 1. e4 e5 2. Nc3 Nf6 3. Bc4 Nxe4 4. Qh5 Nd6 5. Bb3 Nc6
   6. d4 (`wa 27`);
 - the [Adams Attack][adams-attack] in the Sicilian: 1. e4 c5 2. Nf3 d6 3. d4 cxd4 4. Nxd4 Nf6
   5. Nc3 a6 6. h3 (`wa 46`).

The numbers go up to 91, and the first 30 of them are about the Vienna Game and its relatives.
Adams's famous book, *White to Play and Win* (1939), recommended the Bishop's Opening instead,
and he switched to the Vienna Game later. So the source was probably one of his later books,
*Simple Chess* or *Absolute Chess*.

The compiler itself survived only as a PDP-11 binary. It can be run in a simulator, as
described in the [README](orig/chess_book/README.md) next to it.

### The people

Several people contributed to the book, and left their names in the comments:

| File | Comment |
|---|---|
| `6.5` | Grunfeld defence W.R. Hartson (Contemporary chess openings), entered dec 27 1974 by T.A. Marsland, u. alberta. |
| `4.5` | Sicilian Defence O'Kelly (contemp chess open), entered by Ron Kostiuk, U. Alberta Jan 75 |
| `3.5` | Two Knights Defence, from the Edmonton Chess Report, based on the book by Y. Estrin. |
| `3.6` | spm and scj line, get back into ruy |

Tony Marsland, of the University of Alberta in Edmonton, was the author of another chess
program, [Wita][wita]. So at least some of the openings came from a fellow author of a
chess program, and a potential rival.

The two had known each other for years. Marsland worked at Bell Labs from 1968 to 1970, for
a while in the same department as Thompson. In [his notes][wita-history], he recalls that in
July 1970 Thompson was developing a timesharing system on a PDP-7, and encouraged him to
move it to Marsland's PDP-9. Marsland was about to leave for Alberta, and didn't do it. So
he missed a chance to be the first to port Unix.

The last comment is the most charming one. These are login names. `scj` is Steve
Johnson, the author of Yacc, Lint and the Portable C Compiler: V7 itself has a path
`/usr/scj/lint` in one of its scripts. `spm` is almost certainly Samuel P. Morgan, whose
address at Bell Labs was [spm@research.bell-labs.com][morgan]. He was the
[director][ritchie] of the Computing Science Research Center, where Unix was created.

Their line is 1. e4 e5 2. Bb5, an unusual way to get to the Ruy Lopez. It had to be added
to the book, presumably because they kept playing it, and the program had no answer
prepared. It is easy to imagine the scene: the author of Yacc and the director of the whole
center are playing chess against the computer, and Thompson is patching the book to keep up
with them. It could be an episode of *The Office*, except that this office produced Unix.

### Versions of the book

Three copies of the compiled book are known to us:

| Where | Size | |
|---|---|---|
| V6 Unix (1975) | 57,704 bytes | complete |
| Compiled from the 1977 sources | 57,844 bytes | complete, 25 more moves |
| UNSW tape (`unsw3.tar.gz`) | 5,864 bytes | the beginning of the same book; apparently, the compiler didn't finish |

Neither of the two surviving V7 tapes that we examined has a book, even though the
program is there and looks for it in `/usr/lib/book`.

This repository used to have the book from V6. It was replaced by the newer one, compiled
by Thompson's own compiler from the 1977 sources. Nothing was removed or reordered
in it, so the program makes the same choices as before, but it can answer more
moves of the opponent. These are all the additions:

 - Vienna Game: 1. e4 e5 2. Nc3 Nc6 3. Bc4 Bc5 4. Qg4 **Nd4** 5. Qxg7 Nxc2+ 6. Kd1;
 - Giuoco Piano: 1. e4 e5 2. Nf3 Nc6 3. Bc4 Bc5 4. c3 Nf6 5. d3 d6, and now **6. Bg5** and
   **6. b4**;
 - Bishop's Opening: 1. e4 e5 2. Bc4 Bc5 3. c3 d5 **4. exd5** Bxf2+;
 - the line of `spm` and `scj`: 1. e4 e5 **2. Bb5** Nc6 3. Nf3.

It is easy to be sure, because without these four fragments the sources compile into
*exactly* the book from V6, byte for byte. They are collected in
`orig/chess_book/v6.patch`.

## Talking to the user

The program accepts two notations and recognizes them automatically. The modern algebraic
one is trivial. The descriptive one, which was standard in the English-speaking world
at the time, is not: squares are named from the point of view of the side to move, and any
part may be omitted. `pxp` is a valid move, as long as only one pawn can capture a pawn.
The parser (`stdin`) doesn't try to understand the move. It collects whatever is known,
generates all the legal moves, and looks for those that match. If there are several, it
answers "ambiguous".

Saved games are a memory dump of the essential variables, the board, and the stack of
moves. That is why a restored game can be continued, printed, and taken back to its
beginning. The port can exchange these files with the original.

### Chess by phone?

There is a second user interface, `pio.c`. It spells everything out in words:

    pawn
    at
    king
    two
    to
    king
    four

The input consists only of digits, `*` and `#`. Moves are typed with digits for both
letters and numbers (`5254**` is e2e4), `*3` asks for the clock, and `#` starts again.
These are precisely the twelve buttons of a push-button telephone. Together with numbers
spelled as they sound ("twen", "tee" for "twenty"), it strongly suggests that this version
was meant to be played by phone, with a speech synthesizer at the other end. What else would one do
at the Bell Telephone Laboratories?

We haven't found any documents that confirm this.

## Bugs

After almost half a century, the program has earned a fair hearing for its bugs, too.
All of them are preserved in the port, because they affect how it plays:

 - One of the eight knight directions is missing in the calculation of square control
   (`ctrl.s`).
 - After Black castles kingside, the program checks whether a *White* pawn guards the
   Black king (`bheur3`). A minus sign was copied from the code for White.
 - Captures are supposed to be sorted by the value of the victim, and then by the
   attacker. Combining a positive and a negative number with a bitwise OR
   erases the attacker, so normally it is ignored. If the opponent is ahead, captures of
   pawns come first instead.
 - If a mate was announced, and then the user takes moves back to avoid it, the program
   may forget whose turn it is and move the opponent's pieces.
 - The depth is supposed to decrease if the program is too slow, but the label `decr`
   leads to an empty place.
 - The stack of moves has room for 171 half-moves. Longer games overwrite other data.
   This one is fixed in the port.

## From here to Belle

Belle, the chess machine that Thompson built with Joe Condon, followed the same idea as this
program: look at everything, and do it fast. But the work moved from software to hardware,
until in 1980 Belle became the world champion among computers. This is how the two compare,
according to the [Chess Programming Wiki][belle-cpw]:

| | Unix chess | Belle, final version |
|---|---|---|
| Runs on | any PDP-11 | custom boards, a PDP-11/23 and an LSI-11 |
| Speed | about 200 positions per second for an early software version of Belle | about 160,000 positions per second |
| Move generation | a loop over the squares | 64 circuits, one per square, working at once |
| Order of captures | the best victim; the attacker is ignored because of a [bug](#bugs) | the best victim, then the cheapest attacker |
| Evaluation | material in the search, position only at the root | a quick estimate of every position, and a full one if necessary |
| Memory of positions | none | a transposition table for 128K positions |
| Search | simplified alpha-beta | principal variation search |
| Strength | "class D" | master: 2250 points in 1983 ([Wikipedia][belle-wiki]) |

Some things survived the transition. Belle still sorted captures by victims first, this time
correctly. And getting out of check didn't count as a move for the depth of its search, which
resembles the free replies in the search for mates described above.

### Parabelle

Belle was not the only descendant. In the 1980s, Tony Marsland (see [above](#the-people))
studied parallel search with a program called Parabelle. It was written in C, and according to
[his own notes][wita-history], it was built from Thompson's "original (circa 1975) T.Belle
chess program". One of its parameters is familiar: the [report from 1983][parabelle] mentions
a search of captures up to eight half-moves deep, just like in Unix chess. We don't know how
close the code of T. Belle was to the version described here.

## Appendix: the predecessors

Nothing in the sources says where Thompson got the idea. But his program was not the first
one around him. At least three older programs could have inspired it:

- **The program from MIT.** In the interview, Thompson recalled a chess program for the PDP-7
  that came from MIT. He played one or two games with it, and thought that it was a variety of
  [the program by Alan Kotok][kotok] (misspelled as "Kotoc" in the transcript) and other MIT
  students, written between 1959 and 1962. Of these three, it's the only one he mentioned.
- **Wita.** Marsland began it at the University of Washington, starting from a program by Bob
  Stubblefield, who then left for Bell Labs too. From 1968 to 1970, Marsland worked at Bell Labs
  and [developed Wita][wita-history] there in his free time.
- **COKO.** Its third version was developed by Dennis Cooper and Ed Kozdrowicki, and
  [according to Monroe Newborn][newborn], this happened at the Bell Labs site in Whippany.

Wita and COKO both played in the first computer chess championship, in New York in 1970. So two
of its six participants had something to do with Bell Labs. A year later, `chess` was in the
Unix manual.

Strictly speaking, Wita was not a Bell Labs program. It ran on Burroughs computers of
other companies, which Marsland used through a teletype. But he knew Thompson (see
[above](#the-people)), so it is the most interesting one to compare. Judging by a
[description from 1973][rushton], the two programs were designed in nearly opposite ways:

| | Wita | Unix chess |
|---|---|---|
| Moves to search | selected: checks, captures, and the most promising of the others | all of them |
| Evaluation | detailed and non-linear, used in the search | material in the search, position only at the root |
| Between moves | keeps a part of the search tree | keeps only the expected score |
| Repeated positions in the tree | recognized and skipped | searched again |

In Shannon's terms, Wita is a type B program, and Unix chess is type A. Kotok's program and
COKO were selective too. So if Thompson was inspired by any of them, it was probably by the
fact that a computer could play chess, and not by the way they did it. This is a comparison of
descriptions: we haven't compared the code.

The two approaches kept drifting apart. In 1980, Marsland's program, by then renamed to Awit,
examined about 200 positions during a three-minute move, and Belle examined 30 to 40 million
([Chess Programming Wiki][awit]).

### Papers

Ideas could also come from papers. The best candidate was written in the same place: in 1949,
Claude Shannon worked at Bell Labs in Murray Hill, and [his paper][shannon] started the whole
field. Unix chess resembles the simplest program described there: it looks at every move to a
fixed depth, counts the material, and gives points for mobility. In 2001, Thompson himself
[wrote about Shannon][thompson-cpw] in the journal of the computer chess association.

Another candidate is the analysis of alpha-beta pruning by Donald Knuth and Ronald Moore. The
method itself was older than Unix: Kotok's program already used it. But their analysis
appeared as a [Stanford report][knuth] only in August 1974, when `chess` was already about
three years old. It could only influence the later versions, and even the V7 version doesn't
have the deep cutoffs which the paper explains. In the interview, Thompson admitted that he
hadn't really understood alpha-beta when he wrote his first programs.

We don't know if he had read either of them by then. He didn't name any papers.

## Further reading

 - D. M. Ritchie, [*Ken, Unix, and Games*][ritchie], ICGA Journal, 2001
 - J. Mashey, [*Oral History of Ken Thompson*][oral-history], Computer History Museum, 2005
 - [Belle][belle-cpw] on Chess Programming Wiki
 - P. G. Rushton, T. A. Marsland, [*Current Chess Programs: A Summary of Their Potential and
   Limitations*][rushton], 1973
 - F. Popowich, T. A. Marsland, [*Parabelle: Experience With a Parallel Chess
   Program*][parabelle], 1983
 - J. Schaeffer, [*The 1970 United States Computer Chess Championship*][schaeffer], 2020
 - D. E. Knuth, R. W. Moore, *An Analysis of Alpha-Beta Pruning*, Artificial
   Intelligence, 1975
 - C. E. Shannon, *Programming a Computer for Playing Chess*, Philosophical Magazine, 1950

[evolution]: https://pdos.csail.mit.edu/6.828/2005/readings/ritchie79evolution.html
[ritchie]: https://www.nokia.com/bell-labs/about/dennis-m-ritchie/ken-games.html
[belle-wiki]: https://en.wikipedia.org/wiki/Belle_(chess_machine)
[belle-cpw]: https://www.chessprogramming.org/Belle
[kotok]: https://www.chessprogramming.org/Kotok-McCarthy-Program
[newborn]: https://cacm.acm.org/blogcacm/the-laughing-is-over/
[shannon]: https://fermatslibrary.com/s/programming-a-computer-for-playing-chess
[thompson-cpw]: https://www.chessprogramming.org/Ken_Thompson
[knuth]: https://apps.dtic.mil/sti/html/tr/ADA000284/index.html
[adams]: http://www.chessmaniac.com/weaver-adams/
[adams-attack]: https://en.wikipedia.org/wiki/Weaver_W._Adams
[wita]: https://webdocs.cs.ualberta.ca/~tony/Public/Awit-Wita-ComputerChess/Wita-base/Wita-3/Wita-3.txt
[morgan]: https://www.ams.org/notices/199808/mem-morgan.pdf
[oral-history]: http://archive.computerhistory.org/projects/chess/related_materials/oral-history/thompson.oral_history.2005.102630661/thompson.oral_history_transcript.2005.102630661.pdf
[awit]: https://www.chessprogramming.org/Awit
[wita-history]: https://webdocs.cs.ualberta.ca/~tony/ICCA/wita-history-readme.txt
[parabelle]: https://webdocs.cs.ualberta.ca/~tony/TechnicalReports/TR83-7.pdf
[rushton]: https://webdocs.cs.ualberta.ca/~tony/OldPapers/Rushton-Marsland-Feb73.pdf
[schaeffer]: http://www.gambit.se/chess-research/bearbetat-material/schaeffer_2020_1970-us-computer-chess-championship.pdf
