/* Chess server: pairs players in arrival order and runs each game in its own thread.
 * The server holds the real board and checks every move. Usage: chess_server [port] */
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "net.h"

#define DEFAULT_PORT 5555

static const char *COLOR_NAME[2] = {"WHITE", "BLACK"};

static pthread_mutex_t count_lock = PTHREAD_MUTEX_INITIALIZER;
static int active_games = 0; /* shared by all game threads */

typedef struct {
    int fd[2]; /* indexed by ChessColor: fd[CHESS_COLOR_WHITE], fd[CHESS_COLOR_BLACK] */
} Game;

static void change_game_count(int delta)
{
    pthread_mutex_lock(&count_lock);
    active_games += delta;
    printf("active games: %d\n", active_games);
    fflush(stdout);
    pthread_mutex_unlock(&count_lock);
}

static void send_state(const Game *g, const ChessPosition *p, const char *last)
{
    char fen[FEN_MAX], line[MAX_LINE];
    chess_position_to_fen(p, fen, sizeof fen);
    for (int i = 0; i < 2; i++) {
        snprintf(line, sizeof line, "STATE %s %s %s", fen, i == (int)p->side_to_move ? "YOUR_TURN" : "THEIR_TURN",
                 last);
        net_send_line(g->fd[i], line);
    }
}

static void send_both(const Game *g, const char *line)
{
    net_send_line(g->fd[0], line);
    net_send_line(g->fd[1], line);
}

/* Wait until one player has a line (or disconnected) and return which one. */
static int wait_for_player(LineReader rd[2])
{
    for (int i = 0; i < 2; i++)
        if (net_has_line(&rd[i])) return i;
    struct pollfd p[2] = {{rd[0].fd, POLLIN, 0}, {rd[1].fd, POLLIN, 0}};
    poll(p, 2, -1);
    return p[0].revents ? 0 : 1;
}

static void *game_thread(void *arg)
{
    Game g = *(Game *)arg;
    free(arg);
    change_game_count(+1);

    ChessPosition pos = chess_position_new(); /* the starting position */
    LineReader rd[2];
    net_reader_init(&rd[0], g.fd[0]);
    net_reader_init(&rd[1], g.fd[1]);

    net_send_line(g.fd[CHESS_COLOR_WHITE], "START WHITE");
    net_send_line(g.fd[CHESS_COLOR_BLACK], "START BLACK");
    send_state(&g, &pos, "-");

    char line[MAX_LINE], end[MAX_LINE];
    for (;;) {
        /* ponytail: a client that sends half a line stalls its own game; add per-game timeouts if that matters. */
        int who = wait_for_player(rd);
        ChessError e = net_read_line(&rd[who], line);
        if (e == CHESS_ERR_CLOSED) {
            snprintf(end, sizeof end, "END DISCONNECT %s", COLOR_NAME[!who]);
            break;
        }
        if (e == CHESS_ERR_LINE_TOO_LONG) {
            net_send_line(g.fd[who], "ERROR BAD_COMMAND");
            continue;
        }

        if (strcmp(line, "RESIGN") == 0) {
            snprintf(end, sizeof end, "END RESIGN %s", COLOR_NAME[!who]);
            break;
        }
        if (strncmp(line, "MOVE ", 5) != 0) {
            net_send_line(g.fd[who], "ERROR BAD_COMMAND");
            continue;
        }
        if (who != (int)pos.side_to_move) {
            net_send_line(g.fd[who], "ERROR NOT_YOUR_TURN");
            continue;
        }
        ChessMove m;
        if (net_parse_move(&pos, line + 5, &m) != CHESS_OK || !chess_move_do(&pos, m)) {
            net_send_line(g.fd[who], "ERROR ILLEGAL_MOVE");
            continue;
        }

        char text[6];
        net_format_move(m, text);
        send_state(&g, &pos, text);

        if (chess_position_is_checkmate(&pos)) {
            snprintf(end, sizeof end, "END CHECKMATE %s", COLOR_NAME[who]);
            break;
        }
        if (chess_position_is_stalemate(&pos)) {
            snprintf(end, sizeof end, "END STALEMATE");
            break;
        }
    }

    send_both(&g, end); /* fails silently for a player who already left */
    close(g.fd[0]);
    close(g.fd[1]);
    chess_position_drop(&pos);
    change_game_count(-1);
    return NULL;
}

/* Has a waiting player hung up? (readable with 0 bytes = closed) */
static int is_gone(int fd)
{
    struct pollfd p = {fd, POLLIN, 0};
    char c;
    return poll(&p, 1, 0) > 0 && recv(fd, &c, 1, MSG_PEEK) <= 0;
}

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : DEFAULT_PORT;
    signal(SIGPIPE, SIG_IGN); /* writing to a closed socket returns an error instead of killing us */

    int listen_fd;
    if (net_listen(port, &listen_fd) != CHESS_OK) {
        perror("listen");
        return 1;
    }
    printf("chess server listening on port %d\n", port);
    fflush(stdout);

    int waiting_fd = -1; /* only touched by this thread, so no lock */
    for (;;) {
        int fd = accept(listen_fd, NULL, NULL);
        if (fd < 0) continue;

        if (waiting_fd >= 0 && is_gone(waiting_fd)) {
            close(waiting_fd);
            waiting_fd = -1;
        }
        if (waiting_fd < 0) {
            waiting_fd = fd;
            continue;
        }

        Game *g = malloc(sizeof *g);
        if (!g) {
            close(fd);
            continue;
        }
        g->fd[CHESS_COLOR_WHITE] = waiting_fd;
        g->fd[CHESS_COLOR_BLACK] = fd;
        waiting_fd = -1;

        pthread_t t;
        if (pthread_create(&t, NULL, game_thread, g) != 0) {
            close(g->fd[0]);
            close(g->fd[1]);
            free(g);
            continue;
        }
        pthread_detach(t);
    }
}
