# A Language-Agnostic Specification of a Complete Chess Rules Engine

**Board representation, legal-move generation, special moves, game termination, algebraic notation and verification, specified so that it can be implemented in any programming language.**

---

## Abstract

This paper specifies, in implementation-neutral terms, everything required to build a chess *rules engine*: a program that holds a chess position, decides which moves are legal, applies and reverses moves, detects checkmate, stalemate and every FIDE draw condition, and reads and writes moves in Standard Algebraic Notation (SAN). It does not cover search or evaluation (a computer opponent), which are layered on top of a correct rules engine and are only outlined in §16.

The design uses a plain 8×8 array, a single *make/unmake* mechanism, and one definition of "attack". Move legality is obtained by the rule *"a move is legal if it is pseudo-legal and does not leave the mover's own king attacked"*. Every special rule (castling, en passant, promotion, repetition) is expressed as a small, separately testable function. A reference implementation in C (`chess.c`) follows this specification exactly. Its move generator reproduces the published *perft* node counts for six standard test positions, which gives a mechanical way to prove an implementation correct (§14).

**Keywords:** chess, move generation, make/unmake, attack detection, SAN, FEN, perft, FIDE Laws of Chess.

---

## Table of contents

1. Scope and conventions
2. Data model
3. Geometry: coordinates and direction tables
4. Attack detection
5. Pseudo-legal movement
6. Special moves: double push, en passant, castling, promotion
7. Make and unmake
8. Legal moves, check, checkmate, stalemate
9. Draw rules and game termination
10. Position identity and repetition
11. Standard Algebraic Notation (SAN)
12. Forsyth–Edwards Notation (FEN)
13. Material counting
14. Verification: perft and conformance vectors
15. Common errors
16. Extensions and optimisation
17. Porting notes for specific languages
18. Implementation roadmap
19. References

---

## 1. Scope and conventions

### 1.1 What is specified

| In scope | Out of scope |
|---|---|
| Position representation | Search, evaluation, opening books |
| Legal move generation | Clocks and time controls |
| Move execution and reversal | Networking, UCI/XBoard protocols |
| Check, checkmate, stalemate | Chess960 (Fischer random) castling |
| All FIDE draw rules | Rendering and user interface |
| SAN input/output, FEN input/output | PGN file parsing |

### 1.2 Notation used in this paper

- `r` is a **row** index and `c` a **column** index, both 0-based.
- **Row 0 is rank 8** (Black's back rank). **Row 7 is rank 1** (White's back rank). **Column 0 is file a**. This makes the array print the way a chessboard looks from White's side.

  ```
  conversion:   row = 8 - rank        rank = 8 - row
                col = file - 'a'      file = 'a' + col
  ```

- White pawns move toward **decreasing** row numbers (direction `-1`). Black pawns move toward **increasing** row numbers (direction `+1`).
- `sgn(x)` is −1, 0 or +1. `abs(x)` is absolute value.
- "Pseudo-legal" means *obeys the movement rule of the piece but may leave the mover's own king in check*. "Legal" means pseudo-legal **and** does not leave the mover's own king attacked.
- Pseudocode uses `←` for assignment, `//` for comments, zero-based arrays, and C-like control flow. `#` appears only in chess notation.

### 1.3 Design principles

1. **One source of truth for attacks.** Check detection, castling, king safety and SAN suffixes all call the same `isAttacked` function.
2. **Legality by simulation.** Do not write special-case code for pins or discovered checks. Make the move, test the king, unmake.
3. **Complete reversibility.** A move record stores everything needed to undo it. Undo, legality testing, search and SAN generation all reuse this.
4. **Separate layers:** board engine (state and make/unmake) → rule engine (attacks, legality, termination) → interface (parsing, notation, display).

---

## 2. Data model

### 2.1 Pieces

Use any encoding that supplies two operations: `colorOf(piece)` and `kindOf(piece)`. The reference uses characters:

| Piece | White | Black |
|---|---|---|
| King | `K` | `k` |
| Queen | `Q` | `q` |
| Rook | `R` | `r` |
| Bishop | `B` | `b` |
| Knight | `N` | `n` |
| Pawn | `P` | `p` |
| Empty | `' '` | `' '` |

Colours: `WHITE = 0`, `BLACK = 1`. Opponent of colour `x` is `1 - x`.

### 2.2 Position state

A chess position is **not** only the 64 squares. The following state is required:

```
board[8][8]            // piece or EMPTY
sideToMove             // WHITE or BLACK
castling[4]            // booleans: [0]=White kingside, [1]=White queenside,
                       //           [2]=Black kingside, [3]=Black queenside
epRow, epCol           // en passant TARGET square (the square a capturing pawn
                       //   would land on), or (-1,-1) if none
halfmoveClock          // plies since the last pawn move or capture
fullmoveNumber         // starts at 1, incremented after Black moves
```

Game-level state (not part of "the position" but needed for undo and draws):

```
moveHistory[]          // stack of Move records
notation[]             // SAN strings, parallel to moveHistory
positionKeys[]         // one position key per position reached, including the start
result                 // PLAYING | CHECKMATE | STALEMATE | DRAW_* | RESIGNED
```

**Why each field exists.** The array cannot tell you whether the king has ever moved (castling), whether a pawn has just advanced two squares (en passant), or how many moves since progress (50/75-move rules).

### 2.3 Move record

```
Move {
    fromRow, fromCol, toRow, toCol
    movedPiece                    // the piece that moved (before promotion)
    capturedPiece                 // piece removed, or EMPTY
    capRow, capCol                // where the captured piece stood
                                  //   (equals the destination EXCEPT for en passant)
    enPassantCapture              // boolean
    castling                      // 0 = none, KS = kingside, QS = queenside
    promotion                     // new piece (in mover's colour) or none

    // saved state for unmake:
    prevEpRow, prevEpCol
    prevCastling[4]
    prevHalfmoveClock
}
```

`capRow, capCol` is the single field that makes en passant reversible without special cases in `unmake`.

---

## 3. Geometry: coordinates and direction tables

### 3.1 Bounds test

