/* Small TCP helpers, a line reader, and the text protocol's message parsing.
 * Chess rules come from the chess library (github.com/TarekSaeed0/chess). */
#ifndef NET_H
#define NET_H

#include <chess.h>
#include <stddef.h>

#define MAX_LINE 256 /* longest line accepted from the network, including '\n' */
#define FEN_MAX 100
#define START_FEN "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"

typedef enum {
    CHESS_OK = 0,
    CHESS_ERR_NULL,
    CHESS_ERR_BAD_FEN,
    CHESS_ERR_BAD_MOVE,     /* text is not a move like e2e4 / e7e8q */
    CHESS_ERR_ILLEGAL_MOVE, /* well formed, but not legal here */
    CHESS_ERR_LINE_TOO_LONG,
    CHESS_ERR_CLOSED,
    CHESS_ERR_NET
} ChessError;

typedef struct {
    int fd;
    char buf[MAX_LINE];
    size_t len;
    int overflow; /* currently skipping the rest of a too-long line */
} LineReader;

ChessError net_listen(int port, int *out_fd);
ChessError net_connect(const char *host, int port, int *out_fd);

void net_reader_init(LineReader *r, int fd);
/* Reads one line (without '\n' or '\r') into out. Blocks on the socket.
 * CHESS_ERR_LINE_TOO_LONG: a line was too long and was dropped; the reader is still usable.
 * CHESS_ERR_CLOSED: the peer disconnected. */
ChessError net_read_line(LineReader *r, char out[MAX_LINE]);
/* Returns 1 if a full line is already buffered, so poll() would not report it. */
int net_has_line(const LineReader *r);

ChessError net_send_line(int fd, const char *line); /* appends '\n' */

/* "e7e8q" -> the matching legal move in this position. Only moves the library generated are
 * returned, so untrusted text never reaches the library's own (assert-checked) functions. */
ChessError net_parse_move(const ChessPosition *p, const char *text, ChessMove *out);
void net_format_move(ChessMove m, char out[6]);

/* Parses "STATE <fen> YOUR_TURN|THEIR_TURN <move|->" into an existing position.
 * last_from/last_to are CHESS_SQUARE_NONE when the move is "-". */
ChessError net_parse_state(const char *line, ChessPosition *p, int *my_turn, ChessSquare *last_from,
                           ChessSquare *last_to);

#endif
