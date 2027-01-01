// UCI interface for Ken Thompson's Unix chess
//
// UCI is the protocol spoken by modern graphical chess programs. This file lets
// them use the port in chess.c as an engine. It isn't a translation: nothing
// like this existed in the original. The code of chess.c is included without
// any changes, and only its command loop (`play`, `move`, `manual`) is replaced.
//
// Differences between the protocol and the program:
//  - En passant: Thompson moves the pawn sideways, onto the captured pawn
//    (e5d5), and UCI uses the destination square (e5d6).
//  - Promotion: the program knows only queens. If the opponent chooses another
//    piece, it's put on the board, and the earlier moves are forgotten.
//  - Time: the program doesn't manage its time, so the limits sent by the
//    graphical program are ignored.
//  - Forced mate: if the mate announced earlier disappears, the original starts
//    playing for the wrong side. Here the side is corrected.

#define main original_main
#include "chess.c"
#undef main

#include <string.h>

#define MAX_LINE    32768
#define MAX_MOVES   (AMBUF_SIZE - AMBUF_SEARCH - 1)

static FILE *uci;               // Output for the graphical program
static char line[MAX_LINE];
static int  book_start;         // Offset of the initial position in the book

// The position on the board: where it started, and the moves made since then
static char cur_start[256];
static char cur_moves[MAX_MOVES][6];
static int  cur_count;

/**
 * Forget the moves which can be taken back.
 */
static void forget(void) {
    amp = ambuf + 1;
    lmp = lmbuf + 1;
}

/**
 * Set up a position in the FEN notation.
 */
static bool set_fen(const char *fen) {
    static const char pieces[] = "PNBRQK";
    char placement[100], side[2], castling[5], ep[3];
    int fullmove = 1, sq = 0, wk = -1, bk = -1;
    int8_t bd[64] = { 0 };

    if (sscanf(fen, "%99s %1s %4s %2s %*d %d", placement, side, castling, ep, &fullmove) < 4)
        return false;
    for (const char *s = placement; *s; s++) {
        if (*s == '/')
            continue;
        if (*s >= '1' && *s <= '8') {
            sq += *s - '0';
            continue;
        }
        bool white = *s >= 'A' && *s <= 'Z';
        const char *p = strchr(pieces, white ? *s : *s - 'a' + 'A');
        if (!p || sq >= 64)
            return false;
        int piece = (int)(p - pieces) + 1;
        if (piece == KING)
            *(white ? &wk : &bk) = sq;
        bd[sq++] = (int8_t)(white ? -piece : piece);
    }
    if (sq != 64 || wk < 0 || bk < 0)
        return false;

    memcpy(board, bd, sizeof(bd));
    forget();
    wkpos = wk;
    bkpos = bk;
    mantom = side[0] == 'b';
    moveno = fullmove > 0 ? fullmove : 1;
    flag = (strchr(castling, 'K') ? 01 : 0) | (strchr(castling, 'Q') ? 02 : 0)
         | (strchr(castling, 'k') ? 010 : 0) | (strchr(castling, 'q') ? 020 : 0);
    eppos = ep[0] == '-' ? 64 : ep[0]-'a' + 8*('8'-ep[1]);
    bookp = 0;
    return true;
}

/**
 * Translate a UCI move. Returns 0 if it's illegal.
 */
static int parse_move(const char *s) {
    struct candidate *p = lmp, *p1;
    int from, to, m;

    if (strlen(s) < 4)
        return 0;
    from = s[0]-'a' + 8*('8'-s[1]);
    to = s[2]-'a' + 8*('8'-s[3]);
    if (from < 0 || from > 63 || to < 0 || to > 63)
        return 0;
    if (abs(board[from]) == PAWN && from%8 != to%8 && !board[to])
        to = from/8*8 + to%8;       // En passant
    m = MOVE(from, to);

    mantom ? bagen() : wagen();
    for (p1 = p; p1 != lmp && p1->move != m; p1++)
        ;
    if (p1 == lmp)
        m = 0;
    lmp = p;
    return m;
}

/**
 * Translate a move of the program to UCI. Has to be called before it's made.
 */
static void format_move(int m, char *s) {
    int from = FROM(m), to = TO(m);
    bool pawn = abs(board[from]) == PAWN;

    if (pawn && from/8 == to/8)
        to += mantom ? 8 : -8;      // En passant
    sprintf(s, "%c%c%c%c%s", 'a' + from%8, '8' - from/8, 'a' + to%8, '8' - to/8,
            pawn && (to < 8 || to > 55) ? "q" : "");
}

/**
 * Make a move on the board.
 */
static void make(int m, const char *name) {
    bool black = mantom;
    const char *p;

    makmov(m);
    if (name[4] && (p = strchr("pnbrq", name[4])) && *p != 'q') {
        int piece = (int)(p - "pnbrq") + 1;
        board[TO(m)] = (int8_t)(black ? piece : -piece);
        forget();
    }
    strcpy(cur_moves[cur_count++], name);
}