```
onBoard(r, c) = (0 ≤ r ≤ 7) AND (0 ≤ c ≤ 7)
```

### 3.2 Direction tables

```
KNIGHT_OFFSETS = (-2,-1) (-2,+1) (-1,-2) (-1,+2) (+1,-2) (+1,+2) (+2,-1) (+2,+1)
KING_OFFSETS   = (-1,-1) (-1,0) (-1,+1) (0,-1) (0,+1) (+1,-1) (+1,0) (+1,+1)
ROOK_DIRS      = (-1,0) (+1,0) (0,-1) (0,+1)
BISHOP_DIRS    = (-1,-1) (-1,+1) (+1,-1) (+1,+1)
QUEEN_DIRS     = ROOK_DIRS ∪ BISHOP_DIRS
```

### 3.3 Pawn constants

| | White | Black |
|---|---|---|
| Direction `dir` | −1 | +1 |
| Start row | 6 | 1 |
| Promotion row | 0 | 7 |
| Row a capturing pawn stands on, to take en passant | 3 (rank 5) | 4 (rank 4) |
| Row it lands on (the en passant target) | 2 (rank 6) | 5 (rank 3) |

> **Note.** The en passant target is *always the square between* the double-pushing pawn's start and end. (A White double push leaves the target on row 5, rank 3; a Black double push leaves it on row 2, rank 6.) Compute it as `(fromRow + toRow) / 2` rather than from a table.

### 3.4 Clear path

For sliding pieces, all squares *strictly between* `(fr,fc)` and `(tr,tc)` must be empty:

```
function isPathClear(fr, fc, tr, tc):
    sr ← sgn(tr - fr);  sc ← sgn(tc - fc)
    r ← fr + sr;  c ← fc + sc
    while (r ≠ tr OR c ≠ tc):
        if board[r][c] ≠ EMPTY: return false
        r ← r + sr;  c ← c + sc
    return true
```

Precondition: the two squares share a row, column or diagonal.

---

## 4. Attack detection

### 4.1 Definition

`isAttacked(r, c, by)` is true if some piece of colour `by` could capture an enemy piece standing on `(r,c)` **if one were there**. It is independent of whose turn it is, of pins, and of whether the square is occupied.

> **Critical distinction.** A pinned piece still *attacks*. A bishop pinned to its king still gives check and still prevents the enemy king from stepping onto the squares it covers. Attack ≠ legal move.

### 4.2 Algorithm

Work *outward from the target square*, looking for each kind of attacker. This needs no move generation at all.

```
function isAttacked(r, c, by):
    // 1. Pawns. A WHITE pawn attacks row-1, so a white attacker stands at row+1.
    pr ← (by == WHITE) ? r + 1 : r - 1
    for dc in (-1, +1):
        if onBoard(pr, c+dc) AND board[pr][c+dc] == pawn(by): return true

    // 2. Knights and king (fixed offsets)
    for (dr,dc) in KNIGHT_OFFSETS:
        if onBoard(r+dr, c+dc) AND board[r+dr][c+dc] == knight(by): return true
    for (dr,dc) in KING_OFFSETS:
        if onBoard(r+dr, c+dc) AND board[r+dr][c+dc] == king(by): return true

    // 3. Sliders: walk each of the 8 rays until the first non-empty square
    for (dr,dc) in QUEEN_DIRS:
        nr ← r + dr;  nc ← c + dc
        while onBoard(nr,nc) AND board[nr][nc] == EMPTY:
            nr ← nr + dr;  nc ← nc + dc
        if not onBoard(nr,nc): continue
        p ← board[nr][nc]
        if colorOf(p) ≠ by: continue
        if (dr == 0 OR dc == 0):                       // orthogonal ray
            if kindOf(p) in {ROOK, QUEEN}: return true
        else:                                          // diagonal ray
            if kindOf(p) in {BISHOP, QUEEN}: return true
    return false
```

### 4.3 King in check

```
function isKingInCheck(color):
    find (kr,kc) such that board[kr][kc] == king(color)
    return isAttacked(kr, kc, 1 - color)
```

A valid position has exactly one king per side. (§12.3 validates this on input.)

---

## 5. Pseudo-legal movement

Given a piece on `(fr,fc)` and a destination `(tr,tc)`, `moveKind(fr,fc,tr,tc)` returns:

| Value | Meaning |
|---|---|
| 0 | Not a valid movement |
| 1 | Normal move or capture |
| 2 | En passant capture |
| 3 | Castling |

### 5.1 Universal checks (apply to every piece)

1. Both squares are on the board.
2. The source holds a piece; source ≠ destination.
3. The destination does not hold a piece of the **same colour**. (Capturing the *king* is never a legal move because the position before it would already have been illegal; no special handling needed.)

Let `dr = tr − fr`, `dc = tc − fc`, `adr = |dr|`, `adc = |dc|`, `t = board[tr][tc]`.

### 5.2 Per-piece rules

**Knight.** `(adr == 2 AND adc == 1) OR (adr == 1 AND adc == 2)`. Jumps; no path test.

**Bishop.** `adr == adc` and `isPathClear`.

**Rook.** Exactly one of `fr == tr`, `fc == tc` holds (exclusive-or), and `isPathClear`.

**Queen.** Bishop rule OR rook rule.

**King.** Either `adr ≤ 1 AND adc ≤ 1` (a normal step), or the castling pattern of §6.3 (returns 3).
The pseudo-legal rule does **not** check whether the destination is attacked. The legality filter of §8 does that. (Castling is the one exception: its path squares are tested inside §6.3.)

**Pawn.**

```
dir ← (color == WHITE) ? -1 : +1
start ← (color == WHITE) ? 6 : 1

if dc == 0:                                   // advance
    if dr == dir AND t == EMPTY:                          return 1
    if fr == start AND dr == 2*dir AND t == EMPTY
                   AND board[fr+dir][fc] == EMPTY:        return 1   // double push
    return 0
if adc == 1 AND dr == dir:                    // diagonal
    if t ≠ EMPTY:                                         return 1   // capture (colour checked in 5.1)
    if (tr,tc) == (epRow,epCol)
       AND board[fr][tc] == pawn(opponent):               return 2   // en passant
return 0
```

