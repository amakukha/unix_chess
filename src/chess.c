// Port of Ken Thompson's Unix chess program (Version 7 Unix, 1979) to C99.
//
// The original is a mix of pre-K&R C and PDP-11 assembly (see ../orig/chess).
// This is a faithful translation: the order of generated moves, the sorting
// algorithm, the evaluation and even the known bugs are kept, because all of
// them affect which move is played. Names of the original files are given in
// the section headers. Intentional deviations are marked with "PORT:".
//
// Comments starting with a lowercase letter (and the one starting with "-10")
// are copied from the original code.
// All the other comments were added in this port.

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

// * * * CONSTANTS * * *

#define uleft   04040
#define uright  04004
#define dleft   00440
#define dright  00404
#define left    00040
#define right   00004
#define up      04000
#define down    00400
#define u2r1    06004
#define u1r2    04006
#define d1r2    00406
#define d2r1    00604
#define d2l1    00640
#define d1l2    00460
#define u1l2    04060
#define u2l1    06040
#define rank2   00200
#define rank7   02000

#define MAX_TOTAL_VALUE 13800
#define IGNORE  0

// PORT: numbers of moves. Originally 1000 words (500 moves) and 1200 words (171
// moves). The original silently overran the latter after about 85 full moves.
// Both sizes can be redefined for small machines. Apart from the moves of the
// game, ambuf holds those being searched: up to 55 were seen in test games.
#ifndef LMBUF_SIZE
#define LMBUF_SIZE  4000
#endif
#ifndef AMBUF_SIZE
#define AMBUF_SIZE  2400
#endif
#define AMBUF_SEARCH 60
#define SBUF_SIZE   100

// PORT: the original uses bare numbers. Negative for White, positive for Black.
enum { PAWN = 1, KNIGHT, BISHOP, ROOK, QUEEN, KING };

// Out-of-board guard value, see `board`
#define FENCE   99

#ifndef BOOK
#define BOOK    "/usr/lib/book"
#endif

// * * * READABILITY MACROS * * *
//
// PORT: these macros were added to make the code easier to read. The original
// spells them out every time.

// Value of a piece from -KING to KING. This is how Ken Thompson wrote it: a
// pointer to the middle of the array can have negative indices.
#define PVAL(piece)         ((pval + 6)[piece])

// A move is a single number: the initial square is in the high byte, and the
// destination is in the low byte; originally m>>8, m&0377, and (from<<8)|to
#define FROM(move)          ((move) >> 8)
#define TO(move)            ((move) & 0xFF)
#define MOVE(from, to)      (((from) << 8) | (to))

// * * * GLOBAL VARIABLES AND CONSTANTS * * *

int8_t  attacv[64];     // Pieces controlling a square, 0-terminated
const int8_t center[64] = {
            2,3,4,4,4,4,3,2,
            3,6,8,8,8,8,6,3,
            4,8,12,12,12,12,8,4,
            4,8,12,14,14,12,8,4,
            4,8,12,14,14,12,8,4,
            4,8,12,12,12,12,8,4,
            3,6,8,8,8,8,6,3,
            2,3,4,4,4,4,3,2
};

// Heuristic functions for judging a position: zero-terminated lists for each side
int     wheur1(void);
int     wheur2(void);
int     wheur3(void);
int     wheur4(void);
int     wheur5(void);
int     wheur6(void);
int (*const wheur[])(void) = {
        &wheur1,
        &wheur2,
        &wheur3,
        &wheur4,
        &wheur5,
        &wheur6,
        0
};

int     bheur1(void);
int     bheur2(void);
int     bheur3(void);
int     bheur4(void);
int     bheur5(void);
int     bheur6(void);
int (*const bheur[])(void) = {
        &bheur1,
        &bheur2,
        &bheur3,
        &bheur4,
        &bheur5,
        &bheur6,
        0
};

int8_t  control[64];    // Importance of squares for the `control` heuristics
int     clktim[2];      // Clock time for each player; 0 - white
int     testf;          // Test mode: print evaluation of moves
int     qdepth = 8;     // Maximum depth of the search of captures
int     mdepth = 4;     // Maximum depth of the search for a forced mate
int     bookf;          // Book file
int     bookp;          // Offset of the current position in the book; 0 - out of book
int     manflg;         // Manual mode: the user plays for both sides
int     matflg;         // Forced mate has been announced
int     intrp;          // Interrupted by Ctrl+C
int     moveno = 1;     // Move number (counts pairs of moves)
int     gval;           // Who is winning? 1 - Black, -1 - White, 0 - about equal
int     game;           // "stage" of the game
int     abmove;         // Best move found by the search

// PORT: 4 bytes. The original keeps the same fields as 2 separate words in an
// array of integers.
struct candidate {
    int16_t score;      // Used for sorting
    int16_t move;       // MOVE(from, to)
};
struct candidate *lmp;  // Top of the list of generated moves (lmbuf)

// PORT: types of moves; the original uses bare numbers.
enum {
    BOTTOM = -1,    // Not a move: marks the bottom of the stack of made moves
    KING_MOVE,      // Except for castling
    NORMAL,
    CASTLE_K,       // o-o
    CASTLE_Q,       // o-o-o
    EN_PASSANT,
    PROMOTION
};

// PORT: 8 bytes. The original keeps the same fields as 7 words (14 bytes) in an
// array of integers, e.g., amp[-1] is the type of the last move and amp[-2] is
// the captured piece.
struct move {
    int16_t value;              // State before the move: value, flag, eppos
    uint8_t flag;
    int8_t  eppos;
    uint8_t from, to;
    int8_t  captured;           // Captured piece or 0
    int8_t  type;               // Type of the move, see above
};
struct move *amp;       // Top of the stack of made moves (ambuf)

char    *sbufp;         // Position in `sbuf` when parsing
int     lastmov;        // Not used
bool    mantom = false; // Man to move: false = White, true = Black
int     ply;            // Current depth of the search
int     value;          // Position value
int     ivalue;         // Score found by the previous search
int     mfmt;           // Move format: 1 - algebraic, 0 - descriptive notation
int     depth = 2;      // Depth of the full search
int     flag = 033;     // Castling rights: 01 - White o-o, 02 - White o-o-o,
                        //   010 - Black o-o, 020 - Black o-o-o
int     eppos = 64;     // Square passed over by the last double pawn move
int     bkpos = 4;      // Black king position
int     wkpos = 60;     // White king position
int     column;         // Output column
const int edge[8] = { 040, 020, 010, 0, 0, 1, 2, 4 };
int     pval[13];       // Piece values in the current position, use PVAL(piece)
const int ipval[13] = { // Initial piece values
            -3000, -900, -500, -300, -300, -100,
            0,
            100, 300, 300, 500, 900, 3000
};
int     dir[64];        // Proximity to the edges; generated from edge
// Negative: white, positive: black
// PORT: surrounded by fences as a bug fix. A pawn on its last rank (only possible
// in `setup` mode) makes the original move generator read outside of the board.
// PORT: bytes instead of words. In bgen.s and wgen.s, two pointers move along
// `board` and `dir` by the same offset, so both need elements of the same size,
// and `dir` doesn't fit in a byte. Here both are indexed by the square number.
int8_t  board_[16+64+16] = {
            FENCE, FENCE, FENCE, FENCE, FENCE, FENCE, FENCE, FENCE,
            FENCE, FENCE, FENCE, FENCE, FENCE, FENCE, FENCE, FENCE,
            ROOK, KNIGHT, BISHOP, QUEEN, KING, BISHOP, KNIGHT, ROOK,
            PAWN, PAWN, PAWN, PAWN, PAWN, PAWN, PAWN, PAWN,
            0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            -PAWN, -PAWN, -PAWN, -PAWN, -PAWN, -PAWN, -PAWN, -PAWN,
            -ROOK, -KNIGHT, -BISHOP, -QUEEN, -KING, -BISHOP, -KNIGHT, -ROOK,
            FENCE, FENCE, FENCE, FENCE, FENCE, FENCE, FENCE, FENCE,
            FENCE, FENCE, FENCE, FENCE, FENCE, FENCE, FENCE, FENCE,
};
int8_t  *const board = board_ + 16;
struct candidate lmbuf[LMBUF_SIZE];
struct move ambuf[AMBUF_SIZE];
char    sbuf[SBUF_SIZE];    // String buffer

// * * * FUNCTIONS * * *

void    _qsort(struct candidate* from, struct candidate* to);
int     lapse(void);
bool    wattack(int pos);
bool    battack(int pos);
void    attack(int pos);
void    bmove(int m);
void    bremove(void);
void    wmove(int m);
void    wremove(void);
void    bgen(void);
void    btry(int from, int mask, int offset);
void    wgen(void);
void    wtry(int from, int mask, int offset);
void    bagen(void);
void    wagen(void);
int     mater(int ns);
int     xmater(int ns);
bool    check(void);
void    decrem(void);
void    posit(void (*f)(int, int*), struct move* p, int* a);
void    out(int m);
void    onhup(int sig);
void    term(void);

// * * * qsort.s * * *

/**
 * Exchange two elements of the list of moves.
 */
static void exch(struct candidate* r1, struct candidate* r2) {
    struct candidate r0;

    r0 = *r1;
    *r1 = *r2;
    *r2 = r0;
}

/**
 * Sort moves in the ascending order of scores.
 * The algorithm is not stable, therefore it has to be exactly the same as the
 * original to get the same order of moves with equal scores.
 */
void _qsort(struct candidate* from, struct candidate* to) {
    struct candidate *r1, *r2, *r3;

    while (to - from > 1) {
        r1 = from;
        r2 = to;
        r3 = from + (to - from)/2;      // Pivot: element in the middle

loop:
        while (r1 < r3 && r1->score <= r3->score)
            r1++;
loop1:
        while (r2 > r3) {
            r2--;
            if (r2->score >= r3->score)
                continue;
            exch(r1, r2);
            if (r1 == r3)
                r3 = r2;                // Pivot has been moved
            goto loop;
        }
        if (r1 != r3) {
            exch(r1, r2);
            r3 = r1;                    // Pivot has been moved
            goto loop1;
        }

        _qsort(r3 + 1, to);
        to = r3;
    }
}

/**
 * Set a signal handler.
 */
static void catch(int sig, void (*f)(int)) {
    // PORT: no SA_RESTART, so that an interrupt ends read(2) like it did in V7
    struct sigaction sa = { .sa_handler = f };
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, NULL);
}

/**
 * Ctrl+C: interrupt the search or the output.
 */
static void onint(int sig) {
    (void)sig;
    intrp++;
}

