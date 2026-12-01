/* SDL2 chess client. Usage: chess_gui [host] [port]
 * A network thread turns each server line into an SDL event; everything else
 * (state, drawing, input) happens on the main thread, so no locks are needed. */
#include <SDL.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

#include "net.h"

#ifndef ASSET_DIR
#define ASSET_DIR "assets"
#endif

#define SQ_PX 80
#define BOARD_PX (SQ_PX * 8)
#define BAR_H 48
#define STATUS_W 500
#define RESIGN_X STATUS_W

/* X-macro: one list gives both the enum and the image file names. */
#define STATUS_LIST(X)                                                                                                \
    X(WAITING, "waiting") X(YOUR_TURN, "your_turn") X(YOUR_TURN_CHECK, "your_turn_check")                           \
    X(THEIR_TURN, "their_turn") X(WIN_CHECKMATE, "win_checkmate") X(LOSE_CHECKMATE, "lose_checkmate")               \
    X(WIN_RESIGN, "win_resign") X(LOSE_RESIGN, "lose_resign") X(WIN_DISCONNECT, "win_disconnect") X(DRAW, "draw")   \
    X(NO_SERVER, "no_server")
#define AS_ENUM(name, file) ST_##name,
#define AS_FILE(name, file) "status_" file ".bmp",
typedef enum { STATUS_LIST(AS_ENUM) ST_COUNT } Status;
static const char *STATUS_FILES[ST_COUNT] = {STATUS_LIST(AS_FILE)};

static const ChessPieceType PROMO_CHOICES[4] = {CHESS_PIECE_TYPE_QUEEN, CHESS_PIECE_TYPE_ROOK,
                                                 CHESS_PIECE_TYPE_BISHOP, CHESS_PIECE_TYPE_KNIGHT};

typedef struct {
    int fd;
    ChessColor me;
    int started, over, my_turn;
    ChessPosition pos;
    ChessSquare last_from, last_to;
    ChessSquare selected; /* CHESS_SQUARE_NONE when nothing is selected */
    int promo_pending;    /* showing the promotion picker for promo_from -> promo_to */
    ChessSquare promo_from, promo_to;
    Status status;
} App;

typedef struct {
    SDL_Renderer *r;
    SDL_Texture *piece[2][6]; /* [ChessColor][ChessPieceType] */
    SDL_Texture *status[ST_COUNT];
    SDL_Texture *resign;
} Gfx;

static Uint32 NET_EVENT;

/* ---------- network thread ---------- */

static int net_thread(void *arg)
{
    LineReader rd;
    net_reader_init(&rd, *(int *)arg);
    char line[MAX_LINE];
    for (;;) {
        ChessError e = net_read_line(&rd, line);
        if (e == CHESS_ERR_LINE_TOO_LONG) continue;
        SDL_Event ev = {0};
        ev.type = NET_EVENT;
        ev.user.data1 = e == CHESS_OK ? strdup(line) : NULL; /* NULL = connection closed */
        SDL_PushEvent(&ev);
        if (e != CHESS_OK) return 0;
    }
}

/* ---------- protocol handling ---------- */

static void handle_line(App *a, const char *line)
{
    if (!line) { /* server went away */
        if (!a->over) a->status = ST_NO_SERVER;
        a->over = 1;
        return;
    }
    if (strcmp(line, "START WHITE") == 0) a->me = CHESS_COLOR_WHITE;
    else if (strcmp(line, "START BLACK") == 0) a->me = CHESS_COLOR_BLACK;
    else if (strncmp(line, "STATE ", 6) == 0) {
        if (net_parse_state(line, &a->pos, &a->my_turn, &a->last_from, &a->last_to) != CHESS_OK) return;
        a->started = 1;
        a->selected = CHESS_SQUARE_NONE;
        a->promo_pending = 0;
        a->status = !a->my_turn                           ? ST_THEIR_TURN
                    : chess_position_is_check(&a->pos) ? ST_YOUR_TURN_CHECK
                                                          : ST_YOUR_TURN;
    } else if (strncmp(line, "END ", 4) == 0) {
        const char *me = a->me == CHESS_COLOR_WHITE ? "WHITE" : "BLACK";
        const char *winner = strrchr(line, ' ') + 1;
        int won = strcmp(winner, me) == 0;
        a->over = 1;
        a->my_turn = 0;
        a->selected = CHESS_SQUARE_NONE;
        a->promo_pending = 0;
        if (strstr(line, "CHECKMATE")) a->status = won ? ST_WIN_CHECKMATE : ST_LOSE_CHECKMATE;
        else if (strstr(line, "RESIGN")) a->status = won ? ST_WIN_RESIGN : ST_LOSE_RESIGN;
        else if (strstr(line, "DISCONNECT")) a->status = ST_WIN_DISCONNECT;
        else a->status = ST_DRAW;
    } else {
        fprintf(stderr, "server: %s\n", line); /* ERROR ... */
    }
}

