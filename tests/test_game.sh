#!/bin/sh
# End-to-end: start a server, play fool's mate between two scripted terminal clients.
# Usage: test_game.sh <build dir>
BIN=$1
PORT=5599
TMP=$(mktemp -d)
"$BIN/chess_server" $PORT > "$TMP/server.log" &
SERVER=$!
trap 'kill $SERVER 2>/dev/null; rm -rf "$TMP"' EXIT
sleep 0.5

# Moves are spaced 0.5 s apart so they arrive in turn order: f2f3 e7e5 g2g4 d8h4.
(sleep 0.5; echo "MOVE f2f3"; sleep 1; echo "MOVE g2g4"; sleep 2) | "$BIN/chess_tui" 127.0.0.1 $PORT > "$TMP/white.log" &
WHITE=$!
sleep 0.2
(sleep 0.8; echo "MOVE e7e9"; echo "MOVE e7e5"; sleep 1; echo "MOVE d8h4"; sleep 2) | "$BIN/chess_tui" 127.0.0.1 $PORT > "$TMP/black.log"
wait $WHITE

grep -q "< END CHECKMATE BLACK" "$TMP/white.log" || { echo "white did not see checkmate"; cat "$TMP/white.log"; exit 1; }
grep -q "< END CHECKMATE BLACK" "$TMP/black.log" || { echo "black did not see checkmate"; cat "$TMP/black.log"; exit 1; }
grep -q "< ERROR ILLEGAL_MOVE" "$TMP/black.log" || { echo "illegal move was not rejected"; exit 1; }
echo "game test passed"