/**
 * Quit the program.
 */
void onhup(int sig) {
    (void)sig;
    signal(SIGHUP, SIG_IGN);
    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
    term();
}

/**
 * Set up signal handling.
 */
void itinit(void) {
    if (signal(SIGHUP, SIG_IGN) != SIG_IGN)
        catch(SIGHUP, onhup);
    if (signal(SIGINT, SIG_IGN) != SIG_IGN)
        catch(SIGINT, onint);
    signal(SIGQUIT, SIG_IGN);
}

/**
 * Original name: clock()
 * @return Seconds passed since the previous call
 */
int lapse(void) {
    static time_t t;
    time_t now, d;

    now = time(NULL);
    d = now - t;
    t = now;
    return (int16_t)d;
}

// * * * att.s * * *

// does white/black attack position?

/**
 * Look for a slider `p` or a queen of the same color along one direction.
 * King (+-6) only counts if it is adjacent.
 */
static bool bwslide(int pos, int mask, int offset, int p, int q, int k) {
    // Original names: badiag, barank, wadiag, warank
    int a;

    if (dir[pos] & mask)
        return false;
    pos += offset;
    a = board[pos];
    if (a != 0)
        return (a == p || a == q || a == k);
    while ((dir[pos] & mask) == 0) {
        pos += offset;
        a = board[pos];
        if (a != 0)
            return (a == p || a == q);
    }
    return false;
}

/**
 * Is there a knight `n` (+-KNIGHT) which attacks the position?
 */
static bool knight(int pos, int n) {
    int d = dir[pos];

    return ((d & u2r1) == 0 && board[pos-15] == n)
        || ((d & u1r2) == 0 && board[pos- 6] == n)
        || ((d & d1r2) == 0 && board[pos+10] == n)
        || ((d & d2r1) == 0 && board[pos+17] == n)
        || ((d & d2l1) == 0 && board[pos+15] == n)
        || ((d & d1l2) == 0 && board[pos+ 6] == n)
        || ((d & u1l2) == 0 && board[pos-10] == n)
        || ((d & u2l1) == 0 && board[pos-17] == n);
}

/**
 * Does Black attack the position?
 * @return false if it does (sic), true if the position is safe for White
 */
bool battack(int pos) {
    if (knight(pos, KNIGHT)
    ||  bwslide(pos, uleft,  -9, BISHOP, QUEEN, KING)
    ||  bwslide(pos, uright, -7, BISHOP, QUEEN, KING)
    ||  bwslide(pos, dleft,   7, BISHOP, QUEEN, KING)
    ||  bwslide(pos, dright,  9, BISHOP, QUEEN, KING)
    ||  bwslide(pos, up,     -8, ROOK, QUEEN, KING)
    ||  bwslide(pos, left,   -1, ROOK, QUEEN, KING)
    ||  bwslide(pos, right,   1, ROOK, QUEEN, KING)
    ||  bwslide(pos, down,    8, ROOK, QUEEN, KING))
        return false;
    if ((dir[pos] & uleft) == 0 && board[pos-9] == PAWN)    // pawn?
        return false;
    if ((dir[pos] & uright) == 0 && board[pos-7] == PAWN)
        return false;
    return true;
}

/**
 * Does White attack the position?
 * @return false if it does (sic), true if the position is safe for Black
 */
bool wattack(int pos) {
    if (knight(pos, -KNIGHT)
    ||  bwslide(pos, uleft,  -9, -BISHOP, -QUEEN, -KING)
    ||  bwslide(pos, uright, -7, -BISHOP, -QUEEN, -KING)
    ||  bwslide(pos, dleft,   7, -BISHOP, -QUEEN, -KING)
    ||  bwslide(pos, dright,  9, -BISHOP, -QUEEN, -KING)
    ||  bwslide(pos, up,     -8, -ROOK, -QUEEN, -KING)
    ||  bwslide(pos, left,   -1, -ROOK, -QUEEN, -KING)
    ||  bwslide(pos, right,   1, -ROOK, -QUEEN, -KING)
    ||  bwslide(pos, down,    8, -ROOK, -QUEEN, -KING))
        return false;
    if ((dir[pos] & dleft) == 0 && board[pos+7] == -PAWN)    // pawn?
        return false;
    if ((dir[pos] & dright) == 0 && board[pos+9] == -PAWN)
        return false;
    return true;
}

// * * * ctrl.s * * *

// list pieces controlling a square

#define NONE    012345

/**
 * Add a knight standing at the given offset to the list `a`.
 * @return New end of the list
 */
static int8_t* patt(int8_t* a, int pos, int mask, int offset) {
    if ((dir[pos] & mask) == 0) {
        int p = board[pos+offset];
        if (p == KNIGHT || p == -KNIGHT)
            *a++ = p;
    }
    return a;
}

/**
 * Add pieces from one direction to the list `a`: `pawn` if it is adjacent, then all
 * the queens and `p` (bishops or rooks), of both colors, standing behind each other.
 * @return New end of the list
 */
static int8_t* satt(int8_t* a, int pos, int mask, int offset, int pawn, int p) {
    int b;

    if (dir[pos] & mask)
        return a;
    if (board[pos+offset] == pawn)
        *a++ = pawn;
    while ((dir[pos] & mask) == 0) {
        pos += offset;
        b = board[pos];
        if (b == 0)
            continue;
        if (b != p && b != -p && b != QUEEN && b != -QUEEN)
            break;
        *a++ = b;       // Keep going: pieces behind this one also count
    }
    return a;
}

/**
 * List pieces (except for kings) controlling a square in `attacv`.
 */
void attack(int pos) {
    int8_t *a = attacv;

    a = patt(a, pos, u2r1, -15);
    a = patt(a, pos, u1r2,  -6);
    // Direction d1r2 (+10) is missing in the original
    a = patt(a, pos, d2r1,  17);
    a = patt(a, pos, d2l1,  15);
    a = patt(a, pos, d1l2,   6);
    a = patt(a, pos, u1l2, -10);
    a = patt(a, pos, u2l1, -17);

    a = satt(a, pos, uleft,  -9,  PAWN, BISHOP);
    a = satt(a, pos, uright, -7,  PAWN, BISHOP);
    a = satt(a, pos, dleft,   7, -PAWN, BISHOP);
    a = satt(a, pos, dright,  9, -PAWN, BISHOP);
    a = satt(a, pos, up,     -8, NONE, ROOK);
    a = satt(a, pos, left,   -1, NONE, ROOK);
    a = satt(a, pos, right,   1, NONE, ROOK);
    a = satt(a, pos, down,    8, NONE, ROOK);
    *a = 0;
}

// * * * bmove.s * * *

/**
 * Make a Black move.
 */
void bmove(int m) {
    int from, to, p, type;

    to = TO(m);
    from = FROM(m);
    amp->value = value;
    amp->flag = flag;
    amp->eppos = eppos;
    amp->from = from;
    amp->to = to;
    p = board[to];
    amp->captured = p;
    if (p != 0)
        value -= PVAL(p);
    p = board[from];
    board[to] = p;
    board[from] = 0;
    eppos = -1;
    type = NORMAL;

    switch (p) {                        // type of man
    case PAWN:
        if (abs(from - to) == 1) {      // ep capture
            board[to] = 0;
            board[to+8] = PAWN;
            type = EN_PASSANT;
            break;
        }
        if (abs(from - to) == 16) {     // double move
            eppos = from + 8;
            break;
        }
        if (to < 40)
            break;
        value += 25;
        if (to < 48)
            break;
        value += 50;
        if (to < 56)
            break;
        value += 625;                   // queen promotion
        board[to] = QUEEN;
        type = PROMOTION;
        break;

    case KNIGHT:
    case BISHOP:
        break;

    case ROOK:
        if (from == 7)
            flag &= ~010;
        else if (from == 0)
            flag &= ~020;
        break;

    case QUEEN:
        if (game == 0)
            value--;
        break;

    case KING:
        bkpos = to;
        flag &= ~030;
        if (from == 4 && to == 6) {     // kingside castle
            value++;
            board[5] = ROOK;
            board[7] = 0;
            type = CASTLE_K;
            break;
        }
        if (from == 4 && to == 2) {     // queenside castle
            value++;
            board[3] = ROOK;
            board[0] = 0;
            type = CASTLE_Q;
            break;
        }
        if (game == 0)                  // king move
            value -= 2;
        type = KING_MOVE;
        break;

    default:
        abort();                        // Original: breakpoint trap
    }
    amp->type = type;
    amp++;
}

/**
 * Take back a Black move.
 */
void bremove(void) {
    int from, to, p, type;

    amp--;
    type = amp->type;
    p = amp->captured;
    to = amp->to;
    from = amp->from;
    eppos = amp->eppos;
    flag = amp->flag;
    value = amp->value;
    board[from] = board[to];
    board[to] = p;

    switch (type) {
    case KING_MOVE:
        bkpos = from;
        break;

    case NORMAL:
        break;

    case CASTLE_K:
        board[7] = ROOK;
        board[5] = 0;
        bkpos = 4;
        break;

    case CASTLE_Q:
        board[0] = ROOK;
        board[3] = 0;
        bkpos = 4;
        break;

    case EN_PASSANT:
        board[from] = PAWN;
        board[to+8] = 0;
        break;

    case PROMOTION:
        board[from] = PAWN;
        break;
    }
}

// * * * wmove.s * * *

/**
 * Make a White move.
 */
void wmove(int m) {
    int from, to, p, type;

    to = TO(m);
    from = FROM(m);
    amp->value = value;
    amp->flag = flag;
    amp->eppos = eppos;
    amp->from = from;
    amp->to = to;
    p = board[to];
    amp->captured = p;
    if (p != 0)
        value -= PVAL(p);
    p = board[from];
    board[to] = p;
    board[from] = 0;
    eppos = -1;
    type = NORMAL;

    switch (p) {                        // type of man
    case -PAWN:
        if (abs(from - to) == 1) {      // ep capture
            board[to] = 0;
            board[to-8] = -PAWN;
            type = EN_PASSANT;
            break;
        }
        if (abs(from - to) == 16) {     // double move
            eppos = from - 8;
            break;
        }
        if (to >= 24)
            break;
        value -= 25;
        if (to >= 16)
            break;
        value -= 50;
        if (to >= 8)
            break;
        value -= 625;                   // queen promotion
        board[to] = -QUEEN;
        type = PROMOTION;
        break;

    case -KNIGHT:
    case -BISHOP:
        break;

    case -ROOK:
        if (from == 63)
            flag &= ~1;
        else if (from == 56)
            flag &= ~2;
        break;

    case -QUEEN:
        if (game == 0)
            value++;
        break;

    case -KING:
        wkpos = to;
        flag &= ~3;
        if (from == 60 && to == 62) {   // kingside castle
            value--;
            board[61] = -ROOK;
            board[63] = 0;
            type = CASTLE_K;
            break;
        }
        if (from == 60 && to == 58) {   // queenside castle
            value--;
            board[59] = -ROOK;
            board[56] = 0;
            type = CASTLE_Q;
            break;
        }
        if (game == 0)                  // king move
            value += 2;
        type = KING_MOVE;
        break;

    default:
        abort();                        // Original: breakpoint trap
    }
    amp->type = type;
    amp++;
}