static void send_move(App *a, ChessMove m)
{
    char text[6], line[16];
    net_format_move(m, text);
    snprintf(line, sizeof line, "MOVE %s", text);
    net_send_line(a->fd, line);
    a->selected = CHESS_SQUARE_NONE;
    a->promo_pending = 0;
}

/* ---------- board <-> screen ---------- */

/* Each player sees their own pieces at the bottom. */
static SDL_Rect square_rect(const App *a, ChessSquare sq)
{
    int f = chess_square_file(sq), r = chess_square_rank(sq);
    int col = a->me == CHESS_COLOR_WHITE ? f : 7 - f;
    int row = a->me == CHESS_COLOR_WHITE ? 7 - r : r;
    SDL_Rect rect = {col * SQ_PX, row * SQ_PX, SQ_PX, SQ_PX};
    return rect;
}

static ChessSquare square_at(const App *a, int x, int y)
{
    int col = x / SQ_PX, row = y / SQ_PX;
    int f = a->me == CHESS_COLOR_WHITE ? col : 7 - col;
    int r = a->me == CHESS_COLOR_WHITE ? 7 - row : row;
    return chess_square_new((ChessFile)f, (ChessRank)r);
}

static SDL_Rect promo_rect(int i)
{
    SDL_Rect r = {BOARD_PX / 2 - 2 * SQ_PX + i * SQ_PX, BOARD_PX / 2 - SQ_PX / 2, SQ_PX, SQ_PX};
    return r;
}

/* ---------- input ---------- */

static void on_click(App *a, int x, int y)
{
    if (y >= BOARD_PX) { /* status bar */
        if (x >= RESIGN_X && a->started && !a->over) net_send_line(a->fd, "RESIGN");
        return;
    }
    if (!a->my_turn) return;

    ChessMoves moves = chess_moves_generate(&a->pos);

    if (a->promo_pending) {
        SDL_Point p = {x, y};
        for (int i = 0; i < 4; i++) {
            SDL_Rect r = promo_rect(i);
            if (!SDL_PointInRect(&p, &r)) continue;
            for (size_t k = 0; k < moves.count; k++)
                if (moves.moves[k].from == a->promo_from && moves.moves[k].to == a->promo_to &&
                    moves.moves[k].promotion_type == PROMO_CHOICES[i])
                    send_move(a, moves.moves[k]);
            return;
        }
        a->promo_pending = 0; /* clicked elsewhere: cancel */
        return;
    }

    ChessSquare sq = square_at(a, x, y);
    ChessPiece p = chess_position_piece_at_square(&a->pos, sq);
    if (p != CHESS_PIECE_NONE && chess_piece_color(p) == a->me) { /* own piece: select it */
        a->selected = sq;
        return;
    }
    if (a->selected == CHESS_SQUARE_NONE) return;

    for (size_t i = 0; i < moves.count; i++) {
        if (moves.moves[i].from != a->selected || moves.moves[i].to != sq) continue;
        if (moves.moves[i].promotion_type != CHESS_PIECE_TYPE_NONE) { /* ask which piece first */
            a->promo_pending = 1;
            a->promo_from = a->selected;
            a->promo_to = sq;
        } else {
            send_move(a, moves.moves[i]);
        }
        return;
    }
    a->selected = CHESS_SQUARE_NONE;
}

/* ---------- drawing ---------- */

static void fill(SDL_Renderer *r, SDL_Rect rect, Uint8 R, Uint8 G, Uint8 B, Uint8 A)
{
    SDL_SetRenderDrawColor(r, R, G, B, A);
    SDL_RenderFillRect(r, &rect);
}

