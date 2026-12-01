# Online Chess in C

Two-player chess over TCP. A server holds the real game and checks every move;
players use an SDL2 window (`chess_gui`) or a text client (`chess_tui`).

Chess rules (legal moves, FEN, check, checkmate, stalemate) come from the
[chess library](https://github.com/TarekSaeed0/chess) (C, MIT license). CMake downloads it
automatically, pinned to a fixed commit, so the first build needs internet access.

## Build

```sh
conda env create -f environment.yml && conda activate chess   # or: brew install cmake sdl2 (CMake >= 3.31.6)
cmake -B build
cmake --build build
ctest --test-dir build        # protocol tests + a scripted full game
```

## Run

```sh
./build/chess_server 5555                 # port is optional, default 5555
./build/chess_gui <server-host> 5555      # first player to connect is White
./build/chess_gui <server-host> 5555      # second player is Black
```

Click a piece to see its legal moves, then click a target square. Pawns reaching
the last rank open a picker. `chess_tui` takes the same arguments; type `MOVE e2e4`
or `RESIGN`. You can also connect with `nc <host> 5555`.

## Layout

| Directory     | What                                                         |
|---------------|--------------------------------------------------------------|
| `src/net/`    | sockets, line reader with a length cap, move/`STATE` parsing  |
| `src/server/` | pairing in arrival order, one thread per game                 |
| `src/gui/`    | SDL2 client; a network thread posts each line as an SDL event |
| `src/tui/`    | text client using `poll()`                                    |
| `tests/`      | `test_net.c` (move and `STATE` parsing), `test_game.sh`       |
| `assets/`     | piece and status images (BMP), made by `make_assets.py`       |

Our own public functions (in `net`) return a `ChessError`; results come back through pointer
parameters. A move from the network is accepted only if it matches one in the library's
`chess_moves_generate()` list, so there is no separate validator to get wrong.

## Protocol

Plain text, one message per line (`\n`). Lines longer than 255 bytes are rejected.

| Direction | Message | Meaning |
|-----------|---------|---------|
| C→S | `MOVE e2e4` / `MOVE e7e8q` | move in from/to notation; 5th letter = promotion (`q r b n`) |
| C→S | `RESIGN` | give up |
| S→C | `START WHITE` \| `START BLACK` | you were paired; your colour |
| S→C | `STATE <FEN> YOUR_TURN\|THEIR_TURN <last move or ->` | sent after every move |
| S→C | `ERROR ILLEGAL_MOVE` \| `ERROR NOT_YOUR_TURN` \| `ERROR BAD_COMMAND` | move refused, game continues |
| S→C | `END CHECKMATE <winner>` \| `END STALEMATE` \| `END RESIGN <winner>` \| `END DISCONNECT <winner>` | game over, server closes the connection |

Example session (Fool's mate):

```
S→W START WHITE                S→B START BLACK
S→* STATE rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1 YOUR_TURN|THEIR_TURN -
W→S MOVE f2f3      B→S MOVE e7e5      W→S MOVE g2g4      B→S MOVE d8h4
S→* END CHECKMATE BLACK
```

## Not included

Draw offers, clocks, draws by the 50-move rule or repetition, and reconnecting after a disconnect.