/**
 * Take back a White move.
 */
void wremove(void) {
    int from, to, p, type;

    amp--;
    type = amp->type;
    p = amp->captured;
    to = amp->to;
    from = amp->from;
    eppos = amp->eppos;
    flag = amp->flag;
    value = amp->value;
    board[from] = board[to];
    board[to] = p;

    switch (type) {
    case KING_MOVE:
        wkpos = from;
        break;

    case NORMAL:
        break;

    case CASTLE_K:
        board[63] = -ROOK;
        board[61] = 0;
        wkpos = 60;
        break;

    case CASTLE_Q:
        board[56] = -ROOK;
        board[59] = 0;
        wkpos = 60;
        break;

    case EN_PASSANT:
        board[from] = -PAWN;
        board[to-8] = 0;
        break;

    case PROMOTION:
        board[from] = -PAWN;
        break;
    }
}

// * * * bgen.s * * *

// generate moves

// Moves are pseudo-legal: king may be left in check.
// En passant is encoded as a move onto the captured pawn (one square
// sideways), so "e5d6 e.p." is "e5d5" in the algebraic notation.

// PORT: bgen.s has its own `btry` here. It was removed, because it does the same
// as `btry` from agen.c, which is used instead.

/**
 * Add Black moves along one direction until something is in the way.
 */
static inline void bslide(int pos, int mask, int offset) {
    int p, to;

    to = pos;
    while ((dir[to] & mask) == 0) {
        to += offset;
        p = board[to];
        if (p > 0)
            return;
        lmp->score = PVAL(p) - value;
        lmp->move = MOVE(pos, to);
        lmp++;
        if (p < 0)
            return;
    }
}

/**
 * Generate pseudo-legal Black moves, except for castling.
 */
void bgen(void) {
    int i;

    for (i = 63; i >= 0; i--) {
        switch (board[i]) {
        case PAWN:
            if ((dir[i] & dleft) == 0) {
                if (board[i+7] < 0)
                    btry(i, 0, 7);
                if (i+7 == eppos)
                    btry(i, 0, -1);
            }
            if ((dir[i] & dright) == 0) {
                if (board[i+9] < 0)
                    btry(i, 0, 9);
                if (i+9 == eppos)
                    btry(i, 0, 1);
            }
            if (board[i+8] == 0) {
                btry(i, 0, 8);
                if ((dir[i] & rank7) && board[i+16] == 0)
                    btry(i, 0, 16);
            }
            break;

        case KNIGHT:
            btry(i, u2r1, -15);
            btry(i, u1r2,  -6);
            btry(i, d1r2,  10);
            btry(i, d2r1,  17);
            btry(i, d2l1,  15);
            btry(i, d1l2,   6);
            btry(i, u1l2, -10);
            btry(i, u2l1, -17);
            break;

        case BISHOP:
            bslide(i, uleft,  -9);
            bslide(i, uright, -7);
            bslide(i, dleft,   7);
            bslide(i, dright,  9);
            break;

        case ROOK:
            bslide(i, up,     -8);
            bslide(i, down,    8);
            bslide(i, left,   -1);
            bslide(i, right,   1);
            break;

        case QUEEN:
            bslide(i, uleft,  -9);
            bslide(i, uright, -7);
            bslide(i, dleft,   7);
            bslide(i, dright,  9);
            bslide(i, up,     -8);
            bslide(i, left,   -1);
            bslide(i, right,   1);
            bslide(i, down,    8);
            break;

        case KING:
            btry(i, uleft,  -9);
            btry(i, uright, -7);
            btry(i, dleft,   7);
            btry(i, dright,  9);
            btry(i, up,     -8);
            btry(i, left,   -1);
            btry(i, right,   1);
            btry(i, down,    8);
            break;
        }
    }
}

// * * * wgen.s * * *

// generate moves

// PORT: wgen.s has its own `wtry` here. It was removed, because it does the same
// as `wtry` from agen.c, which is used instead.

/**
 * Add White moves along one direction until something is in the way.
 */
static inline void wslide(int pos, int mask, int offset) {
    int p, to;

    to = pos;
    while ((dir[to] & mask) == 0) {
        to += offset;
        p = board[to];
        if (p < 0)
            return;
        lmp->score = value - PVAL(p);
        lmp->move = MOVE(pos, to);
        lmp++;
        if (p > 0)
            return;
    }
}

/**
 * Generate pseudo-legal White moves, except for castling.
 */
void wgen(void) {
    int i;

    for (i = 63; i >= 0; i--) {
        switch (board[i]) {
        case -PAWN:
            if ((dir[i] & uleft) == 0) {
                if (board[i-9] > 0)
                    wtry(i, 0, -9);
                if (i-9 == eppos)
                    wtry(i, 0, -1);
            }
            if ((dir[i] & uright) == 0) {
                if (board[i-7] > 0)
                    wtry(i, 0, -7);
                if (i-7 == eppos)
                    wtry(i, 0, 1);
            }
            if (board[i-8] == 0) {
                wtry(i, 0, -8);
                if ((dir[i] & rank2) && board[i-16] == 0)
                    wtry(i, 0, -16);
            }
            break;

        case -KNIGHT:
            wtry(i, u2r1, -15);
            wtry(i, u1r2,  -6);
            wtry(i, d1r2,  10);
            wtry(i, d2r1,  17);
            wtry(i, d2l1,  15);
            wtry(i, d1l2,   6);
            wtry(i, u1l2, -10);
            wtry(i, u2l1, -17);
            break;

        case -BISHOP:
            wslide(i, uleft,  -9);
            wslide(i, uright, -7);
            wslide(i, dleft,   7);
            wslide(i, dright,  9);
            break;

        case -ROOK:
            wslide(i, up,     -8);
            wslide(i, down,    8);
            wslide(i, left,   -1);
            wslide(i, right,   1);
            break;

        case -QUEEN:
            wslide(i, uleft,  -9);
            wslide(i, uright, -7);
            wslide(i, dleft,   7);
            wslide(i, dright,  9);
            wslide(i, up,     -8);
            wslide(i, left,   -1);
            wslide(i, right,   1);
            wslide(i, down,    8);
            break;

        case -KING:
            wtry(i, uleft,  -9);
            wtry(i, uright, -7);
            wtry(i, dleft,   7);
            wtry(i, dright,  9);
            wtry(i, up,     -8);
            wtry(i, left,   -1);
            wtry(i, right,   1);
            wtry(i, down,    8);
            break;
        }
    }
}
// * * * I/O * * *

/**
 * Original name: getchar()
 */
int getch(void) {
    unsigned char c;
    ssize_t n;

    while (true) {
        c = 0;
        n = read(0, &c, 1);
        if (n < 0 && errno == EINTR && !intrp)
            continue;       // PORT: some other signal, e.g., window resize
        if (c == 0 && intrp) {
            intrp = 0;
            continue;
        }
        return c;
    }
}

#ifdef PIO

// * * * pio.c * * *
//
// Alternative user interface: spelled out output and `#1234**` input. Only digits,
// `*` and `#` are used, so it was probably meant for playing by phone, with a
// speech synthesizer.
// It wasn't used by the original makefile.

/**
 * Print a separator.
 * Original name: pause()
 */
void pause_(void) {
    printf("...\n");
}

/**
 * Print a number up to 12, or a stem of a bigger one, e.g., "twen" for "twenty".
 */
void putdig(int n) {
    char *s;

    s = "god only knows";
    switch(n) {

    case 0:
            s = "zero";
            break;

    case 1:
            s = "one";
            break;

    case 2:
            s = "two";
            break;

    case 3:
            s = "three";
            break;

    case 4:
    case 15:
            s = "four";
            break;

    case 5:
            s = "five";
            break;

    case 6:
    case 17:
            s = "six";
            break;

    case 7:
    case 18:
            s = "seven";
            break;

    case 8:
    case 19:
            s = "eight";
            break;

    case 9:
    case 20:
            s = "nine";
            break;

    case 10:
            s = "ten";
            break;

    case 11:
            s = "eleven";
            break;

    case 12:
            s = "twelve";
            break;

    case 13:
            s = "twen";
            break;

    case 14:
            s = "thir";
            break;

    case 16:
            s = "fif";
            break;
    }
    printf("%s", s);
}

/**
 * Convert a number to English words and print it.
 */
void putnumb(int n) {
    if (n <= 12) {
        // Case 0..12
        putdig(n);
        putchar('\n');
        return;
    }
    if (n <= 19) {
        // Case 13..19
        putdig(n+1);
        printf("teen\n");
        return;
    }
    if (n >= 100) {
        // Case >= 100
        putnumb(n/100);
        printf("hundred\n");
        n %= 100;
        if (n) {
            putnumb(n);
        }
        return;
    }
    // Case 20..99
    putdig(n/10 + 11);
    printf("tee\n");
    n %= 10;
    if (n) {
        putnumb(n);
    }
}

/**
 * Print the name of a piece, given its letter.
 */
void putpiece(char p) {
    char *s;

    s = "god only knows";
    switch(p) {

    case 'p':
        s = "pawn";
        break;

    case 'n':
        s = "knight";
        break;

    case 'b':
        s = "bishop";
        break;

    case 'r':
        s = "rook";
        break;

    case 'q':
        s = "queen";
        break;

    case 'k':
        s = "king";
        break;
    }
    printf("%s\n", s);
}

/**
 * Print the name of a piece in English.
 */
void stdp(int p) {
    if(p < 0)
        p = -p;
    p = "ppnbrqk"[p];
    putpiece(p);
}

/**
 * Print a square in the descriptive notation, in words.
 */
void stdb(int b) {
    int r, f;

    r = b/8;
    if((f = b%8) < 4)
        putpiece('q'); else {
        putpiece('k');
        f = 7-f;
    }
    f = "rnb\0"[f];
    if(f)
        putpiece(f);
    putnumb(mantom? r+1: 8-r);
}