A pawn never captures straight ahead and never moves diagonally to an empty square except by en passant. A pawn reaching the promotion row triggers §6.4.

---

## 6. Special moves

### 6.1 Double push and the en passant target

When a pawn moves two squares, set the en passant target to the square it passed:

```
epRow ← (fromRow + toRow) / 2;   epCol ← fromCol
```

After **every other** move, reset `epRow, epCol ← (-1,-1)`. The target therefore lives for exactly one ply.

### 6.2 En passant capture

A pawn on `(fr,fc)` may capture onto `(tr,tc) == (epRow,epCol)` when `|tc − fc| == 1` and `tr == fr + dir`. The **captured pawn is not on the destination**; it is on the mover's *starting row*, in the destination column: `(capRow, capCol) = (fr, tc)`.

Edge cases the implementation must get right, all of which are handled automatically by legality-by-simulation (§8):

- **Horizontal pin.** Removing *both* pawns from a rank can expose a king to a rook or queen on that rank. The capture is then illegal. (Test vector V1, §14.3.)
- **En passant that resolves a check** by capturing the checking pawn.
- **Discovered check** from the vacated squares.

### 6.3 Castling

Castling is a king move of two squares along the back rank, with the rook jumping to the square the king crossed.

```
function canCastle(color, side):                    // side ∈ {KS, QS}
    row ← (color == WHITE) ? 7 : 0
    idx ← (color == WHITE ? 0 : 2) + (side == KS ? 0 : 1)
    opp ← 1 - color

    if not castling[idx]:                          return false
    if board[row][4] ≠ king(color):                return false
    if side == KS:
        if board[row][7] ≠ rook(color):            return false
        if board[row][5] ≠ EMPTY OR board[row][6] ≠ EMPTY: return false
        for c in (4,5,6): if isAttacked(row,c,opp): return false
    else:
        if board[row][0] ≠ rook(color):            return false
        if board[row][1],[2],[3] not all EMPTY:    return false
        for c in (4,3,2): if isAttacked(row,c,opp): return false
    return true
```

Notes:

- **Squares that must be unattacked:** the king's start, the square it crosses, and its destination. For queenside castling the rook's extra transit square (`b`-file, column 1) must be *empty* but **may be attacked**.
- The king may not castle out of, through, or into check.
- Castling is recognised as a king move with `adr == 0`, `adc == 2`, `fc == 4`, `fr` = back row. The side is `KS` if `dc > 0`, else `QS`.

**Executing castling** (inside make, §7): move the king two squares, then move the rook:

```
KS:  board[row][5] ← board[row][7];  board[row][7] ← EMPTY
QS:  board[row][3] ← board[row][0];  board[row][0] ← EMPTY
```

### 6.4 Promotion

A pawn that moves or captures onto its promotion row (row 0 for White, row 7 for Black) **must** become a queen, rook, bishop or knight of its own colour.

- The move record carries `promotion`. Without it the move is incomplete.
- In move **generation**, a promoting move expands to **four** moves (one per piece).
- In move **input**, if the user omits the piece, ask for it.
- Under-promotion (N, B, R) must be supported; it is sometimes the only move that avoids stalemate or delivers mate.

### 6.5 Castling rights bookkeeping

Rights only ever go from `true` to `false`. Clear them as follows (in `make`):

| Event | Rights cleared |
|---|---|
| White king moves (including castling) | White KS and QS |
| Black king moves | Black KS and QS |
| Any piece moves **from** a1/h1/a8/h8 | the matching right |
| Any piece moves **to** (captures on) a1/h1/a8/h8 | the matching right |

The last two lines are implemented together by a function `clearRightsForSquare(r,c)` called on both the from-square and the to-square. This correctly handles **a rook captured on its home square**, which is a very common bug.

| Square | Right cleared |
|---|---|
| (7,7) h1 | White kingside |
| (7,0) a1 | White queenside |
| (0,7) h8 | Black kingside |
| (0,0) a8 | Black queenside |

---

## 7. Make and unmake

### 7.1 Building a move

```
function buildMove(fr,fc,tr,tc, promoChoice) → Move or failure:
    kind ← moveKind(fr,fc,tr,tc)
    if kind == 0: fail
    m.from, m.to, m.movedPiece ← ...
    m.capturedPiece ← board[tr][tc];   m.capRow,m.capCol ← tr,tc
    if kind == 2: m.enPassantCapture ← true
                  m.capRow,m.capCol ← fr,tc
                  m.capturedPiece ← board[fr][tc]
    if kind == 3: m.castling ← (tc > fc) ? KS : QS
    if pawn AND (tr == 0 OR tr == 7):
        if promoChoice ∉ {Q,R,B,N}: fail (promotion piece required)
        m.promotion ← piece(promoChoice, colorOf(movedPiece))
    return m
```

### 7.2 Make

```
function makeMove(m):
    // save state for unmake
    m.prevEp ← (epRow,epCol);  m.prevCastling ← copy(castling);  m.prevHalfmoveClock ← halfmoveClock

    isPawn ← (kindOf(m.movedPiece) == PAWN)

    board[m.fromRow][m.fromCol] ← EMPTY
    if m.enPassantCapture: board[m.capRow][m.capCol] ← EMPTY
    board[m.toRow][m.toCol] ← m.promotion if present else m.movedPiece

    if m.castling: move the rook (see §6.3)

    if kindOf(m.movedPiece) == KING: clear both rights of that colour
    clearRightsForSquare(m.fromRow, m.fromCol)
    clearRightsForSquare(m.toRow,   m.toCol)

    if isPawn AND |m.toRow − m.fromRow| == 2:
        (epRow, epCol) ← ((m.fromRow + m.toRow)/2, m.fromCol)
    else:
        (epRow, epCol) ← (-1,-1)

    if isPawn OR m.capturedPiece ≠ EMPTY: halfmoveClock ← 0
    else:                                  halfmoveClock ← halfmoveClock + 1
```

