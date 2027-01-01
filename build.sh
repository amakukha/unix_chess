#!/bin/bash
# Builds the chess program. Opening book is looked up at the path given here;
# environment variable CHESS_BOOK overrides it at run time.

set -o nounset && set -o errexit

cd "$(dirname "$0")"
book="${BOOK:-$PWD/orig/book}"
flags="-std=c99 ${CFLAGS:--O2 -Wall -Wextra}"

${CC:-cc} $flags -DBOOK="\"$book\"" -o chess src/chess.c

# The same engine with the alternative user interface from pio.c
${CC:-cc} $flags -DPIO -DBOOK="\"$book\"" -o chess-pio src/chess.c

# The same engine for graphical chess programs, see src/uci.c
${CC:-cc} $flags -DBOOK="\"$book\"" -o chess-uci src/uci.c