/**
 * Print a move in words.
 */
void out(int m) {
        int from, to, epf, pmf;

        from = FROM(m);
        to = TO(m);
        mantom ? bmove(m) : wmove(m);
        epf = pmf = 0;
        switch(amp[-1].type) {

        case KING_MOVE:
        case NORMAL:
                stdp(board[to]);
        ed:
                printf("at\n");
                stdb(from);
                if(amp[-1].captured) {
                        printf("takes\n");
                        stdp(amp[-1].captured);
                        printf("at\n");
                } else
                        printf("to\n");
                stdb(to);
                break;

        case CASTLE_Q:
                printf("castle queen side\n");
                break;

        case CASTLE_K:
                printf("castle king side\n");
                break;

        case EN_PASSANT:
                epf = 1;
                putpiece('p');
                goto ed;

        case PROMOTION:
                pmf = 1;
                putpiece('p');
                goto ed;
        }
        if(pmf) {
                printf("becomes\n");
                putpiece('q');
        }
        if(epf) {
                printf("en passent\n");
        }
        if(check())
                printf("check\n");
        mantom ? bremove() : wremove();
}

/**
 * Print a move with its number.
 */
void out1(int m, int* ignored) {
    (void)ignored;
    putnumb(moveno);
    pause_();
    out(m);
    pause_();
}

/**
 * Copy string `s` to `sbuf`
 */
void spread(char* s) {
    char *p;
    p = sbuf;
    while ((*p++ = *s++));
}

/**
 * Read line
 */
void rline(void) {
        char *p1;
        int c;

loop0:
        p1 = sbuf;
loop:
        c = getch();
        if (c <= 0)
                exit(0);
        if (c == '#')
                goto loop0;
        if (c != '*') {
                *p1++ = c;
                goto loop;
        }
        switch (getch()) {

        case '#':
                goto loop0;

        case '*':
                if (p1 != sbuf+4) {
                        printf("bad input\n");
                        goto loop0;
                }
                sbuf[0] += 'a' - '1';
                sbuf[2] += 'a' - '1';
                *p1++ = '\0';
                return;

        case '0':
                exit(0);

        case '1':
                spread("");
                return;

        case '2':
                spread("first");
                return;

        case '3':
                spread("clock");
                return;

        case '4':
                spread("score");
                return;

        case '5':
                spread("remove");
                return;

        case '6':
                spread("repeat");
                return;

        case '7':
                spread("save");
                return;

        case '8':
                spread("restore");
                return;
        }
        printf("bad option\n");
        goto loop;
}

/**
 * Print one move of the score of the game.
 */
void score1(int m, int* ignored) {
    (void)ignored;
    if (!mantom) {
        putnumb(moveno);
        pause_();
    }
    out(m);
    pause_();
}

/**
 * Print all the moves made so far.
 */
void score(void) {
    struct move *p;

    p = amp;
    while (amp[-1].type != BOTTOM) {
        mantom ? wremove() : bremove();
        decrem();
    }
    posit(score1, p, IGNORE);
    printf("the end\n");
}

/**
 * Print board.
 */
void pboard(void) {
    int i, x, y, p;

    i = 0;
    x = 8;
    while (x--) {
        y = 8;
        while (y--) {
            p = board[i++];
            if (p == 0) {
                printf("space\n");
            } else {
                printf((p < 0) ? "white " : "black ");
                putpiece("kqrbnp pnbrqk"[p+6]);
            }
        }
        pause_();
        printf("end\n");
        pause_();
    }
}

/**
 * Print the time spent. Not used.
 */
void prtime(int a, int b) {
    printf("compute time is\n");
    putnumb(a);
    printf("real time is\n");
    putnumb(b);
    pause_();
}

#else

// * * * io.c * * *

/**
 * Original name: putchar()
 */
void putch(int c) {
    switch (c) {
    case '\t':
        do
            putch(' ');
        while (column%8);
        return;

    case '\n':
        column = 0;
        break;

    default:
        column++;
    }
    putchar(c);
}

/**
 * Read line
 */
void rline(void) {
    char *p1;
    int c;

    p1 = sbuf;
    while ((c = getch()) != '\n') {
        if (c <= 0)
            onhup(0);
        if (p1 < sbuf + SBUF_SIZE - 1)  // PORT: no overflow
            *p1++ = c;
    }
    *p1++ = '\0';
}

/**
 * Print board.
 */
void pboard(void) {
    int i, x, y, c, p;

    c = 0;
    i = 0;
    x = 8;
    while (x--) {
        if (!mantom || mfmt)
            putch('1'+x);
        else
            putch('8'-x);
        putch(' ');
        c++;
        y = 8;
        while (y--) {
            c++;
            putch(' ');
            if ((p = board[i++]))
                putch("kqrbnp PNBRQK"[p+6]);
            else if ((c&1) != 0)
                putch('*');
            else
                putch('-');
        }
        putch('\n');
        if (intrp)
            return;
    }
    if (mfmt)
        printf("\n   a b c d e f g h");
    else
        printf("\n   q q q q k k k k\n   r n b     b n r");
    printf("\n");
}

/**
 * Print the letter of a piece in the descriptive notation.
 * Here and below, "std" is "standard": this is how the manual calls this notation.
 */
void stdp(int p) {
    if (p < 0)
        p = -p;
    p = "ppnbrqk"[p];
    putch(p);
}

/**
 * Print a square in the descriptive notation, e.g., "kn3".
 */
void stdb(int b) {
    int r, f;

    r = b/8;
    if ((f = b%8) < 4) {
        putch('q');
    } else {
        putch('k');
        f = 7-f;
    }
    f = "rnb\0"[f];
    if (f)
        putch(f);
    putch(mantom ? r+'1' : '8'-r);
}

/**
 * Print a square in the algebraic notation, e.g., "e4".
 */
void algco(int p) {
    putch('a'+(p%8));
    putch('8'-(p/8));
}

/**
 * Print a move in the current notation.
 */
void out(int m) {
    int from, to, epf, pmf;

    from = FROM(m);
    to = TO(m);
    if (mfmt) {
        algco(from);
        algco(to);
        return;
    }
    mantom ? bmove(m) : wmove(m);
    epf = pmf = 0;
    switch (amp[-1].type) {

    case KING_MOVE:
    case NORMAL:
        stdp(board[to]);
    ed:
        putch('/');
        stdb(from);
        if (amp[-1].captured) {
            putch('x');
            stdp(amp[-1].captured);
            putch('/');
        } else {
            putch('-');
        }
        stdb(to);
        break;

    case CASTLE_Q:
        putch('o');
        putch('-');
        // Fall through

    case CASTLE_K:
        putch('o');
        putch('-');
        putch('o');
        break;

    case EN_PASSANT:
        epf = 1;
        putch('p');
        goto ed;

    case PROMOTION:
        pmf = 1;
        putch('p');
        goto ed;
    }
    if (pmf) {
        putch('(');
        putch('q');
        putch(')');
    }
    if (epf) {
        putch('e');
        putch('p');
    }
    if (check())
        putch('+');
    mantom ? bremove() : wremove();
}

/**
 * Print a move with its number.
 */
void out1(int m, int* ignored) {
    (void)ignored;
    printf("%d. ", moveno);
    if (mantom)
        printf("... ");
    out(m);
    putch('\n');
}

/**
 * Print one move of the score of the game: White on the left, Black on the right.
 */
void score1(int m, int* ignored) {
    (void)ignored;
    if (intrp)
        return;
    if (!mantom) {
        if (moveno < 10)
            putch(' ');
        else
            putch(moveno/10 + '0');
        putch(moveno%10 + '0');
        putch('.');
        putch(' ');
    } else {
        while (column < 20)
            putch(' ');
    }
    out(m);
    if (mantom)
        putch('\n');
}

/**
 * Print all the moves made so far.
 */
void score(void) {
    struct move *p;

    putch('\n');
    p = amp;
    while (amp[-1].type != BOTTOM) {
        mantom ? wremove() : bremove();
        decrem();
    }
    posit(score1, p, IGNORE);
    putch('\n');
}

#endif
// * * * init.c * * *

void show_clock_time(const char *color, int t) { // Original name: ctime
    printf("%s: %d:%d%d\n", color, t/60, (t/10)%6, t%10);
}

/**
 * Is any of the kings in check?
 */
bool check(void) {
    return !wattack(bkpos) || !battack(wkpos);
}

/**
 * Pass the turn after a move: update the clock and the move number.
 */
void increm(void) {
    clktim[mantom] += lapse();
    if (mantom)
        moveno++;
    mantom = !mantom;
}

/**
 * Pass the turn back after a move was taken back.
 */
void decrem(void) {
    mantom = !mantom;
    if (mantom)
        moveno--;
}

/**
 * Determines "stage" of the game.
 * There are four stages: from 0 to 3.
 * Stages 2 and 3 are determined by how much material left on both sides.
 */
void stage(void) {
    int i, a;

    qdepth = depth + 8;     // Limit for the search of captures

    for (i=0; i<13; i++) {
            pval[i] = ipval[i];
    }

    // Calculate current value
    value = 0;
    for (i=0; i<64; i++) {
            a = board[i];
            value += PVAL(a);
    }

    // Who is winning?
    if (value > 150) {
            gval = 1;
    } else if (value < -150) {
            gval = -1;
    } else {
            gval = 0;
    }

    // Modify piece values: whoever is ahead is encouraged to trade pieces
    for (i = -6; i <= 6; i++) {
            a = PVAL(i);
            a += (a < 0) ? -50 : 50;
            a /= 100;
            if (i) {
                    PVAL(i) = a*100 - gval;
            }
    }

    // Calculate total remaining value
    a = MAX_TOTAL_VALUE;
    for (i = 64; i--;) {
            a -= abs(PVAL(board[i]));
    }

    // Determine the game stage
    if (a > 4000) {
            game = 3;
    } else if (a > 2000) {
            game = 2;
    } else if (moveno > 5) {
            game = 1;
    } else {
            game = 0;
    }
}

/**
 * Replay moves from `amp` up to `p`, calling `f` before each of them.
 */
void posit(void (*f)(int, int*), struct move* p, int* a) {
        int m;

        while (amp != p) {
                m = MOVE(amp->from, amp->to);
                (*f)(m, a);
                if (mantom) {
                        bmove(m);
                        moveno++;
                        mantom = 0;
                } else {
                        wmove(m);
                        mantom = 1;
                }
        }
}

/**
 * Compare two extended boards. If equal, increment 66th byte.
 */