`makeMove` itself does **not** flip `sideToMove` or update `fullmoveNumber`. The higher-level `commitMove` (§8.4) does, so that make/unmake can be used freely for legality testing without touching turn state.

### 7.3 Unmake

```
function unmakeMove(m):
    board[m.fromRow][m.fromCol] ← m.movedPiece        // restores a promoted pawn as a pawn
    board[m.toRow][m.toCol]     ← EMPTY
    board[m.capRow][m.capCol]   ← m.capturedPiece     // EMPTY if no capture
    if m.castling: reverse the rook move
    (epRow,epCol) ← m.prevEp;  castling ← m.prevCastling;  halfmoveClock ← m.prevHalfmoveClock
```

Ordering matters: clear `to` first, then write `capturedPiece` to `(capRow,capCol)`. For ordinary captures these squares coincide and the second write correctly restores the victim; for en passant they differ.

### 7.4 Round-trip invariant (use as a unit test)

For **every** legal move `m` in **any** position:

```
state₀ = snapshot();  makeMove(m);  unmakeMove(m);  assert snapshot() == state₀
```

where `snapshot` covers board, castling, en passant and halfmove clock. This one test catches most make/unmake bugs.

---

## 8. Legal moves, check, checkmate, stalemate

### 8.1 Legality filter

```
function leavesKingSafe(m):
    color ← colorOf(m.movedPiece)
    makeMove(m)
    ok ← not isKingInCheck(color)
    unmakeMove(m)
    return ok
```

### 8.2 Legal move generation

```
function generateLegalMoves(color):
    list ← []
    for each square (fr,fc) holding a piece of `color`:
        for each destination (tr,tc) in 0..7 × 0..7:
            if moveKind(fr,fc,tr,tc) == 0: continue
            if pawn reaches promotion row:
                for p in (Q,R,B,N): m ← buildMove(..., p); if leavesKingSafe(m): add
            else:
                m ← buildMove(..., none);               if leavesKingSafe(m): add
    return list
```

This "try all 64 destinations" form is simple and correct. §16 shows how to make it faster; the result must stay identical.

### 8.3 Termination tests

```
function evaluateTermination():           // call after every move and after load/undo
    moves  ← generateLegalMoves(sideToMove)
    inCheck ← isKingInCheck(sideToMove)
    if moves is empty:
        if inCheck: CHECKMATE   (the side to move loses)
        else:       STALEMATE   (draw)
    else if insufficientMaterial():         DRAW (automatic)
    else if repetitionCount() ≥ 5:          DRAW (fivefold, automatic)
    else if halfmoveClock ≥ 150:            DRAW (75-move rule, automatic)
    else: PLAYING
```

**Precedence.** Checkmate and stalemate are tested first. FIDE Article 5.2.1 and 9.6.2 state that a checkmating move ends the game even if it also completes the 75th move or the fifth repetition.

### 8.4 Committing a move

```
function commitMove(m):
    san ← sanBase(m)                      // BEFORE making the move (needs the old position)
    san ← san + checkSuffix(m)            // '+' or '#'
    notation[ply] ← san
    moveHistory[ply] ← m
    makeMove(moveHistory[ply])
    ply ← ply + 1
    if sideToMove == BLACK: fullmoveNumber ← fullmoveNumber + 1
    sideToMove ← 1 − sideToMove
    positionKeys.append(makePositionKey())
    evaluateTermination()
```

### 8.5 Undo

```
function undoLastMove():
    if ply == 0: return false
    ply ← ply − 1
    unmakeMove(moveHistory[ply])
    sideToMove ← 1 − sideToMove
    if sideToMove == BLACK: fullmoveNumber ← fullmoveNumber − 1
    positionKeys.removeLast()
    evaluateTermination()                 // lets you undo out of a finished game
    return true
```

---

## 9. Draw rules and game termination

### 9.1 Summary

| Result | Condition | Automatic or claimed |
|---|---|---|
| **Checkmate** | Side to move in check, no legal move | automatic |
| **Stalemate** | Side to move **not** in check, no legal move | automatic |
| **Insufficient material** | See §9.2 | automatic |
| **Fivefold repetition** | Same position five times | automatic |
| **75-move rule** | 150 plies with no pawn move and no capture | automatic |
| **Threefold repetition** | Same position three times | on claim |
| **50-move rule** | 100 plies with no pawn move and no capture | on claim |
| **Agreement** | Both players agree | manual |
| **Resignation** | A player resigns | manual |

A "move" in the 50/75-move rules means one move by **each** side, so the thresholds are 100 and 150 *plies* (half-moves), compared against `halfmoveClock`.

An implementation should offer a `claimDraw` action, valid when `repetitionCount() ≥ 3 OR halfmoveClock ≥ 100`.

### 9.2 Insufficient material (dead position, practical form)

FIDE's real criterion is a *dead position*: no sequence of legal moves can ever produce checkmate. In practice, count the non-king pieces:

```
function insufficientMaterial():
    knights ← 0;  bishopSquareColours ← []
    for each square:
        P, R or Q present                     → return false      // mate is still possible
        knight                                → knights++
        bishop                                → append (row + col) mod 2
    minors ← knights + count(bishopSquareColours)
    if minors ≤ 1:                            return true         // K v K, K+N v K, K+B v K
    if knights == 0 AND all bishopSquareColours equal: return true  // all bishops on one colour
    return false
```

**Results:**

| Material | Draw automatically? |
|---|---|
| K v K | yes |
| K+N v K, K+B v K | yes |
| K+B v K+B, bishops on **same** colour squares | yes |
| K+B v K+B, bishops on **opposite** colours | **no** (helpmate exists) |
| K+N+N v K | **no** (mate is possible if the defender errs) |
| any position with a pawn, rook or queen | **no** |

Bishop square colour: `(row + col) mod 2` is identical for two squares of the same colour.

> A position with *more than one* minor piece in other combinations (e.g. K+N v K+N) is also not a dead position by FIDE's definition, because a mate can be constructed by cooperation. Only the cases in the table are declared automatic draws. Engines that also adjudicate K+N+N v K or similar are using a different (non-FIDE) rule.

