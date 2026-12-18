# Terminal Chess: Moves and Commands

Build and run:

```
gcc -O2 -Wall -Wextra -o chess chess.c
./chess                      # standard start position
./chess "<FEN string>"       # start from a position (quote it)
```

Board key: uppercase = White, lowercase = Black, `.` = empty square. Files `a`-`h` run left to right, ranks `1`-`8` bottom to top. Input is case-insensitive for commands. Spaces inside a move are ignored.

---

## 1. Entering moves

You can enter a move in standard algebraic notation (SAN) or as coordinates. Both work at any time.

### 1.1 SAN (algebraic notation)

| Move type | Example | Notes |
|---|---|---|
| Pawn push | `e4`, `d3` | Two-square pushes from the start rank work |
| Piece move | `Nf3`, `Bc4`, `Qh5`, `Ke2` | `K Q R B N` + destination |
| Capture | `Bxc6`, `Nxe5` | The `x` is optional: `Bc6` also works |
| Pawn capture | `exd5`, `cxd4` | Starting file + `x` + destination |
| En passant | `exd6` | Entered like any pawn capture |
| Kingside castling | `O-O` | `0-0` and `o-o` are also accepted |
| Queenside castling | `O-O-O` | `0-0-0` and `o-o-o` are also accepted |
| Promotion | `e8=Q`, `a1=N` | `=` is optional: `e8Q` works |
| Promotion with capture | `exd8=N`, `axb8=R` | |
| Check / mate marks | `Qh5+`, `Qh4#` | Optional. The program adds them itself |

**Disambiguation.** When two identical pieces can reach the same square, add the starting file, rank, or both:

| Situation | Example |
|---|---|
| Different files | `Rad1`, `Rhd1`, `Nbd7` |
| Same file, different ranks | `R1a2`, `R3a2` |
| Needs both | `Qh4e4` |

If you type an ambiguous move such as `Rd1` when two rooks can go there, it is rejected. Add the file or rank.

If you type a promotion without the piece (for example `e8`), the program asks: `Promote to (Q/R/B/N):`

### 1.2 Coordinate input

| Format | Example |
|---|---|
| From + to | `e2e4` |
| With a space | `e2 e4` |
| With a dash or x | `e2-e4`, `e4xd5` |
| With a piece letter | `Pe2e4`, `Ng1f3` |
| Promotion, letter at end | `e7e8q`, `a7a8N` |
| Spaced style | `P a7 a8 Q` |

Castling by coordinates is a king move of two squares: `e1g1` (kingside) or `e1c1` (queenside). En passant is the pawn's normal diagonal move: `e5d6`.

---

## 2. Commands

Type these instead of a move on your turn.

| Command | What it does | Example |
|---|---|---|
| `help` or `?` | Show the in-game help | `help` |
| `moves` | List every legal move for the side to move, in SAN | `moves` |
| `undo` | Take back the last move (repeat to go further back) | `undo` |
| `draw` | Claim a draw if threefold repetition or the 50-move rule applies. Otherwise it offers a draw, and the opponent answers `y` or `n` | `draw` |
| `resign` | Resign after a `y` / `n` confirmation | `resign` |
| `new` | Start a new game after a `y` / `n` confirmation | `new` |
| `fen` | Print the current position as a FEN string | `fen` |
| `fen <FEN>` | Load a position from a FEN string | `fen 8/8/4k3/8/8/4K3/8/7R w - - 0 1` |
| `perft N` | Count positions N plies deep (N = 1 to 6). Used to test the move generator | `perft 4` prints `197281` from the start |
| `quit`, `exit` or `q` | Leave the program | `quit` |

### After the game ends

When the game is over (checkmate, stalemate, a draw, or resignation) the prompt changes to `[u]ndo last move, [n]ew game, [q]uit >`.

| Key | Action |
|---|---|
| `u` | Undo the last move and keep playing |
| `n` | New game |
| `q` | Quit |

---

## 3. What the screen shows

```
==================== CHESS ====================
 WHITE  material 36 (+1)  took: n p
 BLACK  material 35 (-1)  took: B

     a b c d e f g h           MOVE HISTORY
   +-----------------+         WHITE       BLACK
 8 | r . b q k b n r |          1. e4        e5
 7 | . p p . . p p p |          2. Nf3       Nc6
 6 | p . p . . . . . |          3. Bb5       a6
 5 | . . . . N . . . |          4. Bxc6      dxc6
 4 | . . . . P . . . |          5. Nxe5
 ...
Move 5 - BLACK to move   ** CHECK **
```

- **material:** the point total (P=1, N=3, B=3, R=5, Q=9) with the difference in brackets.
- **took:** pieces each side has captured.
- **`** CHECK **`:** shown when the side to move is in check.
- **History panel:** the last 9 full moves. A game started from a position with Black to move shows `...` in the White column.

---

## 4. Game-ending rules

| Result | When | Automatic? |
|---|---|---|
| Checkmate | In check with no legal move | Yes |
| Stalemate | Not in check, no legal move | Yes |
| Insufficient material | K vs K, K+B vs K, K+N vs K, or only same-colour bishops | Yes |
| Fivefold repetition | The same position occurs 5 times | Yes |
| 75-move rule | 150 plies with no pawn move or capture | Yes |
| Threefold repetition | The same position occurs 3 times | No, type `draw` to claim |
| 50-move rule | 100 plies with no pawn move or capture | No, type `draw` to claim |
| Draw by agreement | `draw`, then the opponent answers `y` | Manual |
| Resignation | `resign`, then `y` | Manual |

Repetition compares the whole position: piece placement, side to move, castling rights, and whether an en passant capture is actually possible.

---

## 5. Error messages

| Message | Meaning |
|---|---|
| `There is no piece on e3.` | The coordinate move starts on an empty square |
| `The piece on e7 belongs to your opponent.` | Wrong colour for this turn |
| `The piece on e2 cannot move to e5.` | The piece cannot move that way |
| `Illegal move: your king would be in check.` | The move leaves your own king attacked (a pinned piece, or you are in check and did not answer it) |
| `Illegal, ambiguous or unrecognised move "..."` | The SAN was not understood, was ambiguous, or was illegal. Type `moves` to see the legal moves |
| `Invalid FEN.` | The FEN is malformed, lacks exactly one king per side, or leaves the side not on move in check |

---

## 6. Quick examples

**Scholar's mate**
```
e4
e5
Qh5
Nc6
Bc4
Nf6
Qxf7        -> CHECKMATE - White wins!
```

**Castling**
```
fen r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1
O-O-O       (White castles queenside)
```

**En passant**
```
e4
a6
e5
d5
exd6        (White captures the d5 pawn en passant)
```

**Promotion**
```
fen 1r5k/P7/8/8/8/8/8/K7 w - - 0 1
axb8=N      (capture and promote to a knight)
```

**Start from a custom position**
```
./chess "8/8/4k3/8/8/4K3/8/7R w - - 0 1"
```