void rept1(int m, int* a) {
    (void)m;
    // Same player?
    if (mantom != a[64]) {
        return;
    }
    // Compare two boards
    for (int i=0; i<64; i++) {
        if(board[i] != a[i])
            return;
    }
    a[65]++;
}

/**
 * Take moves back until an irreversible one (a capture or a pawn move), then
 * replay them, counting the positions equal to the current one.
 * @return Number of previous occurrences of the current position
 */
int repetition(void) {
    // Original name: rept()
    int a[66], i;
    struct move *p;

    for (i=0; i<64; i++) {
        a[i] = board[i];
    }
    a[64] = mantom;
    a[65] = 0;
    p = amp;
    while (amp[-1].type != BOTTOM) {
        if (amp[-1].captured)
            break;
        i = board[amp[-1].to];
        if (i == PAWN || i == -PAWN)
            break;
        mantom ? wremove(): bremove();
        decrem();
    }
    posit(rept1, p, a);
    return a[65]; // Repetition counter
}

// * * * agen.c * * *

/**
 * Add a Black move to the list, unless the square is taken by an own piece.
 * @return true if the square is occupied
 */
bool bcheck(int from, int to) {
    if (board[to] > 0) {
            return true;    // Own piece
    }
    lmp->score = PVAL(board[to]) - value;
    lmp->move = MOVE(from, to);
    lmp++;
    return (board[to] != 0);
}

/**
 * Add a White move to the list, unless the square is taken by an own piece.
 * @return true if the square is occupied
 */
bool wcheck(int from, int to) {
    if (board[to] < 0) {
        return true;
    }
    lmp->score = value - PVAL(board[to]);
    lmp->move = MOVE(from, to);
    lmp++;
    return (board[to] != 0);
}

/**
 * Try to add a Black move. `mask` tells which edges of the board make it impossible.
 */
void btry(int from, int mask, int offset) {
    if ((dir[from] & mask) == 0)
        bcheck(from, from + offset);
}

/**
 * Try to add a White move. `mask` tells which edges of the board make it impossible.
 */
void wtry(int from, int mask, int offset) {
    if ((dir[from] & mask) == 0)
        wcheck(from, from + offset);
}

/**
 * Generate all the legal Black moves, including castling.
 */
void bagen(void) {
        struct candidate *p1, *p2;

        p1 = lmp;
        if ((flag&010)!=0)
        if (board[5]==0 && board[6]==0 && board[7] == ROOK)
        if (wattack(4) && wattack(5) && wattack(6))
                btry(4, 0, 2); /* kingside castle */
        if ((flag&020)!=0)
        if (board[0] == ROOK && board[1]==0 && board[2]==0 && board[3]==0)
        if (wattack(2) && wattack(3) && wattack(4))
                btry(4, 0, -2); /* queenside castle */
        bgen();
        p2 = p1;
        while(p2 != lmp) {
                bmove(p2->move);
                if(wattack(bkpos)) {
                        *p1++ = *p2;
                }
                p2++;
                bremove();
        }
        lmp = p1;
}

/**
 * Generate all the legal White moves, including castling.
 */
void wagen(void) {
        struct candidate *p1, *p2;

        p1 = lmp;
        if ((flag&1)!=0)
        if (board[61]==0 && board[62]==0 && board[63] == -ROOK)
        if (battack(60) && battack(61) && battack(62))
                wtry(60, 0, 2); /* kingside castle */
        if ((flag&2)!=0)
        if (board[56] == -ROOK && board[57]==0 && board[58]==0 && board[59]==0)
        if (battack(58) && battack(59) && battack(60))
                wtry(60, 0, -2); /* queenside castle */
        wgen();
        p2 = p1;
        while(p2 != lmp) {
                wmove(p2->move);
                if(battack(wkpos)) {
                        *p1++ = *p2;
                }
                p2++;
                wremove();
        }
        lmp = p1;
}

// * * * stat.c * * *

/**
 * Static evaluation of the position after a White move: sum of all the heuristics.
 * Prints every term if `f` is set.
 */
int wstatic(int f) {
    int i, j, h, (*p)(void);

    h = i = 0;
    while((p = wheur[h++])) {
        j = (*p)();
        if(f)
            printf("%4d ", j);
        i += j;
    }
    if(f)
        printf("=%4d ", i);
    return(-i);
}

/**
 * Static evaluation of the position after a Black move: sum of all the heuristics.
 * Prints every term if `f` is set.
 */
int bstatic(int f) {
    int i, j, h, (*p)(void);

    h = i = 0;
    while((p = bheur[h++])) {
        j = (*p)();
        if(f)
            printf("%4d ", j);
        i += j;
    }
    if(f)
        printf("=%4d ", i);
    return(-i);
}

/**
 * Generate legal moves and sort them by static evaluation.
 * @return Beginning of the list
 */
struct candidate* statl(void) {
    struct candidate *p1, *p2;

    p1 = p2 = lmp;
    stage();
    mantom ? bagen() : wagen();
    // The original also has a check `if(lmp == p1+1) return(p1);` here. It is never
    // true: p1+1 is in the middle of the first move there.
    while(p2 != lmp) {
        if (mantom) {
            bmove(p2->move);
            p2->score = bstatic(0);
            bremove();
        } else {
            wmove(p2->move);
            p2->score = wstatic(0);
            wremove();
        }
        p2++;
    }
    _qsort(p1, lmp);
    return(p1);
}

/**
 * Can the piece at `ploc`, which has just moved, be captured by a smaller one?
 * @return 1/60 of the piece value, 0 if it cannot
 */
int xheur(int ploc) {
    struct candidate *p1, *p2;
    int from, to, pie;

    pie = board[ploc];
    p1 = lmp;
    p2 = p1;
    mantom ? wgen() : bgen();
    while(p2 != lmp) {
        to = TO(p2->move);
        if(to == ploc) {
            from = FROM(p2->move);
            if(abs(board[from]) < abs(pie)) {
                lmp = p1;
                return(PVAL(pie)/60);
            }
        }
        p2++;
    }
    lmp = p1;
    return(0);
}

/**
 * Increase importance of a neighboring square, if it is on the board.
 */
void srnd1(int p, int m, int o) {
    if ((dir[p]&m) == 0)
        control[p+o] += 10;
}

/**
 * Increase importance of a square (where a king is) and the squares surrounding it.
 */
void srnd(int p) {
    srnd1(p, uleft, -9);
    srnd1(p, uright, -7);
    srnd1(p, dleft, 7);
    srnd1(p, dright, 9);
    srnd1(p, up, -8);
    srnd1(p, left, -1);
    srnd1(p, right, 1);
    srnd1(p, down, 8);
    srnd1(p, 0, 0);
}

// * * * mater.c * * *

/**
 * Side to move checks the opponent: is there a mate in `ns` moves?
 */
int mater(int ns) {
    struct candidate *p1, *p2, *p3;
    int f;

    if (intrp || --ns < 0)
        return(0);
    p1 = lmp;
    p2 = p1;
    p3 = p1;
    mantom ? wgen() : bgen();
    while (p2 != lmp) {
        mantom ? wmove(p2->move) : bmove(p2->move);
        if ((!mantom && !battack(wkpos) && wattack(bkpos)) ||
            (mantom && !wattack(bkpos) && battack(wkpos))) {
            *p3 = *p2;
            p3++;
        }
        mantom ? wremove() : bremove();
        p2++;
    }
    lmp = p3;
    p2 = p1;
    while (p2 != lmp) {
        mantom ? wmove(p2->move) : bmove(p2->move);
        f = xmater(ns);
        mantom ? wremove() : bremove();
        if (f) {
            abmove = p2->move;
            lmp = p1;
            return(1);
        }
        p2++;
    }
    lmp = p1;
    return(0);
}

/**
 * Do all the replies lead to a mate?
 */
int xmater(int ns) {
    struct candidate *p1, *p2;
    int f;

    p1 = lmp;
    p2 = p1;
    mantom ? bagen() : wagen();
    if (p2+1 == lmp && repetition() == 0)
        ns++;               // Forced reply
    while (p2 != lmp) {
        mantom ? bmove(p2->move) : wmove(p2->move);
        f = mater(ns);
        mantom ? bremove() : wremove();
        if (!f) {
            lmp = p1;
            return(0);
        }
        p2++;
    }
    lmp = p1;
    return(1);
}

/**
 * Search for a forced mate by consecutive checks.
 */
int mate(int n, int f) {
    int a, b;

    mantom = !mantom;
    if (f == 0) {
        b = mater(n);
        mantom = !mantom;
        return(b);
    }
    b = 0;
    if (matflg) {
        a = 1;
        while (!mater(a)) {
            if (a >= n) {
                matflg = 0;
                return(0);  // Sic: `mantom` isn't restored
            }
            a++;
        }
        b = abmove;
        goto out;
    }
    a = n;
    while (mater(a)) {
        if (a == mdepth) {
            printf("Forced mate\n");
            matflg++;
        }
        b = abmove;
        if (a == 0)
            break;
        a--;
    }
out:
    mantom = !mantom;
    if (b) {
        abmove = b;
        return(1);
    }
    return(0);
}

// * * * wheur.c * * *

/*
 *  mobility
 *  1 for each potential move
 */
int wheur1(void) {
    struct candidate *p1, *p2, *p3;
    int i;
    int pto = 0;

    if (amp[-1].captured) {
        i = amp[-1].to;
        pto = board[i];
        board[i] = 0;
    }
    p1 = lmp;
    wgen();
    p2 = lmp;
    lmp = p1;
    bgen();
    p3 = lmp;
    lmp = p1;
    i = p2-p3;
    if (amp[-1].captured)
        board[amp[-1].to] = pto;
    return(i);
}

/*
 *  opening 'goodies'
 */
int wheur2(void) {
    int i;

    i = 0;
    if (game > 2) return(i);
    /*
     * minor pieces out
     * knights before bishops
     */
    i += 9*((board[57] != -KNIGHT)+
        (board[62] != -KNIGHT));
    i += 8*((board[58] != -BISHOP)+
        (board[61] != -BISHOP));
    /*
     * blocked central pawns
     */
    if (board[51] == -PAWN && board[51-8] != 0) i -= 10;
    if (board[52] == -PAWN && board[52-8] != 0) i -= 10;
    return(i);
}

/*
 *  castle
 */