---

## 10. Position identity and repetition

### 10.1 Position key

Two positions are "the same" for repetition purposes only if **all** of the following match (FIDE Article 9.2.2):

1. Piece placement.
2. The same player has the move.
3. The same castling rights.
4. The same *possible* en passant capture.

```
function makePositionKey():
    key ← concatenation of the 64 board squares (row-major)
    key ← key + (sideToMove == WHITE ? 'w' : 'b')
    key ← key + the four castling booleans as '0'/'1'
    key ← key + (hasLegalEnPassant() ? column letter of epCol : '-')
    return key
```

Any exact, injective encoding works (string, tuple, struct comparison, 64-bit Zobrist hash with a collision caveat).

### 10.2 The en passant subtlety

A double push sets `epRow, epCol` even if **no enemy pawn can capture**. Including that raw target in the key would make two otherwise identical positions look different and **under-count repetitions**. Therefore the key contains the en passant file **only if a legal en passant capture exists** for the side to move:

```
function hasLegalEnPassant():
    if epRow < 0: return false
    color ← sideToMove
    fr ← (color == WHITE) ? epRow + 1 : epRow − 1
    for dc in (−1, +1):
        fc ← epCol + dc
        if onBoard(fr,fc) AND board[fr][fc] == pawn(color):
            m ← buildMove(fr,fc,epRow,epCol, none)
            if m.enPassantCapture AND leavesKingSafe(m): return true
    return false
```

### 10.3 Counting

```
function repetitionCount():
    n ← 0
    for k in positionKeys: if k == positionKeys.last: n++
    return n
```

`positionKeys` must contain the **starting position** and one key per move. `undo` must remove the last key (§8.5).

**Optimisation (optional).** A position can only repeat since the last irreversible move (a pawn move, a capture, or a loss of castling rights). `halfmoveClock` bounds how far back to search. Do not use this to *shorten* the stored history, because undo needs it.

---

## 11. Standard Algebraic Notation (SAN)

### 11.1 Grammar

```
move        = castle | pieceMove | pawnMove
castle      = "O-O" | "O-O-O"                      // letter O, not digit zero
pieceMove   = Piece [disambig] ["x"] square
pawnMove    = [file "x"] square ["=" Piece]        // pawn captures start with the source file
suffix      = "+" | "#"                            // appended to any move
Piece       = "K" | "Q" | "R" | "B" | "N"          // pawns have no letter
disambig    = file | rank | file rank
```

| Mechanic | Example |
|---|---|
| Pawn push | `e4` |
| Piece move | `Nf3` |
| Capture | `Bxc6` |
| Pawn capture | `exd5` |
| En passant | `exd6` (written as an ordinary pawn capture) |
| Check / mate | `Qh5+`, `Qh4#` |
| Castling | `O-O`, `O-O-O` |
| Promotion | `e8=Q` |
| Promotion with capture | `exd8=N` |
| Disambiguation by file | `Rad1` |
| Disambiguation by rank | `R1d1` |
| Disambiguation by file and rank | `Qh4e1` |

### 11.2 Generating SAN

`sanBase` must run **before** the move is made, because disambiguation depends on the *current* legal moves.

```
function sanBase(m):
    if m.castling: return (m.castling == KS) ? "O-O" : "O-O-O"

    capture ← (m.capturedPiece ≠ EMPTY)         // true for en passant too

    if kindOf(m.movedPiece) == PAWN:
        s ← ""
        if capture: s ← fileLetter(m.fromCol) + "x"
        s ← s + square(m.toRow, m.toCol)
        if m.promotion: s ← s + "=" + upper(kindLetter(m.promotion))
        return s

    s ← upper(kindLetter(m.movedPiece))
    others ← [ o in generateLegalMoves(colorOf(m.movedPiece))
               where o.movedPiece == m.movedPiece
                 AND o.to == m.to
                 AND o.from ≠ m.from ]
    if others is not empty:
        sameFile ← any(o.fromCol == m.fromCol for o in others)
        sameRank ← any(o.fromRow == m.fromRow for o in others)
        if not sameFile:        s ← s + fileLetter(m.fromCol)             // file is enough
        else if not sameRank:   s ← s + rankDigit(m.fromRow)             // rank is enough
        else:                   s ← s + fileLetter(m.fromCol) + rankDigit(m.fromRow)
    if capture: s ← s + "x"
    return s + square(m.toRow, m.toCol)
```

**Disambiguation rule (FIDE Appendix C.13).** Only *legal* alternatives count, not merely pieces that geometrically reach the square. A rook that is pinned and cannot legally move does not create ambiguity. Prefer the file; use the rank only when the file does not distinguish; use both when neither alone does.

### 11.3 Check and mate suffix

```
function checkSuffix(m):
    opp ← 1 − colorOf(m.movedPiece)
    makeMove(m)
    result ← ""
    if isKingInCheck(opp):
        result ← (generateLegalMoves(opp) is empty) ? "#" : "+"
    unmakeMove(m)
    return result
```

### 11.4 Parsing SAN (recommended method)

Parsing by *regular expression plus rules* is error-prone. The robust method is **generate-and-compare**:

```
function parseSAN(text, color):
    legal ← generateLegalMoves(color)
    target ← normalize(text)
    for m in legal:
        if normalize(sanBase(m)) == target: return m
    fail
```

`normalize` should be forgiving, so the user need not be exact:

- delete `+ # ! ? = x X`
- map `0` and `o` to `O` (so `0-0`, `o-o`, `O-O` are the same)
- upper-case the promotion letter if it is the last character after a digit
- if no match, retry with the first letter upper-cased (so `nf3` works)

Because the candidate set is only legal moves, **illegal and ambiguous input is rejected automatically**: an ambiguous string such as `Rd1` with two rooks matches *neither* `Rad1` nor `Rhd1`.

If no match is found but a *promoting* move matches after removing the promotion letter (the user typed `e8`), ask for the piece and select the move with that promotion.

### 11.5 Coordinate input (optional)

