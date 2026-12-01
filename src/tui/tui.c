/* Minimal text client for debugging and scripted tests.
 * Usage: chess_tui [host] [port]. Type "MOVE e2e4" or "RESIGN". */
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "net.h"

/* Uppercase = white, lowercase = black, '.' = empty. Own side at the bottom. */
static void print_board(const ChessPosition *pos, ChessColor me)
{
    for (int i = 0; i < 8; i++) {
        int r = me == CHESS_COLOR_WHITE ? 7 - i : i;
        printf("%d ", r + 1);
        for (int j = 0; j < 8; j++) {
            int f = me == CHESS_COLOR_WHITE ? j : 7 - j;
            ChessPiece p = chess_position_piece_at_square(pos, chess_square_new((ChessFile)f, (ChessRank)r));
            char c = '.';
            if (p != CHESS_PIECE_NONE) {
                c = "PNBRQK"[chess_piece_type(p)];
                if (chess_piece_color(p) == CHESS_COLOR_BLACK) c = (char)(c - 'A' + 'a');
            }
            printf(" %c", c);
        }
        printf("\n");
    }
    printf("  %s\n", me == CHESS_COLOR_WHITE ? " a b c d e f g h" : " h g f e d c b a");
}

int main(int argc, char **argv)
{
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? atoi(argv[2]) : 5555;
    signal(SIGPIPE, SIG_IGN);

    int fd;
    if (net_connect(host, port, &fd) != CHESS_OK) {
        fprintf(stderr, "could not connect to %s:%d\n", host, port);
        return 1;
    }
    printf("connected, waiting for an opponent...\n");
    fflush(stdout);

    LineReader server, input;
    net_reader_init(&server, fd);
    net_reader_init(&input, STDIN_FILENO);
    int stdin_open = 1;
    ChessColor me = CHESS_COLOR_WHITE;
    ChessPosition pos = chess_position_new();
    char line[MAX_LINE];

    for (;;) {
        struct pollfd p[2] = {{fd, POLLIN, 0}, {STDIN_FILENO, POLLIN, 0}};
        if (!net_has_line(&server) && !net_has_line(&input)) poll(p, stdin_open ? 2 : 1, -1);

        if (p[0].revents || net_has_line(&server)) {
            ChessError e = net_read_line(&server, line);
            if (e == CHESS_ERR_CLOSED) break;
            if (e != CHESS_OK) continue;
            printf("< %s\n", line);

            ChessSquare last_from, last_to;
            int my_turn;
            if (strcmp(line, "START BLACK") == 0) me = CHESS_COLOR_BLACK;
            if (net_parse_state(line, &pos, &my_turn, &last_from, &last_to) == CHESS_OK) {
                print_board(&pos, me);
                printf(my_turn ? "your move\n" : "waiting for opponent\n");
            }
            fflush(stdout);
            if (strncmp(line, "END ", 4) == 0) break;
        }

        if (stdin_open && (p[1].revents || net_has_line(&input))) {
            ChessError e = net_read_line(&input, line);
            if (e == CHESS_ERR_CLOSED) stdin_open = 0;
            else if (e == CHESS_OK) net_send_line(fd, line);
        }
    }
    close(fd);
    chess_position_drop(&pos);
    return 0;
}