int wheur3(void) {
    int i;

    i = 0;
    /*
     * queenside ability
     */
    if (flag&02 && board[48] == -PAWN && board[49] == -PAWN && board[50] == -PAWN)
        i += 20;
    /*
     *  kingside ability
     */
    if (flag&01 && board[53] == -PAWN && board[54] == -PAWN && board[55] == -PAWN)
        i += 20;
    /*
     * if both
     */
    if (i == 40)
        i = 22;
    /*
     * if castled,
     * keep pawns in
     */
    if (wkpos == 58)
        if (board[50] == -PAWN && (board[48] == -PAWN || board[48-8] == -PAWN) &&
            (board[49] == -PAWN || board[49-8] == -PAWN))
                i += 40;
    if (wkpos == 62)
        if (board[53] == -PAWN && (board[54] == -PAWN || board[54-8] == -PAWN) &&
            (board[55] == -PAWN || board[55-8] == -PAWN))
                i += 40;
    return(i);
}

/*
 *  prance
 *  a percentage if the
 *  piece on the move
 *  can be driven back
 *  by a smaller piece
 */
int wheur4(void) {
    struct candidate *p1, *p2;
    int ploc, i;

    if (amp[-1].type != NORMAL) return(0);
    ploc = amp[-1].to;
    if (board[ploc] == -PAWN) return(0);
    if (xheur(ploc)) return(0);
    p1 = lmp;
    p2 = p1;
    bagen();
    i = 0;
    while (p2 != lmp) {
        bmove(p2->move);
        p2++;
        i = xheur(ploc);
        bremove();
        if (i)
            break;
    }
    lmp = p1;
    return(i);
}

/*
 *  control
 *  center control
 *      opening
 *      beginning
 *  king control
 *      middle
 *      end
 */
int wheur5(void) {
    int i, j, k;
    int s, n, d, pto = 0;

    if (amp[-1].captured) {
        i = amp[-1].to;
        pto = board[i];
        board[i] = 0;
    }
    i = 64;
    while (i--)
        control[i] = 0;
    if (game < 2) {
        i = 64;
        while (i--)
            control[i] += center[i];
    }
    if (mantom) {
        if ((flag&03) == 0)
            srnd(wkpos);
    } else {
        if ((flag&030) == 0)
            srnd(bkpos);
    }
    i = 64;
    s = 0;
    while (i--) {
        n = control[i]*100;
        attack(i);
        j = 0;
        while ((k = attacv[j++])) {
            d = PVAL(k);
            if (d < 0)
                s -= n/(-d);
            else
                s += n/d;
        }
    }
    if (amp[-1].captured)
        board[amp[-1].to] = pto;
    return(-s);
}

/*
 * mate threat
 * minus for captures
 */
int wheur6(void) {
    int i;

    i = 0;
    (amp++)->type = BOTTOM;
    if (wattack(bkpos))
        if (mate(2, 0))
            i += 15;
    amp--;
    return(i);
}

// * * * bheur.c * * *

/*
 *  mobility
 *  1 for each potential move
 */
int bheur1(void) {
    return(-wheur1());
}

/*
 *  opening 'goodies'
 *  10 for each minor piece out
 *  -10 for blocking kq pawns
 */
int bheur2(void) {
    int i, mt;

    i = 0;
    if (game > 2) return(i);
    mt = amp[-1].type;
    if (mt == CASTLE_K || mt == CASTLE_Q) i += 30;
    if (mt == KING_MOVE) i -= 20;
    i += 9*((board[1] != KNIGHT)+
        (board[6] != KNIGHT));
    i += 8*((board[2] != BISHOP)+
        (board[5] != BISHOP));

    /*
     * -10 for blocked central pawns
     */
    if (board[11] == PAWN && board[11+8] != 0) i -= 10;
    if (board[12] == PAWN && board[12+8] != 0) i -= 10;
    return(i);
}

/*
 *  ability to castle
 *  22 for both flags
 *  20 for one flag
 */
int bheur3(void) {
    int i;

    i = 0;
    /*
     * queenside ability
     */
    if (flag&020 && board[8] == PAWN && board[9] == PAWN && board[10] == PAWN)
        i += 20;
    /*
     *  kingside ability
     */
    if (flag&010 && board[13] == PAWN && board[14] == PAWN && board[15] == PAWN)
        i += 20;
    /*
     * if both
     */
    if (i == 40)
        i = 22;
    /*
     * if castled,
     * keep pawns in
     */
    if (bkpos == 2)
        if (board[10] == PAWN && (board[8] == PAWN || board[8+8] == PAWN) &&
            (board[9] == PAWN || board[9+8] == PAWN))
                i += 40;
    // The last condition is a bug of the original: should be PAWN
    if (bkpos == 6)
        if (board[13] == PAWN && (board[14] == PAWN || board[14+8] == PAWN) &&
            (board[15] == -PAWN || board[15+8] == -PAWN))
                i += 40;
    return(i);
}

/*
 *  prance
 *  a percentage if the
 *  piece on the move
 *  can be driven back
 *  by a smaller piece
 */
int bheur4(void) {
    struct candidate *p1, *p2;
    int ploc, i;

    if (amp[-1].type != NORMAL) return(0);
    ploc = amp[-1].to;
    if (board[ploc] == PAWN) return(0);
    if (xheur(ploc)) return(0);
    p1 = lmp;
    p2 = p1;
    wagen();
    i = 0;
    while (p2 != lmp) {
        wmove(p2->move);
        p2++;
        i = xheur(ploc);
        wremove();
        if (i)
            break;
    }
    lmp = p1;
    return(-i);
}

/*
 *  control
 *  center control
 *      opening
 *      beginning
 *  king control
 *      middle
 *      end
 */
int bheur5(void) {
    return(-wheur5());
}

/*
 * mate threat
 * bad to capture
 */
int bheur6(void) {
    int i;

    (amp++)->type = BOTTOM;
    i = 0;
    if (battack(wkpos))
        if (mate(2, 0))
            i += 15;
    amp--;
    return(i);
}
// * * * bplay.c, wplay.c * * *

int wplay1(int);

/**
 * Find the best move for Black: top level of the search.
 * Black maximizes the score, White minimizes it.
 * @return Score; the move is in `abmove`
 */
int bplay(void) {
        int v1, v2, ab;
        struct candidate *p1, *p2;

        if(value > ivalue)
                ivalue = value;
        ab = 0;
        v1 = -3000;
        ply = 0;
        p1 = statl();
        if(lmp == p1+1) {
                abmove = p1->move;
                lmp = p1;
                return(ivalue);
        }
        p2 = p1;
        mantom = !mantom;
        while(p2 != lmp) {
                bmove(p2->move);
                if(testf) {
                        mantom = !mantom;
                        bstatic(1);
                        mantom = !mantom;
                }
                if(repetition())
                        v2 = 0;
                else
                        v2 = wplay1(v1);
                if(v2 > v1 && !mate(3, 0)) {
                        ab = p2->move;
                        v1 = v2;
                }
                bremove();
                if(testf) {
                        mantom = !mantom;
                        printf("%6d ", v2);
                        out(p2->move);
                        printf("\n");
                        mantom = !mantom;
                }
                p2++;
        }
        if(ab == 0 && lmp != p1)
                ab = p1->move;
        mantom = !mantom;
        lmp = p1;
        abmove = ab;
        return(v1);
}

int bquies(int ab);

/**
 * Black to move: inner levels of the alpha-beta search.
 * Stops as soon as the score reaches `ab`, which White already has elsewhere.
 */
int bplay1(int ab) {
        int v1, v2;
        struct candidate *p1, *p2;

        if(ply >= depth)
                return(bquies(ab));
        ply++;
        p1 = p2 = lmp;
        bgen();
        _qsort(p1, lmp);
        v1 = -3000;
        while(p2 != lmp) {
                if(intrp)
                        goto out;
                bmove(p2->move);
                if(wattack(bkpos)) {
                        v2 = wplay1(v1);
                        if(v2 > v1)
                                v1 = v2;
                }
                bremove();
                if(v1 >= ab)
                        goto out;
                p2++;
        }
out:
        ply--;
        lmp = p1;
        if(v1 == -3000) {
                v1++;
                if(!check())
                        v1 = 0;
        }
        return(v1);
}

/**
 * White to move, full depth is reached: consider only captures (quiescence search).
 */
int wquies(int ab) {
        struct candidate *p1, *p2, *p3;
        int v1, v2;

        if(ply >= qdepth)
                return(ivalue);
        p1 = p2 = p3 = lmp;
        wgen();
        while(p2 != lmp) {
                v1 = p2->score;
                if(v1 != value && v1 <= ivalue+50) {
                        p3->score = ((PVAL(board[FROM(p2->move)])/100)*256) |
                                (-PVAL(board[TO(p2->move)])/100);
                        p3->move = p2->move;
                        p3++;
                }
                p2++;
        }
        if(p3 == p1) {
                lmp = p1;
                return(value);
        }
        ply++;
        _qsort(p1, p3);
        lmp = p3;
        p2 = p1;
        v1 = value;
        while(p2 != lmp) {
                wmove(p2->move);
                if(battack(wkpos)) {
                        v2 = bquies(v1);
                } else
                        v2 = 3000;
                if(v2 < v1)
                        v1 = v2;
                wremove();
                if(v1 <= ab)
                        goto out;
                p2++;
        }
out:
        ply--;
        lmp = p1;
        return(v1);
}

/**
 * Black to move, full depth is reached: consider only captures (quiescence search).
 */
int bquies(int ab) {
        struct candidate *p1, *p2, *p3;
        int v1, v2;

        if(ply >= qdepth)
                return(ivalue);
        p1 = p2 = p3 = lmp;
        bgen();
        while(p2 != lmp) {
                v1 = -p2->score;
                if(v1 != value && v1 >= ivalue-50) {
                        p3->score = ((-PVAL(board[FROM(p2->move)])/100)*256) |
                                (PVAL(board[TO(p2->move)])/100);
                        p3->move = p2->move;
                        p3++;
                }
                p2++;
        }
        if(p3 == p1) {
                lmp = p1;
                return(value);
        }
        ply++;
        _qsort(p1, p3);
        lmp = p3;
        p2 = p1;
        v1 = value;
        while(p2 != lmp) {
                bmove(p2->move);
                if(wattack(bkpos)) {
                        v2 = wquies(v1);
                } else
                        v2 = -3000;
                if(v2 > v1)
                        v1 = v2;
                bremove();
                if(v1 >= ab)
                        goto out;
                p2++;
        }
out:
        ply--;
        lmp = p1;
        return(v1);
}

/**
 * Find the best move for White: top level of the search.
 * @return Score; the move is in `abmove`
 */