Accept `e2e4`, `e2 e4`, `e2-e4`, `Pe2e4`, `e7e8q`. Parse four squares plus an optional promotion letter, then `buildMove` and `leavesKingSafe`. Castling is the king move `e1g1`/`e1c1`; en passant is the pawn's diagonal step.

---

## 12. Forsyth–Edwards Notation (FEN)

### 12.1 Format

Six space-separated fields:

```
rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1
└─ placement, rank 8 first ─────────────┘ │  │   │ │ └ fullmove number
                                          │  │   │ └── halfmove clock
                                          │  │   └──── en passant target square or '-'
                                          │  └──────── castling rights, or '-'
                                          └─────────── side to move: w or b
```

- Placement: ranks 8→1 separated by `/`. Digits 1–8 mean that many empty squares. Letters are pieces.
- Castling: any of `K Q k q`, or `-`.
- En passant: the target square (rank 3 or 6) or `-`.

### 12.2 Parsing

```
split into fields (missing trailing fields default: w, -, -, 0, 1)
parse placement into a temporary 8×8 board:
    each rank must sum to exactly 8 squares; exactly 8 ranks
    reject unknown characters
    reject pawns on row 0 or row 7
count kings: exactly one white and one black
side:   "w" or "b"
castling[0..3] ← presence of K, Q, k, q
ep: if square given → (epRow, epCol) = (8 − rank, file − 'a');  else (-1,-1)
halfmoveClock ← parsed (≥ 0);  fullmoveNumber ← parsed (≥ 1)
```

### 12.3 Validation

Reject the FEN (and **leave the existing position untouched**) when:

- the placement is malformed, or either side lacks exactly one king;
- a pawn stands on the first or last rank;
- **the side that is *not* to move is in check.** That position could never arise from a legal move, and the legality logic assumes it cannot.

After a successful load: clear history, set the start-of-game markers, record the first position key, evaluate termination.

### 12.4 Writing

Emit placement (collapsing runs of empty squares to digits), side, castling (or `-`), the en passant square (or `-`), halfmove clock, fullmove number. This engine writes the target square after *every* double push, as the PGN standard prescribes. Some programs write it only when a capture is possible; both read back correctly.

---

## 13. Material counting

| Piece | Points |
|---|---|
| Pawn | 1 |
| Knight | 3 |
| Bishop | 3 |
| Rook | 5 |
| Queen | 9 |
| King | 0 (no finite value) |

`material(color)` = sum over that colour's pieces **currently on the board**. Computing it from the board (rather than tracking increments) makes it automatically correct for:

