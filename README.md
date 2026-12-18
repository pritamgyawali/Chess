# Chess in C

A complete chess game for the terminal, written in a single C file with no dependencies. It enforces every rule of FIDE chess, reads and writes standard algebraic notation (SAN), and has been checked against published perft node counts.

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
 3 | . . . . . . . . |
 2 | P P P P . P P P |
 1 | R N B Q K . . R |
   +-----------------+
     a b c d e f g h

Move 5 - BLACK to move
>
```

## Features

- **Full rules:** castling (with all through-check conditions), en passant, promotion (queen, rook, bishop, knight), pins, check, checkmate and stalemate.
- **Draw rules:** insufficient material, threefold and fivefold repetition, 50-move and 75-move rules, draw by agreement, and resignation.
- **Notation:** SAN with captures, check and mate marks (`+`, `#`), castling (`O-O`, `O-O-O`), promotion (`e8=Q`) and full disambiguation (`Rad1`, `R1d1`, `Qh4e1`).
- **Flexible input:** type SAN (`Nf3`) or coordinates (`e2e4`, `e7e8q`). Illegal and ambiguous moves are rejected with a clear message.
- **Undo** any number of moves, including out of a finished game.
- **FEN support:** load any position, or print the current one.
- **Display:** ASCII board, move history panel, captured pieces and material count.
- **Verified:** the move generator reproduces the published perft counts for six standard test positions.

## Quick start

You need a C compiler (GCC or Clang). Nothing else.

```bash
git clone https://github.com/pritamgyawali/Chess.git
cd <repo-name>
gcc -O2 -Wall -Wextra -o chess chess.c
./chess
```

Start from a custom position:

```bash
./chess "8/8/4k3/8/8/4K3/8/7R w - - 0 1"
```

## How to play

Type a move when it is your turn.

| Kind | Examples |
|---|---|
| Pawn move | `e4`, `d3` |
| Piece move | `Nf3`, `Bc4`, `Qh5` |
| Capture | `Bxc6`, `exd5` |
| Castling | `O-O` (kingside), `O-O-O` (queenside) |
| Promotion | `e8=Q`, `axb8=N` |
| Disambiguation | `Rad1`, `R1d1`, `Qh4e1` |
| Coordinates | `e2e4`, `e2 e4`, `e7e8q` |

Commands:

| Command | Action |
|---|---|
| `moves` | List all legal moves |
| `undo` | Take back the last move |
| `draw` | Claim a draw (threefold repetition or 50-move rule), or offer one |
| `resign` | Resign the game |
| `new` | Start a new game |
| `fen` / `fen <FEN>` | Print or load a position |
| `perft N` | Count positions N plies deep (1 to 6) |
| `help` | Show in-game help |
| `quit` | Exit |

The full list of moves and commands with examples is in [CHESS_COMMANDS.md](CHESS_COMMANDS.md).

## Correctness

Move generation is checked with **perft**, which counts every position reachable in N moves and compares the total against known values. A single wrong rule changes the count, so this is a strong test.

| Position | Depth 1 | Depth 2 | Depth 3 | Depth 4 |
|---|---|---|---|---|
| Start position | 20 | 400 | 8,902 | 197,281 |
| Kiwipete (castling, pins) | 48 | 2,039 | 97,862 | 4,085,603 |
| Position 3 (en passant) | 14 | 191 | 2,812 | 43,238 |
| Position 4 (promotion) | 6 | 264 | 9,467 | 422,333 |
| Position 5 | 44 | 1,486 | 62,379 | 2,103,487 |
| Position 6 | 46 | 2,079 | 89,890 | 3,894,594 |

Run it yourself:

```
> perft 4
perft(4) = 197281
```

All counts above match the published reference values.

## How it works

The code is organised in three layers.

| Layer | Responsibility |
|---|---|
| Board engine | 8×8 `char` array (uppercase = White, lowercase = Black), `makeMove` / `unmakeMove`, move history |
| Rule engine | Attack detection, pseudo-legal movement, legal-move filtering, check, checkmate, stalemate, draw rules |
| Interface | Input parsing, SAN generation and parsing, ASCII display, commands |

Design choices:

- **One definition of "attacked."** Check, castling and king safety all use the same `isSquareAttacked()` function.
- **Legality by simulation.** A move is legal if it does not leave your own king attacked: make it, test, unmake. Pins and discovered checks need no special code.
- **Complete undo.** Each move record stores everything needed to reverse it, including castling rights, the en passant square and the halfmove clock.
- **Repetition done properly.** Positions are compared on piece placement, side to move, castling rights and whether an en passant capture is actually possible.

## Documentation

- [chess engine logic.md](chess%20engine%20logic.md): a language-agnostic specification of the whole engine, with pseudocode, reference node counts and 17 test cases. Use it to implement the same engine in another language.
- [CHESS_COMMANDS.md](CHESS_COMMANDS.md): every move format and command, with examples.

## Bonus: Tic-Tac-Toe with a GUI

The repository also includes a small tic-tac-toe game with a graphical window.

| File | Platform | Build |
|---|---|---|
| `tictactoe_gui.c` | Linux (X11) | `gcc -O2 -o tictactoe_gui tictactoe_gui.c -lX11` |
| `tictactoe_sdl2.c` | Windows, macOS, Linux (needs SDL2) | `gcc -O2 -o tictactoe_sdl2 tictactoe_sdl2.c $(sdl2-config --cflags --libs)` |

Click a cell to play. Press `R` to restart and `Q` to quit.

## Project structure

```
.
├── chess.c                 # the complete chess game
├── chess engine logic.md   # language-agnostic engine specification
├── CHESS_COMMANDS.md       # moves and commands reference
├── tictactoe_gui.c         # tic-tac-toe, Xlib GUI
├── tictactoe_sdl2.c        # tic-tac-toe, SDL2 GUI
└── README.md
```

## Roadmap

- [ ] Computer opponent (minimax with alpha-beta pruning)
- [ ] PGN export of finished games
- [ ] Faster move generation (direction-based instead of scanning every square)
- [ ] Graphical chess board

## Contributing

Issues and pull requests are welcome. If you change move generation, run `perft 4` on the positions in the table above and confirm the counts still match.

## License

MIT. Add a `LICENSE` file to the repository root, or replace this section with the license you prefer.