int wplay(void) {
        int v1, v2, ab;
        struct candidate *p1, *p2;

        if(value < ivalue)
                ivalue = value;
        ab = 0;
        v1 = 3000;
        ply = 0;
        p1 = statl();
        if(lmp == p1+1) {
                abmove = p1->move;
                lmp = p1;
                return(ivalue);
        }
        p2 = p1;
        mantom = !mantom;
        while(p2 != lmp) {
                wmove(p2->move);
                if(testf) {
                        mantom = !mantom;
                        wstatic(1);
                        mantom = !mantom;
                }
                if(repetition())
                        v2 = 0; else
                        v2 = bplay1(v1);
                if(v2 < v1 && !mate(3, 0)) {
                        ab = p2->move;
                        v1 = v2;
                }
                wremove();
                if(testf) {
                        mantom = !mantom;
                        printf("%6d ", v2);
                        out(p2->move);
                        printf("\n");
                        mantom = !mantom;
                }
                p2++;
        }
        if(ab == 0 && lmp != p1)
                ab = p1->move;
        mantom = !mantom;
        lmp = p1;
        abmove = ab;
        return(v1);
}

/**
 * White to move: inner levels of the alpha-beta search.
 * Stops as soon as the score reaches `ab`, which Black already has elsewhere.
 */
int wplay1(int ab) {
        int v1, v2;
        struct candidate *p1, *p2;

        if(ply >= depth)
                return(wquies(ab));
        ply++;
        p1 = p2 = lmp;
        wgen();
        _qsort(p1, lmp);
        v1 = 3000;
        while(p2 != lmp) {
                if(intrp)
                        goto out;
                wmove(p2->move);
                if(battack(wkpos)) {
                        v2 = bplay1(v1);
                        if(v2 < v1)
                                v1 = v2;
                }
                wremove();
                if(v1 <= ab)
                        goto out;
                p2++;
        }
out:
        ply--;
        lmp = p1;
        if(v1 == 3000) {
                v1--;
                if(!check())
                        v1 = 0;
        }
        return(v1);
}

// * * * play.c * * *

/**
 * Find the best move for the side to move.
 * @return Score; the move is in `abmove`
 */
int xplay(void) {
    int a;

    stage();
    abmove = 0;
    a = mantom ? bplay(): wplay();
    ivalue = a;
    return a;
}

/**
 * Finish the program if the game is over. Otherwise, generate legal moves.
 * @return Beginning of the list
 */
struct candidate* done(void) {
    struct candidate *p;

    if (repetition() > 3) {
        printf("Draw by repetition\n");
        onhup(0);
    }
    p = lmp;
    mantom ? bagen(): wagen();
    if (p == lmp) {
        if (check()) {
            printf("%s wins\n", mantom ? "White" : "Black");
        } else {
            printf("Stale mate\n");
        }
        onhup(0);
    }
    return(p);
}

/**
 * Parse a square in the algebraic notation, e.g., "e2".
 */
int cooin(void) {
    int a, b;

    a = sbufp[0];
    if(a<'a' || a>'h') return(0);
    b = sbufp[1];
    if(b<'1' || b>'8') return(0);
    sbufp += 2;
    a = (a-'a')+8*('8'-b);
    return(a);
}

/**
 * Parse a move in the algebraic notation, e.g., "e2e4".
 * @return 0 if it is something else
 */
int algin(void) {
    int from, to;

    from = cooin();
    to = cooin();
    if(*sbufp != '\0') return(0);
    return MOVE(from, to);
}

/**
 * Match input to `sbuf`.
 * @return true if `s` matches `sbuf`.
 */
bool match(const char* s) {
    char *p1;
    int c;

    p1 = sbufp;
    while ((c = *s++) != '\0') {
        if (*p1++ != c) {
            return false;
        }
    }
    sbufp = p1;
    return true;
}

// * * * book.c * * *

/**
 * Swap bytes of a 16-bit word.
 */
int booki(int m) {
    return (int16_t)((m&0xFF)<<8 | ((m>>8)&0xFF));
}

/**
 * Read an entry of the book: a move and an offset of the resulting position.
 * List of moves ends with a negative number.
 */
static void bookrd(int* buf) {
    unsigned char b[4];

    buf[0] = -1;        // PORT: truncated book doesn't cause an infinite loop
    buf[1] = 0;
    if (read(bookf, b, 4) == 4) {
        buf[0] = booki(b[0] | b[1]<<8);
        buf[1] = b[2] | b[3]<<8;
    }
}

/**
 * Book move: play the first one.
 */
int bookm(void) {
    int i, buf[2];

    if (!bookp) return(0);
    lseek(bookf, (uint16_t)bookp, SEEK_SET);

    i = 0;
loop:
    bookrd(buf);
    if (*buf >= 0) {
        if (!i)
            i = *buf;
        goto loop;
    }
    if ((abmove = i))
        return(1);
    return(0);
}

/**
 * Make a move in the actual game: print it, and follow it in the book.
 */
void makmov(int m) {
    int buf[2];

    out1(m, IGNORE);
    mantom ? bmove(m) : wmove(m);
    increm();
    if (!bookp) return;
    lseek(bookf, (uint16_t)bookp, SEEK_SET);

loop:
    bookrd(buf);
    if (m == *buf || *buf == 0) {
        bookp = buf[1] & ~1;
        goto l1;
    }
    if (*buf < 0) {
        bookp = 0;
        goto l1;
    }
    goto loop;

l1:
    if (!bookp) {
#ifdef PIO
        putchar('\n');
#else
        putch('\n');
#endif
        return;
    }
}

// * * * savres.c * * *
//
// PORT: words are written as 16-bit little-endian, so that the files are
// interchangeable with the original program.

#define MOVE_WORDS  7       // Size of `struct move` in a file

/**
 * Write `n` words to a file.
 */
static void wrwords(int f, const int* p, int n) {
    unsigned char b[2];

    while (n--) {
        b[0] = *p & 0xFF;
        b[1] = (*p++ >> 8) & 0xFF;
        if (write(f, b, 2) != 2) {
            printf("write error\n");
            return;
        }
    }
}

/**
 * Read `n` words from a file.
 */
static void rdwords(int f, int* p, int n) {
    unsigned char b[2];

    while (n-- && read(f, b, 2) == 2)
        *p++ = (int16_t)(b[0] | b[1]<<8);
}

/**
 * Save the game to chess.out
 */
void save(void) {
    int i;
    int f;
    struct move *p;

    f = creat("chess.out", 0666);
    if (f < 0) {
        printf("cannot create file\n");
        return;
    }
    wrwords(f, clktim, 2);
    wrwords(f, &bookp, 1);
    wrwords(f, &moveno, 1);
    wrwords(f, &game, 1);
    i = 1 + (amp-ambuf-1)*MOVE_WORDS;       // Fence takes one word
    wrwords(f, &i, 1);
    i = mantom;
    wrwords(f, &i, 1);
    wrwords(f, &value, 1);
    wrwords(f, &ivalue, 1);
    wrwords(f, &depth, 1);
    wrwords(f, &flag, 1);
    wrwords(f, &eppos, 1);
    wrwords(f, &bkpos, 1);
    wrwords(f, &wkpos, 1);
    for (int j = 0; j < 64; j++) {
        i = board[j];
        wrwords(f, &i, 1);
    }
    i = ambuf[0].type;
    wrwords(f, &i, 1);
    for (p = ambuf+1; p != amp; p++) {
        int w[MOVE_WORDS] = { p->value, p->flag, p->eppos, p->from, p->to,
                              p->captured, p->type };
        wrwords(f, w, MOVE_WORDS);
    }
    close(f);
}

/**
 * Restore the game from chess.out
 */
void restore(void) {
    int i, n;
    int f;
    struct move *p;

    f = open("chess.out", O_RDONLY);
    if (f < 0) {
        printf("cannot open file\n");
        return;
    }
    rdwords(f, clktim, 2);
    rdwords(f, &bookp, 1);
    bookp &= 0xFFFF;
    rdwords(f, &moveno, 1);
    rdwords(f, &game, 1);
    n = 0;
    rdwords(f, &n, 1);
    // PORT: sanity check
    if (n < 1 || (n-1)%MOVE_WORDS != 0 || (n-1)/MOVE_WORDS > AMBUF_SIZE-AMBUF_SEARCH) {
        printf("bad file\n");
        exit(1);
    }
    amp = ambuf+1 + (n-1)/MOVE_WORDS;
    i = 0;
    rdwords(f, &i, 1);
    mantom = i;
    rdwords(f, &value, 1);
    rdwords(f, &ivalue, 1);
    rdwords(f, &depth, 1);
    rdwords(f, &flag, 1);
    rdwords(f, &eppos, 1);
    rdwords(f, &bkpos, 1);
    rdwords(f, &wkpos, 1);
    for (int j = 0; j < 64; j++) {
        i = 0;
        rdwords(f, &i, 1);
        board[j] = i;
    }
    i = BOTTOM;
    rdwords(f, &i, 1);
    ambuf[0].type = i;
    for (p = ambuf+1; p != amp; p++) {
        int w[MOVE_WORDS] = { 0 };
        rdwords(f, w, MOVE_WORDS);
        *p = (struct move){ w[0], w[1], w[2], w[3], w[4], w[5], w[6] };
    }
    close(f);
}
int manual(void);

/**
 * Let the user make a move.
 */
void move(void) {
    int a;
    struct candidate *p, *p1;

    while (true) {
        lmp = done();
        a = manual();
        p = done();
        p1 = p;
        while (p1 != lmp) {
            if (p1->move == a) {
                lmp = p;
                makmov(a);
                return;
            }
            p1++;
        }
        printf("Illegal move\n");
        lmp = p;
    }
}

/**
 * Main loop: moves of the user and replies of the program.
 * The program moves first if `f` is set.
 */
void play(int f) {
        int t, i;

        lapse();        // Start the clock
        if(f) goto first;
loop:
        intrp = 0;
        move();

first:
        if(manflg)
                goto loop;
        i = mantom;
        t = clktim[i];
        if(!bookm())
        if(!mate(mdepth, 1))
                xplay();
        if(intrp) {
                decrem();
                mantom? bremove(): wremove();
                goto loop;
        }
        if(!abmove) {
                printf("Resign\n");
                onhup(0);
        }
        makmov(abmove);
        i = clktim[i];
        t = i-t;
        // PORT: the original also called times(2) here and ignored the result
        if(i/moveno > 150) {
                if(depth > 1)
                        goto decr;
                goto loop;
        }
        if(depth==3 && t>180)
                goto decr;
        if(depth==1 && t<60)
                goto incr;
        if(game==3 && t<60 && depth==2)
                goto incr;
        goto loop;

incr:
        depth++;
        goto loop;

decr:
        // The original doesn't decrement `depth` here either
        goto loop;
}