static void draw(const App *a, const Gfx *g)
{
    SDL_Renderer *r = g->r;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    ChessPiece checked_king = CHESS_PIECE_NONE;
    if (a->started && chess_position_is_check(&a->pos))
        checked_king = chess_piece_new(a->pos.side_to_move, CHESS_PIECE_TYPE_KING);

    for (int rank = 0; rank < 8; rank++) {
        for (int file = 0; file < 8; file++) {
            ChessSquare sq = chess_square_new((ChessFile)file, (ChessRank)rank);
            SDL_Rect rect = square_rect(a, sq);
            if ((rank + file) % 2) fill(r, rect, 240, 217, 181, 255); /* light */
            else fill(r, rect, 181, 136, 99, 255);                    /* dark */

            if (sq == a->last_from || sq == a->last_to) fill(r, rect, 255, 235, 60, 110);
            if (sq == a->selected) fill(r, rect, 60, 170, 60, 140);
            ChessPiece p = chess_position_piece_at_square(&a->pos, sq);
            if (p == CHESS_PIECE_NONE) continue;
            if (p == checked_king) fill(r, rect, 230, 30, 30, 170);
            SDL_RenderCopy(r, g->piece[chess_piece_color(p)][chess_piece_type(p)], NULL, &rect);
        }
    }

    if (a->selected != CHESS_SQUARE_NONE) { /* dots on the squares the selected piece can reach */
        ChessMoves moves = chess_moves_generate_from(&a->pos, a->selected);
        for (size_t i = 0; i < moves.count; i++) {
            SDL_Rect s = square_rect(a, moves.moves[i].to);
            SDL_Rect dot = {s.x + SQ_PX / 2 - 11, s.y + SQ_PX / 2 - 11, 22, 22};
            fill(r, dot, 30, 120, 30, 160);
        }
    }

    if (a->promo_pending) {
        fill(r, (SDL_Rect){0, 0, BOARD_PX, BOARD_PX}, 0, 0, 0, 120);
        for (int i = 0; i < 4; i++) {
            SDL_Rect rect = promo_rect(i);
            fill(r, rect, 240, 240, 240, 255);
            SDL_RenderCopy(r, g->piece[a->me][PROMO_CHOICES[i]], NULL, &rect);
        }
    }

    fill(r, (SDL_Rect){0, BOARD_PX, BOARD_PX, BAR_H}, 40, 40, 46, 255);
    SDL_RenderCopy(r, g->status[a->status], NULL, &(SDL_Rect){0, BOARD_PX, STATUS_W, BAR_H});
    if (a->started && !a->over)
        SDL_RenderCopy(r, g->resign, NULL, &(SDL_Rect){RESIGN_X, BOARD_PX, BOARD_PX - RESIGN_X, BAR_H});
    SDL_RenderPresent(r);
}

static SDL_Texture *load(SDL_Renderer *r, const char *name)
{
    char path[512];
    /* Prefer assets/ next to the executable, so a copied build works anywhere. */
    char *base = SDL_GetBasePath();
    snprintf(path, sizeof path, "%sassets/%s", base ? base : "", name);
    SDL_free(base);
    SDL_Surface *s = SDL_LoadBMP(path);
    if (!s) {
        snprintf(path, sizeof path, "%s/%s", ASSET_DIR, name);
        s = SDL_LoadBMP(path);
    }
    if (!s) {
        fprintf(stderr, "cannot load %s: %s\n", path, SDL_GetError());
        exit(1);
    }
    SDL_Texture *t = SDL_CreateTextureFromSurface(r, s);
    SDL_FreeSurface(s);
    return t;
}

int main(int argc, char **argv)
{
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? atoi(argv[2]) : 5555;
    signal(SIGPIPE, SIG_IGN);

    App a = {0};
    a.pos = chess_position_new();
    a.me = CHESS_COLOR_WHITE;
    a.selected = a.last_from = a.last_to = CHESS_SQUARE_NONE;
    a.status = ST_WAITING;
    if (net_connect(host, port, &a.fd) != CHESS_OK) {
        fprintf(stderr, "could not connect to %s:%d\n", host, port);
        return 1;
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("Chess", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, BOARD_PX,
                                       BOARD_PX + BAR_H, 0);
    Gfx g = {0};
    g.r = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!win || !g.r) {
        fprintf(stderr, "SDL window: %s\n", SDL_GetError());
        return 1;
    }

    for (int c = 0; c < 2; c++) {
        for (int t = 0; t < 6; t++) { /* ChessPieceType order: pawn knight bishop rook queen king */
            char file[8];
            snprintf(file, sizeof file, "%c%c.bmp", c == CHESS_COLOR_WHITE ? 'w' : 'b', "pnbrqk"[t]);
            g.piece[c][t] = load(g.r, file);
        }
    }
    for (int i = 0; i < ST_COUNT; i++) g.status[i] = load(g.r, STATUS_FILES[i]);
    g.resign = load(g.r, "resign.bmp");

    NET_EVENT = SDL_RegisterEvents(1);
    SDL_DetachThread(SDL_CreateThread(net_thread, "net", &a.fd));

    draw(&a, &g);
    SDL_Event ev;
    while (SDL_WaitEvent(&ev)) {
        if (ev.type == SDL_QUIT) break;
        if (ev.type == NET_EVENT) {
            handle_line(&a, ev.user.data1);
            free(ev.user.data1);
        } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
            on_click(&a, ev.button.x, ev.button.y);
        }
        draw(&a, &g);
    }

    shutdown(a.fd, SHUT_RDWR); /* wakes the network thread so the process can exit */
    chess_position_drop(&a.pos);
    SDL_Quit();
    return 0;
}
