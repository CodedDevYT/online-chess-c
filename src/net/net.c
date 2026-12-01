#include "net.h"

#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

ChessError net_listen(int port, int *out_fd)
{
    if (!out_fd) return CHESS_ERR_NULL;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return CHESS_ERR_NET;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((unsigned short)port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0 || listen(fd, 16) < 0) {
        close(fd);
        return CHESS_ERR_NET;
    }
    *out_fd = fd;
    return CHESS_OK;
}

ChessError net_connect(const char *host, int port, int *out_fd)
{
    if (!host || !out_fd) return CHESS_ERR_NULL;
    char port_str[16];
    snprintf(port_str, sizeof port_str, "%d", port);
    struct addrinfo hints = {0}, *res;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port_str, &hints, &res) != 0) return CHESS_ERR_NET;

    int fd = -1;
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd >= 0 && connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        if (fd >= 0) close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) return CHESS_ERR_NET;
    *out_fd = fd;
    return CHESS_OK;
}

void net_reader_init(LineReader *r, int fd)
{
    r->fd = fd;
    r->len = 0;
    r->overflow = 0;
}

int net_has_line(const LineReader *r) { return memchr(r->buf, '\n', r->len) != NULL; }

ChessError net_read_line(LineReader *r, char out[MAX_LINE])
{
    if (!r || !out) return CHESS_ERR_NULL;
    for (;;) {
        char *nl = memchr(r->buf, '\n', r->len);
        if (nl) {
            size_t line_len = (size_t)(nl - r->buf);
            int was_overflow = r->overflow;
            if (!was_overflow) {
                size_t n = line_len;
                memcpy(out, r->buf, n);
                if (n > 0 && out[n - 1] == '\r') n--;
                out[n] = '\0';
            }
            r->len -= line_len + 1;
            memmove(r->buf, nl + 1, r->len);
            r->overflow = 0;
            return was_overflow ? CHESS_ERR_LINE_TOO_LONG : CHESS_OK;
        }
        if (r->len == MAX_LINE) { /* full buffer, no newline: drop it and skip to the next '\n' */
            r->overflow = 1;
            r->len = 0;
        }
        ssize_t got = read(r->fd, r->buf + r->len, MAX_LINE - r->len);
        if (got <= 0) return CHESS_ERR_CLOSED;
        r->len += (size_t)got;
    }
}

ChessError net_send_line(int fd, const char *line)
{
    if (!line) return CHESS_ERR_NULL;
    char buf[MAX_LINE + 1];
    int n = snprintf(buf, sizeof buf, "%s\n", line);
    if (n < 0 || n >= (int)sizeof buf) return CHESS_ERR_LINE_TOO_LONG;
    for (int sent = 0; sent < n;) {
        ssize_t w = write(fd, buf + sent, (size_t)(n - sent));
        if (w <= 0) return CHESS_ERR_CLOSED;
        sent += (int)w;
    }
    return CHESS_OK;
}

/* Two letters+digits -> square, e.g. "e7". */
static int parse_square(const char *text, ChessSquare *out)
{
    return chess_square_from_algebraic(out, text) == 2;
}

ChessError net_parse_move(const ChessPosition *p, const char *text, ChessMove *out)
{
    if (!p || !text || !out) return CHESS_ERR_NULL;
    size_t len = strlen(text);
    ChessSquare from, to;
    if ((len != 4 && len != 5) || !parse_square(text, &from) || !parse_square(text + 2, &to))
        return CHESS_ERR_BAD_MOVE;

    ChessPieceType promo = CHESS_PIECE_TYPE_NONE;
    if (len == 5) {
        const char *hit = strchr("nbrq", text[4]);
        if (!hit) return CHESS_ERR_BAD_MOVE;
        promo = (ChessPieceType)(CHESS_PIECE_TYPE_KNIGHT + (hit - "nbrq"));
    }

    /* Legal = in the library's list of legal moves. */
    ChessMoves moves = chess_moves_generate(p);
    for (size_t i = 0; i < moves.count; i++) {
        if (moves.moves[i].from == from && moves.moves[i].to == to && moves.moves[i].promotion_type == promo) {
            *out = moves.moves[i];
            return CHESS_OK;
        }
    }
    return CHESS_ERR_ILLEGAL_MOVE;
}

void net_format_move(ChessMove m, char out[6])
{
    chess_square_to_algebraic(m.from, out, 3);
    chess_square_to_algebraic(m.to, out + 2, 3);
    out[4] = m.promotion_type == CHESS_PIECE_TYPE_NONE ? '\0' : "pnbrqk"[m.promotion_type];
    out[5] = '\0';
}

ChessError net_parse_state(const char *line, ChessPosition *p, int *my_turn, ChessSquare *last_from,
                           ChessSquare *last_to)
{
    if (!line || !p || !my_turn || !last_from || !last_to) return CHESS_ERR_NULL;
    if (strncmp(line, "STATE ", 6) != 0) return CHESS_ERR_BAD_FEN;

    char copy[MAX_LINE];
    snprintf(copy, sizeof copy, "%s", line + 6);
    char *move = strrchr(copy, ' '); /* last word: the move */
    if (!move) return CHESS_ERR_BAD_FEN;
    *move++ = '\0';
    char *turn = strrchr(copy, ' '); /* word before it: whose turn */
    if (!turn) return CHESS_ERR_BAD_FEN;
    *turn++ = '\0';

    if (strcmp(turn, "YOUR_TURN") != 0 && strcmp(turn, "THEIR_TURN") != 0) return CHESS_ERR_BAD_FEN;
    if (chess_position_from_fen(p, copy) == 0) return CHESS_ERR_BAD_FEN;
    *my_turn = strcmp(turn, "YOUR_TURN") == 0;
    *last_from = *last_to = CHESS_SQUARE_NONE;
    if (strlen(move) >= 4 && (!parse_square(move, last_from) || !parse_square(move + 2, last_to)))
        *last_from = *last_to = CHESS_SQUARE_NONE;
    return CHESS_OK;
}