// * * * setup.c * * *

/**
 * Read a position from the user: 8 lines, uppercase letters are Black pieces,
 * spaces or digits are empty squares.
 */
void setup(void) {
        signed char bd[64];
        signed char *p, *ip;
        int i, err, nkng, c;
        int wkp = 0, bkp = 0;

        for(p=bd; p<bd+64; )
                *p++ = 0;
        err = 0;
        nkng = 101;
        p = bd;
        for(i=0; i<8; i++) {
                ip = p+8;

        loop:
                switch(c = getch()) {

                case 'K':
                        nkng -= 100;
                        c = KING;
                        bkp = p-bd;
                        break;

                case 'k':
                        nkng--;
                        c = -KING;
                        wkp = p-bd;
                        break;

                case 'P':
                        c = PAWN;
                        break;

                case 'p':
                        c = -PAWN;
                        break;

                case 'N':
                        c = KNIGHT;
                        break;

                case 'n':
                        c = -KNIGHT;
                        break;

                case 'B':
                        c = BISHOP;
                        break;

                case 'b':
                        c = -BISHOP;
                        break;

                case 'R':
                        c = ROOK;
                        break;

                case 'r':
                        c = -ROOK;
                        break;

                case 'Q':
                        c = QUEEN;
                        break;

                case 'q':
                        c = -QUEEN;
                        break;

                case '1':
                case '2':
                case '3':
                case '4':
                case '5':
                case '6':
                case '7':
                case '8':
                        p += c-'0';
                        goto loop;

                case ' ':
                        p++;
                        goto loop;

                case '\n':
                        if(p > ip)
                                err++;
                        p = ip;
                        continue;

                default:
                        err++;
                        if(c <= 0)
                                onhup(0);
                        goto loop;
                }
                if(p < ip)
                        *p++ = c;
                goto loop;
        }
        if(nkng)
                err++;
        if(err) {
                printf("Illegal setup\n");
                return;
        }
        for(i=0; i<64; i++)
                board[i] = bd[i];
        amp = ambuf+1;
        lmp = lmbuf+1;
        eppos = 64;
        bookp = 0;
        mantom = 0;
        moveno = 1;
        wkpos = wkp;
        bkpos = bkp;
        flag = 0;
        if(wkpos == 60) {
                if(board[56] == -ROOK)
                        flag |= 2;
                if(board[63] == -ROOK)
                        flag |= 1;
        }
        if(bkpos == 4) {
                if(board[0] == ROOK)
                        flag |= 020;
                if(board[7] == ROOK)
                        flag |= 010;
        }
        printf("Setup successful\n");
}

// * * * stdin.c * * *

/**
 * Parse a square in the descriptive notation, e.g., "kn3": side (0 - queen's,
 * 1 - king's), rank, and file (0 - rook's, 1 - knight's, 2 - bishop's, 3 - central).
 * Any part can be omitted.
 */
void stdbin(int* as, int* ar, int* af) {
        int c;

loop:
        c = *sbufp++;
        if(c == 'q') {
                *as = 0;
                goto kq;
        }
        if(c == 'k') {
                *as = 1;
        kq:
                stdbin(as, ar, af);
                if(*af < 0)
                        *af = 3;
                return;
        }

        if(c == 'r') {
                *af = 0;
                goto loop;
        }
        if(c == 'n') {
                *af = 1;
                goto loop;
        }
        if(c == 'b') {
                *af = 2;
                goto loop;
        }
        if(c>'0' && c<'9')
                *ar = c-'1'; else
                sbufp--;
}

/**
 * Does the value `v` match `p`? Negative `p` (not specified) matches anything.
 */
bool comp(int p, int v) {
    if (p < 0) return 1;
    return (p == abs(v));
}

/**
 * Does the piece `p` standing at `l` match what the user specified: piece `pp`,
 * side `sp`, rank `rp`, file `fp`?
 */
int pcomp(int p, int l, int pp, int sp, int rp, int fp) {
    int r, f, s;

    f = l%8;
    r = l/8;
    if(!mantom)
        r = 7-r;
    if(f > 3) {
        f = 7-f;
        s = 1;
    } else
        s = 0;

    if (comp(pp, p) && comp(sp, s) && comp(rp, r) && comp(fp, f)) {
        return(1);
    }
    return(0);
}

/**
 * Parse a piece in the descriptive notation, possibly with its square, e.g., "p/k2".
 */
void stdpin(int* ap, int* as, int* ar, int* af) {
    int c;

    c = *sbufp++;
    if(c == 'q') {
        *as = 0;
        stdpin(ap, as, ar, af);
        return;
    }
    if(c == 'k') {
        *as = 1;
        stdpin(ap, as, ar, af);
        return;
    }
    if(c == 'p') {
        *ap = PAWN;
        if(*as >= 0)
            *af = 3;
        goto loc;
    }
    if(c == 'n') {
        *ap = KNIGHT;
        goto pie;
    }
    if(c == 'b') {
        *ap = BISHOP;
        goto pie;
    }
    if(c == 'r') {
        *ap = ROOK;
        goto pie;
    }
    sbufp--;
    goto loc;

pie:
    if(*sbufp == 'p') {
        *af = (*ap-1)%3;
        *ap = PAWN;
        sbufp++;
    }

loc:
    if(*ap<0 && *as>=0) {
        *ap = *as+QUEEN;
        *as = -1;
    }
    if(*sbufp == '/') {
        sbufp++;
        stdbin(as, ar, af);
    }
}

/**
 * Parse a move in the descriptive notation, e.g., "p/k2-k4" or "nxp".
 * Original name: stdin()
 * @return Move, 0 if it is something else, -1 if it is impossible or ambiguous
 */
int _stdin(void) {
        int piece1, piece2, side1, side2, rnk1, rnk2, file1, file2;
        int ckf, c, m, to, amb, piece;
        struct candidate *p1, *p2;

        piece1 = piece2 = side1 = side2 = -1;
        rnk1 = rnk2 = file1 = file2  = -1;
        ckf = 0;
        if(match("o-o-o")||match("ooo")) {
                piece1 = KING;
                file1 = 3;
                side1 = 1;
                file2 = 2;
                side2 = 0;
                goto search;
        }
        if(match("o-o")||match("oo")) {
                piece1 = KING;
                file1 = 3;
                file2 = 1;
                goto search;
        }
        stdpin(&piece1, &side1, &rnk1, &file1);
        c = *sbufp++;
        if(c=='*' || c=='x')
                stdpin(&piece2, &side2, &rnk2, &file2); else
        if(c == '-')
                stdbin(&side2, &rnk2, &file2); else
                sbufp--;

search:
        c = *sbufp++;
        if(c == '+') {
                ckf = 1;
                c = *sbufp++;
        }
        if(c != '\0')
                return(0);

        p1 = p2 = lmp;
        mantom? bagen(): wagen();
        m = -1;
        amb = 0;
        while(p1 != lmp) {
                piece = board[FROM(p1->move)];
                mantom? bmove(p1->move): wmove(p1->move);
                to = amp[-1].to;
                if(pcomp(piece, amp[-1].from,
                        piece1, side1, rnk1, file1))
                if(pcomp(amp[-1].captured, to,
                        piece2, side2, rnk2, file2))
                if(comp(ckf, check())) {
                        if(m >= 0) {
                                if(!amb) {
                                        printf("ambiguous\n");
                                        amb = 1;
                                }
                        }
                        m = p1->move;
                }
                p1++;
                mantom? bremove(): wremove();
        }
        lmp = p2;
        if(amb) return(-1);
        return(m);
}

// * * * play.c * * *

/**
 * Execute commands of the user until a move is entered.
 * @return The move
 */
int manual(void) {
    int a;
    struct move *p;

    while (true) {
        intrp = 0;
        stage();
        rline();
        sbufp = sbuf;
        if (match("save")) {
                save();
                continue;
        }
        if (match("test")) {
                testf = !testf;
                continue;
        }
        if (match("remove")) {
                if(amp[-1].type != BOTTOM) {
                        decrem();
                        mantom? bremove(): wremove();
                }
                if(amp[-1].type != BOTTOM) {
                        decrem();
                        mantom? bremove(): wremove();
                }
                continue;
        }
        if (match("exit"))
                exit(0);
        if (match("manual")) {
                manflg = !manflg;
                continue;
        }
        if (match("resign"))
                onhup(0);
        if (moveno == 1 && mantom == 0) {
                if (match("first"))
                        play(1);
                if (match("alg")) {
                        mfmt = 1;
                        continue;
                }
                if (match("restore")) {
                        restore();
                        continue;
                }
        }
        if (match("clock")) {
                clktim[mantom] += lapse();
                show_clock_time("white", clktim[0]);
                show_clock_time("black", clktim[1]);
                continue;
        }
        if (match("score")) {
                score();
                continue;
        }
        if (match("setup")) {
                setup();
                continue;
        }
        if (match("hint")) {
                a = xplay();
                out(abmove);
                printf(" %d\n", a);
                continue;
        }
        if (match("repeat")) {
                if(amp[-1].type != BOTTOM) {
                        p = amp;
                        mantom? wremove(): bremove();
                        decrem();
                        posit(out1, p, IGNORE);
                }
                continue;
        }
        if (*sbufp == '\0') {
                pboard();
                continue;
        }
        if ((a = algin()) != 0) {
                mfmt = 1;
                return(a);
        }
        if ((a = _stdin()) != 0) {
                mfmt = 0;
                return(a);
        }
        printf("eh?\n");
    }
}

/**
 * Quit the program.
 */
void term(void) {
    exit(0);
}

// * * * init.c * * *

int main(void) {
    const char *name;
    unsigned char buf[2];

    setbuf(stdout, NULL);   // PORT: same as the original on a terminal
    printf("Chess\n");
    itinit();
    lmp = lmbuf;
    amp = ambuf;
    (amp++)->type = BOTTOM;
    (lmp++)->score = -1;    /* fence */
    // PORT: location of the book can be changed. Empty string: no book.
    name = getenv("CHESS_BOOK");
    bookf = open(name ? name : BOOK, O_RDONLY);
    if (bookf > 0 && read(bookf, buf, 2) == 2)
        bookp = buf[0] | buf[1]<<8;
    for (int i = 64; i--;) {
            dir[i] = (edge[i/8]<<6) | edge[i%8];
    }
    play(0);
    return 0;
}
