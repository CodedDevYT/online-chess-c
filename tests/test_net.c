/* Tests for our protocol code on top of the chess library. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "net.h"

static void play(ChessPosition *p, const char *text)
{
    ChessMove m;
    assert(net_parse_move(p, text, &m) == CHESS_OK);
    assert(chess_move_do(p, m));
}

int main(void)
{
    ChessPosition p = chess_position_new();
    ChessMove m;

    /* Garbage and illegal moves are refused without touching the library's asserts. */
    assert(net_parse_move(&p, "", &m) == CHESS_ERR_BAD_MOVE);
    assert(net_parse_move(&p, "hello world", &m) == CHESS_ERR_BAD_MOVE);
    assert(net_parse_move(&p, "e2e9", &m) == CHESS_ERR_BAD_MOVE);
    assert(net_parse_move(&p, "e7e8k", &m) == CHESS_ERR_BAD_MOVE);
    assert(net_parse_move(&p, "e2e5", &m) == CHESS_ERR_ILLEGAL_MOVE);
    assert(net_parse_move(&p, "e7e5", &m) == CHESS_ERR_ILLEGAL_MOVE); /* black piece, white to move */

    /* Move text round trip. */
    char text[6];
    assert(net_parse_move(&p, "g1f3", &m) == CHESS_OK);
    net_format_move(m, text);
    assert(strcmp(text, "g1f3") == 0);

    /* Fool's mate. */
    play(&p, "f2f3");
    play(&p, "e7e5");
    play(&p, "g2g4");
    assert(!chess_position_is_checkmate(&p));
    play(&p, "d8h4");
    assert(chess_position_is_checkmate(&p));

    /* Promotion needs the 5th letter. */
    assert(chess_position_from_fen(&p, "4k3/1P6/8/8/8/8/8/4K3 w - - 0 1"));
    assert(net_parse_move(&p, "b7b8", &m) == CHESS_ERR_ILLEGAL_MOVE);
    assert(net_parse_move(&p, "b7b8n", &m) == CHESS_OK);
    net_format_move(m, text);
    assert(strcmp(text, "b7b8n") == 0);

    /* STATE line parsing. */
    int my_turn;
    ChessSquare from, to;
    assert(net_parse_state("STATE " START_FEN " YOUR_TURN -", &p, &my_turn, &from, &to) == CHESS_OK);
    assert(my_turn && from == CHESS_SQUARE_NONE);
    assert(net_parse_state("STATE " START_FEN " THEIR_TURN e2e4", &p, &my_turn, &from, &to) == CHESS_OK);
    assert(!my_turn && from == CHESS_SQUARE_E2 && to == CHESS_SQUARE_E4);
    assert(net_parse_state("STATE nonsense", &p, &my_turn, &from, &to) != CHESS_OK);

    chess_position_drop(&p);
    printf("all net tests passed\n");
    return 0;
}