/**
 * Command "position". If the new position continues the current one, only the
 * missing moves are made, so the program remembers the expected score and the
 * depth of the search between moves, like the original.
 */
static void position(char *args) {
    char *moves = strstr(args, "moves"), *s;
    int n = 0;

    if (moves) {
        *moves = '\0';
        moves += strlen("moves");
    }
    while (*args && args[strlen(args)-1] == ' ')
        args[strlen(args)-1] = '\0';

    char copy[MAX_LINE];
    strcpy(copy, moves ? moves : "");
    bool same = !strcmp(args, cur_start);
    for (s = strtok(copy, " "); s && same && n < cur_count; s = strtok(NULL, " "))
        same = !strcmp(s, cur_moves[n++]);
    same = same && n == cur_count;

    if (!same) {
        const char *fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
        bool start = strncmp(args, "fen ", 4) != 0;

        cur_start[0] = '\0';
        cur_count = 0;
        if (!set_fen(start ? fen : args + 4)) {
            fprintf(uci, "info string bad position\n");
            return;
        }
        if (start)
            bookp = book_start;
        snprintf(cur_start, sizeof(cur_start), "%s", args);
        depth = 2;
        matflg = 0;
    }

    n = 0;
    for (s = moves ? strtok(moves, " ") : NULL; s; s = strtok(NULL, " ")) {
        if (n++ < cur_count)
            continue;
        stage();
        int m = strlen(s) < sizeof(cur_moves[0]) && cur_count < MAX_MOVES ? parse_move(s) : 0;
        if (!m) {
            fprintf(uci, "info string illegal move %s\n", s);
            return;
        }
        make(m, s);
    }
    if (!same) {
        stage();
        ivalue = value;
    }
}

/**
 * In the analysis mode, the answer has to wait until it's asked for.
 */
static void wait_for_stop(void) {
    while (fgets(line, sizeof(line), stdin) && strncmp(line, "stop", 4)) {
        if (!strncmp(line, "isready", 7))
            fprintf(uci, "readyok\n");
        if (!strncmp(line, "quit", 4))
            exit(0);
    }
}

/**
 * Command "go": choose a move in the same way as `play`.
 */
static void go(bool infinite) {
    struct candidate *p = lmp;
    bool me = mantom, legal;
    char name[6];
    int t;

    mantom ? bagen() : wagen();
    legal = lmp != p;
    lmp = p;
    if (!legal || cur_count >= MAX_MOVES) {
        fprintf(uci, "bestmove 0000\n");
        return;
    }

    lapse();
    t = clktim[me];
    if (bookm()) {
        fprintf(uci, "info string book\n");
    } else if (mate(mdepth, 1)) {
        fprintf(uci, "info string forced mate\n");
    } else {
        mantom = me;            // `mate` may leave it changed
        int score = xplay();
        format_move(abmove, name);
        fprintf(uci, "info depth %d score cp %d pv %s\n", depth + 1, me ? score : -score, name);
    }
    format_move(abmove, name);
    make(abmove, name);
    if (infinite)
        wait_for_stop();
    fprintf(uci, "bestmove %s\n", name);

    // Adjust the depth like `play`
    t = clktim[me] - t;
    if (clktim[me]/moveno <= 150 && t < 60 && (depth == 1 || (game == 3 && depth == 2)))
        depth++;
}

int main(void) {
    unsigned char buf[2];
    const char *name = getenv("CHESS_BOOK");

    // Messages of the original program would confuse the graphical one
    uci = fdopen(dup(STDOUT_FILENO), "w");
    if (!uci || !freopen("/dev/null", "w", stdout))
        return 1;
    setbuf(uci, NULL);
    signal(SIGINT, SIG_IGN);

    (ambuf[0]).type = BOTTOM;
    lmbuf[0].score = -1;
    mfmt = 1;
    bookf = open(name ? name : BOOK, O_RDONLY);
    if (bookf > 0 && read(bookf, buf, 2) == 2)
        book_start = buf[0] | buf[1]<<8;
    for (int i = 64; i--;)
        dir[i] = (edge[i/8]<<6) | edge[i%8];
    position(strcpy(line, "startpos"));

    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!strcmp(line, "uci")) {
            fprintf(uci, "id name Unix chess (V7)\nid author Ken Thompson\nuciok\n");
        } else if (!strcmp(line, "isready")) {
            fprintf(uci, "readyok\n");
        } else if (!strcmp(line, "ucinewgame")) {
            cur_start[0] = '\0';
            position(strcpy(line, "startpos"));
        } else if (!strncmp(line, "position ", 9)) {
            position(line + 9);
        } else if (!strncmp(line, "go", 2)) {
            go(strstr(line, "infinite") != NULL);
        } else if (!strcmp(line, "quit")) {
            break;
        }
    }
    return 0;
}