- **promotion** (a promoted pawn counts as its new piece, and the pawn's 1 point is gone);
- **en passant** (the captured pawn is gone from the board);
- **undo** (no counters to roll back).

Material is a heuristic of advantage only. It says nothing about who is winning.

---

## 14. Verification

### 14.1 Perft

**Perft(d)** counts the leaf nodes of the legal-move tree to depth `d` from a position:

```
function perft(d, color):
    moves ← generateLegalMoves(color)
    if d == 1: return length(moves)
    total ← 0
    for m in moves:
        makeMove(m);  total += perft(d − 1, 1 − color);  unmakeMove(m)
    return total
```

Counts are exact and published, so any deviation proves a bug. If a count is wrong, compute **perft-divide** (the count under each root move), compare with a trusted engine's divide, and descend into the first move that differs.

### 14.2 Reference counts

Values marked ✔ were reproduced by the C reference implementation; the rest are widely published reference values.

| Position (FEN) | d1 | d2 | d3 | d4 | d5 |
|---|---|---|---|---|---|
| **Start**<br>`rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1` | 20 ✔ | 400 ✔ | 8,902 ✔ | 197,281 ✔ | 4,865,609 ✔ |
| **"Kiwipete"** (castling, pins, captures)<br>`r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1` | 48 ✔ | 2,039 ✔ | 97,862 ✔ | 4,085,603 ✔ | 193,690,690 |
| **Position 3** (en passant, rook endgame)<br>`8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1` | 14 ✔ | 191 ✔ | 2,812 ✔ | 43,238 ✔ | 674,624 ✔ |
| **Position 4** (promotion, castling rights)<br>`r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1` | 6 ✔ | 264 ✔ | 9,467 ✔ | 422,333 ✔ | 15,833,292 |
| **Position 5** (promotion, check evasion)<br>`rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8` | 44 ✔ | 1,486 ✔ | 62,379 ✔ | 2,103,487 ✔ | 89,941,194 |
| **Position 6** (middlegame)<br>`r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10` | 46 ✔ | 2,079 ✔ | 89,890 ✔ | 3,894,594 ✔ | 164,075,551 |

Start-position depth 6 is 119,060,324 (published). A correct implementation matches **all** rows to depth 4 at minimum.

### 14.3 Conformance vectors

Each vector is a position plus the required outcome. They isolate rules that perft depth 1–3 can miss.

| # | FEN (and moves) | Required outcome |
|---|---|---|
| **V1** En passant is illegal when it exposes the king along the rank | `8/8/8/8/k2Pp2Q/8/8/3K4 b - d3 0 1` | Black's legal moves are exactly: `Ka5 Kb5 Kb4 Ka3 Kb3 e3`. `exd3` is **absent**. |
| **V2** Normal en passant is available | `4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 2` | `exd6` is legal (7 legal moves in total). |
| **V3** Fool's mate | From the start: `f3 e5 g4 Qh4#` | Final SAN `Qh4#`; result CHECKMATE, Black wins. |
| **V4** Stalemate | `7k/5Q2/6K1/8/8/8/8/8 b - - 0 1` | STALEMATE (draw). |
| **V5** Promotion generates 4 moves | `7k/P7/8/8/8/8/8/K7 w - - 0 1` | Moves include `a8=Q+ a8=R+ a8=B a8=N` (7 legal moves total). |
| **V6** Rook captured on its home square removes the right | `r3k2r/8/8/8/8/8/6b1/R3K2R b KQkq - 0 1`, then `Bxh1` | Resulting FEN castling field is `Qkq` (White kingside right gone). |
| **V7** Cannot castle through an attacked square | `4k3/8/8/8/8/8/5r2/4K2R w K - 0 1` | `O-O` is not legal. |
| **V8** K+N+N v K is **not** an automatic draw | `8/8/4k3/8/8/4K3/8/6NN w - - 0 1` | Game continues. |
| **V9** Same-coloured bishops: dead | `8/8/4k3/8/8/4K3/8/5B1b w - - 0 1` | DRAW, insufficient material. |
| **V10** Opposite-coloured bishops: not dead | `8/8/4k3/8/8/4K3/8/6Bb w - - 0 1` | Game continues. |
| **V11** Disambiguation by file | `6k1/8/8/8/8/8/4K3/R6R w - - 0 1` | `Rad1` and `Rhd1` accepted; bare `Rd1` rejected as ambiguous. |
| **V12** Disambiguation by rank | `6k1/8/8/8/8/R7/8/R3K3 w - - 0 1` | `R1a2` and `R3a2` accepted. |
| **V13** Disambiguation by file **and** rank | `6k1/8/8/8/Q6Q/8/8/1K5Q w - - 0 1`, move `Qh4e4` | SAN is `Qh4e4`. |
| **V14** A pinned piece cannot move off its line | `4k3/4r3/8/8/8/8/4B3/4K3 w - - 0 1`, move `Bd3` | Rejected (king would be exposed). |
| **V15** Must answer check | `4k3/8/8/8/8/8/8/r3K2R w K - 0 1`, move `O-O` | Rejected (cannot castle out of check). |
| **V16** Threefold repetition is claimable, not automatic | From start: `Nf3 Nf6 Ng1 Ng8 Nf3 Nf6 Ng1 Ng8` | Position has occurred 3 times: claim available; game still PLAYING. After two more cycles (five occurrences) the game ends automatically. |
| **V17** FEN with side-not-to-move in check is rejected | `4k3/8/8/8/8/8/8/R3K3 w - - 0 1` is **valid**; `k7/8/8/8/8/8/8/R3K3 w - - 0 1` is **invalid** (Black's king attacked while White to move) | Second FEN refused; previous position preserved. |

### 14.4 Property tests

1. **Round trip** (§7.4) for every legal move of every perft position.
2. **FEN round trip:** `load(emit(position))` reproduces the same position.
3. **SAN round trip:** for every legal move `m`, `parseSAN(sanBase(m) + suffix) == m`.
4. **Undo consistency:** play *k* moves, undo *k* moves, compare with the start position and its key list.
5. **No exceptions** on random garbage input (empty line, junk, out-of-range squares, EOF).

---

## 15. Common errors

| # | Error | Symptom | Prevention |
|---|---|---|---|
| 1 | Treating pinned pieces as not attacking | King walks into a pinned piece's attack | Attack ≠ legal move (§4.1) |
| 2 | Pawn attack direction reversed | Wrong check/castling results | White pawn attacks row−1, so attackers sit at row+1 |
| 3 | Forgetting a rook captured on its home square | Castling allowed with no rook | Clear rights for **both** from and to squares (§6.5) |
| 4 | Not checking rook presence when castling | Phantom castling | Test `board[row][7]` / `[0]` is the right rook (§6.3) |
| 5 | Castling out of / through check | Illegal castling accepted | Test all three king squares |
| 6 | Requiring the b-file to be unattacked for queenside castling | Legal castling refused | Only emptiness matters for that square |
| 7 | En passant captured square assumed equal to destination | Wrong pawn removed; broken undo | Store `capRow, capCol` (§2.3) |
| 8 | En passant target never cleared | Phantom captures | Reset on every non-double-push move |
| 9 | En passant with a horizontal pin | Illegal capture exposes king | Use make/test/unmake, no shortcuts |
| 10 | Promotion restores the promoted piece on undo | Queens appear from nowhere | Undo writes `movedPiece` (the pawn) back |
| 11 | Repetition compares only the 64 squares | Wrong draws | Include side, castling, legal en passant (§10) |
| 12 | Counting raw en passant target in the key | Missed repetitions | Only when a legal capture exists |
| 13 | Disambiguating by geometry instead of legality | Over-specified SAN (`Rbd1` when unnecessary) | Use `generateLegalMoves` (§11.2) |
| 14 | Generating SAN *after* the move is made | Wrong capture flag, wrong disambiguation | Compute `sanBase` first (§8.4) |
| 15 | Checkmate vs. stalemate confusion | Wrong result | Same "no legal moves" test; differ only on `inCheck` |
| 16 | Applying the 75-move rule over a checkmate | Wrong result | Test mate/stalemate first (§8.3) |
| 17 | Not undoing the key list on undo | Repetition drifts | Pop `positionKeys` in `undo` |
| 18 | Off-by-one rank/row conversion | Moves land mirrored | `row = 8 − rank`, test with `e2e4` |
| 19 | Mutating a *shared* board during enumeration without restoring | Corrupt state after errors | Every `make` pairs with `unmake`; use a guard/finally |
| 20 | Not validating FEN input | Crashes on malformed or impossible positions | §12.3 |

---

## 16. Extensions and optimisation

The specification above is optimised for *clarity*. Every optimisation below must preserve identical perft counts.

### 16.1 Faster move generation

The "try every destination" loop in §8.2 does up to 64 × 64 membership tests. Replace it with **direction-based generation**: for sliders walk each ray until blocked; for knights and kings iterate the offset tables; for pawns generate pushes and captures. Keep `moveKind` as the *validator* used by input parsing; use the generator for the move list.

### 16.2 Cheaper legality

- If the king is **not** in check and the moved piece is **not** the king and is **not** on a line with the king, the move cannot expose the king and the make/unmake test may be skipped.
- Only test whether the king's own square is attacked; the king position can be cached in the position state instead of scanning the board in `isKingInCheck`.

### 16.3 Alternative board representations

| Representation | Idea | Benefit |
|---|---|---|
| 8×8 array (this paper) | Direct row/column | Simplest to understand |
| 10×12 mailbox | Sentinel border squares | No `onBoard` tests |
| 0x88 | 16×8 board, off-board test is `sq & 0x88` | Very fast bounds and distance tests |
| Bitboards | One 64-bit word per piece type | Fastest; attacks via shifts or magic lookup |

All can implement the same functions in this paper.

### 16.4 Incremental state

Maintain king squares, a Zobrist hash and piece lists inside `make/unmake`. The record in §2.3 then also saves the previous hash.

### 16.5 Toward a playing engine (outline only)

1. **Evaluation:** material (§13) plus piece-square tables, mobility, king safety, pawn structure.
2. **Search:** negamax with alpha-beta pruning over `generateLegalMoves`, using make/unmake.
3. **Improvements:** iterative deepening, move ordering (captures first: MVV-LVA), quiescence search, transposition table keyed by Zobrist hash, null-move pruning.
4. **Terminal scores:** checkmate = −∞ (prefer the shortest mate), stalemate and draw rules = 0.

---

## 17. Porting notes for specific languages

| Language | Suggested representation | Watch out for |
|---|---|---|
| **C / C++** | `char board[8][8]`, `struct Move`, fixed arrays | Initialise all arrays; copy `castling[4]` with `memcpy`/`std::array` |
| **Python** | `list` of 8 lists of 1-char strings; `dataclass` for `Move` | Never share row lists (`[[' ']*8]*8` aliases rows!). Use `[[' ']*8 for _ in range(8)]` |
| **JavaScript / TypeScript** | `string[][]`; `Move` as an object/interface | Copy the castling array (`[...arr]`) when saving; integer division is `Math.trunc((a+b)/2)` |
| **Java / Kotlin / C#** | `char[][]` / enum `Piece`; `Move` class | Copy arrays when saving; `(a+b)/2` is integer division for ints |
| **Rust** | `[[Option<Piece>; 8]; 8]`, `enum Piece`, `#[derive(Copy, Clone)] struct Move` | Make/unmake needs `&mut self`; legal-move list borrows must end before `make` |
| **Go** | `[8][8]byte`, plain structs | Arrays copy by value, slices alias; use fixed arrays for state |
| **Haskell / functional** | Immutable board, **copy-make** instead of make/unmake | Return new state; same algorithms apply |

**Copy-make vs. make/unmake.** Languages that favour immutability can replace `makeMove`/`unmakeMove` with `applyMove(state, move) → newState`. Legality, SAN and perft are unchanged. Unmake is then free (discard the new state); history is a list of states.

**Strings and characters.** If your language lacks a character type, use small integers (e.g. `0` empty, `1..6` white pieces, `9..14` black pieces) and keep `colorOf` and `kindOf` as the only code that inspects the encoding.

---

## 18. Implementation roadmap

Build in stages. **Do not advance until the gate passes.**

| Phase | Build | Gate |
|---|---|---|
| 1 | Board array, FEN load/emit, printing | FEN round trip works; start position prints correctly |
| 2 | `isPathClear`, per-piece `moveKind` (no special moves yet) | Piece movement unit tests |
| 3 | `isAttacked`, `isKingInCheck`, make/unmake, legality filter | Round-trip invariant; perft(1–3) from the start position (20, 400, 8,902) |
| 4 | Double push, en passant, castling, promotion, rights bookkeeping | All six perft positions to depth 3; vectors V1, V2, V5–V7 |
| 5 | Checkmate, stalemate, `evaluateTermination` | V3, V4 |
| 6 | SAN generation, disambiguation, parsing | V11–V13, SAN round-trip property |
| 7 | Repetition, 50/75-move rules, insufficient material, claims, undo, resign | V8–V10, V16 |
| 8 | Interface polish, input forgiveness, error messages | Fuzz test: no crashes on random input |

Total effort is dominated by phases 3–4. Perft makes phase 3–4 debugging mechanical rather than guesswork.

---

## 19. References

1. **FIDE Laws of Chess.** Article 3 (moves of the pieces, including castling, en passant, promotion), Article 5 (completion of the game: checkmate, stalemate, dead position), Article 9 (drawn game: repetition, 50/75-move rules), Appendix C (algebraic notation). Fédération Internationale des Échecs.
2. **Portable Game Notation Specification and Implementation Guide**, S. Edwards, 1994. Defines SAN conventions and Forsyth–Edwards Notation.
3. **Chess Programming Wiki**, *Perft*, *Perft Results*, *Make Move*, *Unmake Move*, *Square Attacked By*, *Bitboards*, *0x88*. Source of the reference node counts and of the standard test positions (the "Kiwipete" and numbered positions are due to the computer-chess community).
4. **Reference implementation:** `chess.c`, a single-file C program implementing every algorithm in this paper with a text interface (2D array board, make/unmake, SAN, all draw rules).

---

### Appendix A: One-page summary of the move pipeline

```
user input
    │
    ▼
parse (SAN via generate-and-compare, or coordinates)
    │
    ▼
buildMove ──► moveKind valid? ──no──► reject
    │ yes
    ▼
leavesKingSafe?  (make → isKingInCheck → unmake) ──no──► reject
    │ yes
    ▼
sanBase (old position) + checkSuffix
    │
    ▼
makeMove (board, rights, en passant, clock)
flip sideToMove, update fullmove, push position key
    │
    ▼
evaluateTermination
    ├─ no legal move + in check  → CHECKMATE
    ├─ no legal move + not check → STALEMATE
    ├─ insufficient material     → DRAW
    ├─ 5× repetition             → DRAW
    ├─ 150 plies no progress     → DRAW
    └─ otherwise                 → PLAYING  (3× repetition / 100 plies: claimable)
```

### Appendix B: Minimal public interface

Whatever the language, expose roughly this surface and the rest stays private:

```
newGame()                          loadFEN(text) → ok | error        toFEN() → text
legalMoves() → [Move]              isLegal(move) → bool
play(text) → ok | error message    undo() → bool
status() → result + message        claimDraw() / resign() / offerDraw()
toSAN(move)   parseSAN(text)       perft(depth) → count
```
