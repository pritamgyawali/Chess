/*
 * chess.c - Terminal chess with full FIDE rules
 *
 * Board : 8x8 char array (uppercase = White, lowercase = Black, ' ' = empty)
 * Layers: board engine (make/unmake), rule engine (attacks, legality),
 *         game interface (ASCII display, input, SAN notation, history)
 *
 * Build : gcc -O2 -Wall -Wextra -o chess chess.c
 * Run   : ./chess            (optionally: ./chess "<FEN>")
 *
 * Move input (any of these):
 *   SAN         e4  Nf3  Bxc6  exd5  O-O  O-O-O  e8=Q  Rad1  R1d1
 *   Coordinates e2e4  e2 e4  Pe2e4  e7e8q  P a7 a8 Q
 * Commands: help, moves, undo, draw, resign, new, fen, perft N, quit
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

#define WHITE 0
#define BLACK 1
#define KS 1
#define QS 2
#define MAX_PLY 2048
#define MAX_MOVES 256

/* ------------------------------------------------------------------ */
/* Data structures                                                     */
/* ------------------------------------------------------------------ */

typedef struct {
    int fromRow, fromCol, toRow, toCol;
    char movedPiece, capturedPiece;
    int capRow, capCol;              /* where the captured piece stood   */
    int enPassantCapture;
    int castling;                    /* 0 none, KS or QS                 */
    char promotion;                  /* 0 or the new piece (own case)    */
    int prevEnPassantRow, prevEnPassantCol;
    int prevCastlingRights[4];       /* WK, WQ, BK, BQ                   */
    int prevHalfmoveClock;
} Move;

typedef enum {
    PLAYING, CHECKMATE, STALEMATE, DRAW_INSUFFICIENT, DRAW_FIVEFOLD,
    DRAW_75MOVE, DRAW_AGREED, DRAW_CLAIMED, DRAW_LIMIT, RESIGNED
} GameResult;

static char board[8][8];
static int whiteTurn;
static int castlingRights[4];        /* 0 WK, 1 WQ, 2 BK, 3 BQ           */
static int enPassantRow, enPassantCol;
static int halfmoveClock, fullmoveNumber;

static Move moveHistory[MAX_PLY];
static int moveCount;
static char notation[MAX_PLY][20];
static char posHistory[MAX_PLY + 1][72];
static int posCount;
static int startsBlack, startFullmove;

static GameResult gameResult;
static char resultMsg[96];

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static int onBoard(int r, int c) { return r >= 0 && r < 8 && c >= 0 && c < 8; }
static int colorOf(char p) { return isupper((unsigned char)p) ? WHITE : BLACK; }
static char pieceFor(char upper, int color) {
    return color == WHITE ? upper : (char)tolower((unsigned char)upper);
}
static int pieceValue(char p) {
    switch (toupper((unsigned char)p)) {
        case 'P': return 1;
        case 'N': case 'B': return 3;
        case 'R': return 5;
        case 'Q': return 9;
        default: return 0;
    }
}
static void squareName(int r, int c, char *out) {
    out[0] = (char)('a' + c);
    out[1] = (char)('0' + (8 - r));
    out[2] = 0;
}
static int sgn(int x) { return (x > 0) - (x < 0); }

/* ------------------------------------------------------------------ */
/* Attack detection                                                    */
/* ------------------------------------------------------------------ */

static int isSquareAttacked(int r, int c, int by) {
    static const int kn[8][2] = {{-2,-1},{-2,1},{-1,-2},{-1,2},{1,-2},{1,2},{2,-1},{2,1}};
    static const int kg[8][2] = {{-1,-1},{-1,0},{-1,1},{0,-1},{0,1},{1,-1},{1,0},{1,1}};
    int i, dr, dc, nr, nc;

    /* pawns: a white pawn attacks upward (row-1), so it sits at row+1 */
    int pr = (by == WHITE) ? r + 1 : r - 1;
    for (dc = -1; dc <= 1; dc += 2)
        if (onBoard(pr, c + dc) && board[pr][c + dc] == pieceFor('P', by)) return 1;

    for (i = 0; i < 8; i++) {
        nr = r + kn[i][0]; nc = c + kn[i][1];
        if (onBoard(nr, nc) && board[nr][nc] == pieceFor('N', by)) return 1;
        nr = r + kg[i][0]; nc = c + kg[i][1];
        if (onBoard(nr, nc) && board[nr][nc] == pieceFor('K', by)) return 1;
    }

    for (dr = -1; dr <= 1; dr++)
        for (dc = -1; dc <= 1; dc++) {
            if (!dr && !dc) continue;
            nr = r + dr; nc = c + dc;
            while (onBoard(nr, nc) && board[nr][nc] == ' ') { nr += dr; nc += dc; }
            if (!onBoard(nr, nc)) continue;
            char p = board[nr][nc];
            if (colorOf(p) != by) continue;
            char u = (char)toupper((unsigned char)p);
            if (dr == 0 || dc == 0) { if (u == 'R' || u == 'Q') return 1; }
            else                    { if (u == 'B' || u == 'Q') return 1; }
        }
    return 0;
}

static int isKingInCheck(int color) {
    char k = pieceFor('K', color);
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++)
            if (board[r][c] == k) return isSquareAttacked(r, c, 1 - color);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Pseudo-legal movement                                               */
/* ------------------------------------------------------------------ */

static int isPathClear(int fr, int fc, int tr, int tc) {
    int sr = sgn(tr - fr), sc = sgn(tc - fc);
    int r = fr + sr, c = fc + sc;
    while (r != tr || c != tc) {
        if (board[r][c] != ' ') return 0;
        r += sr; c += sc;
    }
    return 1;
}

static int canCastle(int color, int side) {
    int row = (color == WHITE) ? 7 : 0;
    int idx = (color == WHITE ? 0 : 2) + (side == KS ? 0 : 1);
    int opp = 1 - color;
    if (!castlingRights[idx]) return 0;
    if (board[row][4] != pieceFor('K', color)) return 0;
    if (side == KS) {
        if (board[row][7] != pieceFor('R', color)) return 0;
        if (board[row][5] != ' ' || board[row][6] != ' ') return 0;
        if (isSquareAttacked(row, 4, opp) || isSquareAttacked(row, 5, opp) ||
            isSquareAttacked(row, 6, opp)) return 0;
    } else {
        if (board[row][0] != pieceFor('R', color)) return 0;
        if (board[row][1] != ' ' || board[row][2] != ' ' || board[row][3] != ' ') return 0;
        if (isSquareAttacked(row, 4, opp) || isSquareAttacked(row, 3, opp) ||
            isSquareAttacked(row, 2, opp)) return 0;
    }
    return 1;
}

/* Returns 0 invalid, 1 normal, 2 en passant, 3 castling */
static int isValidMove(int fr, int fc, int tr, int tc) {
    if (!onBoard(fr, fc) || !onBoard(tr, tc)) return 0;
    char p = board[fr][fc];
    if (p == ' ' || (fr == tr && fc == tc)) return 0;
    int color = colorOf(p);
    char t = board[tr][tc];
    if (t != ' ' && colorOf(t) == color) return 0;
    int dr = tr - fr, dc = tc - fc, adr = abs(dr), adc = abs(dc);

    switch (toupper((unsigned char)p)) {
    case 'P': {
        int dir = (color == WHITE) ? -1 : 1;
        int start = (color == WHITE) ? 6 : 1;
        if (dc == 0) {
            if (dr == dir && t == ' ') return 1;
            if (fr == start && dr == 2 * dir && t == ' ' && board[fr + dir][fc] == ' ') return 1;
            return 0;
        }
        if (adc == 1 && dr == dir) {
            if (t != ' ') return 1;                       /* capture (own colour excluded above) */
            if (tr == enPassantRow && tc == enPassantCol &&
                board[fr][tc] == pieceFor('P', 1 - color)) return 2;
        }
        return 0;
    }
    case 'N': return (adr == 2 && adc == 1) || (adr == 1 && adc == 2);
    case 'B': return adr == adc && isPathClear(fr, fc, tr, tc);
    case 'R': return ((fr == tr) != (fc == tc)) && isPathClear(fr, fc, tr, tc);
    case 'Q': return (adr == adc || (fr == tr) != (fc == tc)) && isPathClear(fr, fc, tr, tc);
    case 'K':
        if (adr <= 1 && adc <= 1) return 1;
        if (adr == 0 && adc == 2 && fc == 4 && fr == (color == WHITE ? 7 : 0))
            return canCastle(color, dc > 0 ? KS : QS) ? 3 : 0;
        return 0;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Make / unmake                                                       */
/* ------------------------------------------------------------------ */

static void clearRightsForSquare(int r, int c) {
    if (r == 7 && c == 7) castlingRights[0] = 0;
    if (r == 7 && c == 0) castlingRights[1] = 0;
    if (r == 0 && c == 7) castlingRights[2] = 0;
    if (r == 0 && c == 0) castlingRights[3] = 0;
}

static void makeMove(Move *m) {
    m->prevEnPassantRow = enPassantRow;
    m->prevEnPassantCol = enPassantCol;
    memcpy(m->prevCastlingRights, castlingRights, sizeof castlingRights);
    m->prevHalfmoveClock = halfmoveClock;

    int color = colorOf(m->movedPiece);
    int isPawn = toupper((unsigned char)m->movedPiece) == 'P';

    board[m->fromRow][m->fromCol] = ' ';
    if (m->enPassantCapture) board[m->capRow][m->capCol] = ' ';
    board[m->toRow][m->toCol] = m->promotion ? m->promotion : m->movedPiece;

    if (m->castling) {
        int row = m->toRow;
        if (m->castling == KS) { board[row][5] = board[row][7]; board[row][7] = ' '; }
        else                   { board[row][3] = board[row][0]; board[row][0] = ' '; }
    }

    if (toupper((unsigned char)m->movedPiece) == 'K') {
        castlingRights[color == WHITE ? 0 : 2] = 0;
        castlingRights[color == WHITE ? 1 : 3] = 0;
    }
    clearRightsForSquare(m->fromRow, m->fromCol);
    clearRightsForSquare(m->toRow, m->toCol);

    if (isPawn && abs(m->toRow - m->fromRow) == 2) {
        enPassantRow = (m->fromRow + m->toRow) / 2;
        enPassantCol = m->fromCol;
    } else {
        enPassantRow = enPassantCol = -1;
    }

    if (isPawn || m->capturedPiece != ' ') halfmoveClock = 0;
    else halfmoveClock++;
}

static void unmakeMove(Move *m) {
    board[m->fromRow][m->fromCol] = m->movedPiece;
    board[m->toRow][m->toCol] = ' ';
    board[m->capRow][m->capCol] = m->capturedPiece;
    if (m->castling) {
        int row = m->toRow;
        if (m->castling == KS) { board[row][7] = board[row][5]; board[row][5] = ' '; }
        else                   { board[row][0] = board[row][3]; board[row][3] = ' '; }
    }
    enPassantRow = m->prevEnPassantRow;
    enPassantCol = m->prevEnPassantCol;
    memcpy(castlingRights, m->prevCastlingRights, sizeof castlingRights);
    halfmoveClock = m->prevHalfmoveClock;
}

/* Returns 1 ok, 0 not a valid movement, -1 promotion piece needed/invalid */
static int buildMove(int fr, int fc, int tr, int tc, char promoChar, Move *m) {
    int kind = isValidMove(fr, fc, tr, tc);
    if (!kind) return 0;
    memset(m, 0, sizeof *m);
    m->fromRow = fr; m->fromCol = fc; m->toRow = tr; m->toCol = tc;
    m->movedPiece = board[fr][fc];
    m->capturedPiece = board[tr][tc];
    m->capRow = tr; m->capCol = tc;
    int color = colorOf(m->movedPiece);
    if (kind == 2) {
        m->enPassantCapture = 1;
        m->capRow = fr; m->capCol = tc;
        m->capturedPiece = board[fr][tc];
    }
    if (kind == 3) m->castling = (tc > fc) ? KS : QS;
    if (toupper((unsigned char)m->movedPiece) == 'P' && (tr == 0 || tr == 7)) {
        char u = (char)toupper((unsigned char)promoChar);
        if (!promoChar || !strchr("QRBN", u)) return -1;
        m->promotion = pieceFor(u, color);
    }
    return 1;
}

static int leavesKingSafe(Move *m) {
    int color = colorOf(m->movedPiece);
    makeMove(m);
    int ok = !isKingInCheck(color);
    unmakeMove(m);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Legal move generation                                               */
/* ------------------------------------------------------------------ */

static int generateLegalMoves(int color, Move *list) {
    int n = 0;
    for (int fr = 0; fr < 8; fr++)
        for (int fc = 0; fc < 8; fc++) {
            char p = board[fr][fc];
            if (p == ' ' || colorOf(p) != color) continue;
            for (int tr = 0; tr < 8; tr++)
                for (int tc = 0; tc < 8; tc++) {
                    if (!isValidMove(fr, fc, tr, tc)) continue;
                    int promo = toupper((unsigned char)p) == 'P' && (tr == 0 || tr == 7);
                    if (promo) {
                        for (const char *q = "QRBN"; *q; q++) {
                            Move m;
                            if (buildMove(fr, fc, tr, tc, *q, &m) == 1 && leavesKingSafe(&m))
                                list[n++] = m;
                        }
                    } else {
                        Move m;
                        if (buildMove(fr, fc, tr, tc, 0, &m) == 1 && leavesKingSafe(&m))
                            list[n++] = m;
                    }
                }
        }
    return n;
}

/* ------------------------------------------------------------------ */
/* Position key (for repetition)                                       */
/* ------------------------------------------------------------------ */

static int hasLegalEnPassant(void) {
    if (enPassantRow < 0) return 0;
    int color = whiteTurn ? WHITE : BLACK;
    int fr = (color == WHITE) ? enPassantRow + 1 : enPassantRow - 1;
    for (int dc = -1; dc <= 1; dc += 2) {
        int fc = enPassantCol + dc;
        if (!onBoard(fr, fc) || board[fr][fc] != pieceFor('P', color)) continue;
        Move m;
        if (buildMove(fr, fc, enPassantRow, enPassantCol, 0, &m) == 1 &&
            m.enPassantCapture && leavesKingSafe(&m)) return 1;
    }
    return 0;
}

static void makePositionKey(char *key) {
    int n = 0;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) key[n++] = board[r][c];
    key[n++] = whiteTurn ? 'w' : 'b';
    for (int i = 0; i < 4; i++) key[n++] = castlingRights[i] ? '1' : '0';
    key[n++] = hasLegalEnPassant() ? (char)('a' + enPassantCol) : '-';
    key[n] = 0;
}

static void recordPosition(void) { makePositionKey(posHistory[posCount++]); }

static int repetitionCount(void) {
    int cnt = 0;
    for (int i = 0; i < posCount; i++)
        if (!strcmp(posHistory[i], posHistory[posCount - 1])) cnt++;
    return cnt;
}

/* ------------------------------------------------------------------ */
/* Standard Algebraic Notation                                         */
/* ------------------------------------------------------------------ */

/* SAN without the + / # suffix. Must be called BEFORE the move is made. */
static void sanBase(const Move *m, char *out) {
    char sq[3];
    char *p = out;
    char piece = (char)toupper((unsigned char)m->movedPiece);
    int capture = m->capturedPiece != ' ';

    if (m->castling) { strcpy(out, m->castling == KS ? "O-O" : "O-O-O"); return; }

    if (piece == 'P') {
        if (capture) { *p++ = (char)('a' + m->fromCol); *p++ = 'x'; }
        squareName(m->toRow, m->toCol, sq);
        *p++ = sq[0]; *p++ = sq[1];
        if (m->promotion) { *p++ = '='; *p++ = (char)toupper((unsigned char)m->promotion); }
        *p = 0;
        return;
    }

    *p++ = piece;
    Move list[MAX_MOVES];
    int n = generateLegalMoves(colorOf(m->movedPiece), list);
    int amb = 0, sameFile = 0, sameRank = 0;
    for (int i = 0; i < n; i++) {
        const Move *o = &list[i];
        if (o->movedPiece == m->movedPiece && o->toRow == m->toRow && o->toCol == m->toCol &&
            (o->fromRow != m->fromRow || o->fromCol != m->fromCol)) {
            amb = 1;
            if (o->fromCol == m->fromCol) sameFile = 1;
            if (o->fromRow == m->fromRow) sameRank = 1;
        }
    }
    if (amb) {
        if (!sameFile)      *p++ = (char)('a' + m->fromCol);
        else if (!sameRank) *p++ = (char)('0' + (8 - m->fromRow));
        else { *p++ = (char)('a' + m->fromCol); *p++ = (char)('0' + (8 - m->fromRow)); }
    }
    if (capture) *p++ = 'x';
    squareName(m->toRow, m->toCol, sq);
    *p++ = sq[0]; *p++ = sq[1];
    *p = 0;
}

static char checkSuffix(Move *m) {
    int opp = 1 - colorOf(m->movedPiece);
    Move list[MAX_MOVES];
    char s = 0;
    makeMove(m);
    if (isKingInCheck(opp)) s = (generateLegalMoves(opp, list) == 0) ? '#' : '+';
    unmakeMove(m);
    return s;
}

/* ------------------------------------------------------------------ */
/* Game state                                                          */
/* ------------------------------------------------------------------ */

static void setResult(GameResult r, const char *msg) {
    gameResult = r;
    snprintf(resultMsg, sizeof resultMsg, "%s", msg);
}

static int calculateMaterial(int color) {
    int sum = 0;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++)
            if (board[r][c] != ' ' && colorOf(board[r][c]) == color) sum += pieceValue(board[r][c]);
    return sum;
}

static int insufficientMaterial(void) {
    int minors = 0, knights = 0, bishopSq[64], nb = 0;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            char u = (char)toupper((unsigned char)board[r][c]);
            if (u == 'P' || u == 'R' || u == 'Q') return 0;
            if (u == 'N') { minors++; knights++; }
            if (u == 'B') { minors++; bishopSq[nb++] = (r + c) % 2; }
        }
    if (minors <= 1) return 1;
    if (knights == 0) {
        for (int i = 1; i < nb; i++) if (bishopSq[i] != bishopSq[0]) return 0;
        return 1;            /* only same-coloured bishops: mate impossible */
    }
    return 0;
}

static int drawClaimable(void) { return repetitionCount() >= 3 || halfmoveClock >= 100; }

static void updateGameState(void) {
    Move list[MAX_MOVES];
    int side = whiteTurn ? WHITE : BLACK;
    int n = generateLegalMoves(side, list);
    int check = isKingInCheck(side);
    gameResult = PLAYING;
    resultMsg[0] = 0;
    if (n == 0) {
        if (check) setResult(CHECKMATE, side == WHITE ? "CHECKMATE - Black wins!" : "CHECKMATE - White wins!");
        else       setResult(STALEMATE, "STALEMATE - the game is a draw.");
    } else if (insufficientMaterial()) {
        setResult(DRAW_INSUFFICIENT, "DRAW - insufficient material.");
    } else if (repetitionCount() >= 5) {
        setResult(DRAW_FIVEFOLD, "DRAW - fivefold repetition.");
    } else if (halfmoveClock >= 150) {
        setResult(DRAW_75MOVE, "DRAW - 75-move rule.");
    } else if (moveCount >= MAX_PLY - 2) {
        setResult(DRAW_LIMIT, "DRAW - move limit reached.");
    }
}

static void commitMove(const Move *src) {
    Move m = *src;
    char san[24];
    sanBase(&m, san);
    char suf = checkSuffix(&m);
    if (suf) { size_t l = strlen(san); san[l] = suf; san[l + 1] = 0; }
    snprintf(notation[moveCount], sizeof notation[0], "%s", san);
    moveHistory[moveCount] = m;
    makeMove(&moveHistory[moveCount]);
    moveCount++;
    if (!whiteTurn) fullmoveNumber++;
    whiteTurn = !whiteTurn;
    recordPosition();
    updateGameState();
}

static int undoLastMove(void) {
    if (moveCount == 0) return 0;
    moveCount--;
    unmakeMove(&moveHistory[moveCount]);
    whiteTurn = !whiteTurn;
    if (!whiteTurn) fullmoveNumber--;
    posCount--;
    updateGameState();
    return 1;
}

/* ------------------------------------------------------------------ */
/* FEN                                                                 */
/* ------------------------------------------------------------------ */

static int loadFEN(const char *fen) {
    char nb[8][8];
    memset(nb, ' ', sizeof nb);
    const char *p = fen;
    int r = 0, c = 0, wk = 0, bk = 0;
    while (*p == ' ') p++;
    for (; *p && *p != ' '; p++) {
        if (*p == '/') { if (c != 8 || ++r > 7) return 0; c = 0; }
        else if (*p >= '1' && *p <= '8') { c += *p - '0'; if (c > 8) return 0; }
        else if (strchr("KQRBNPkqrbnp", *p)) {
            if (c > 7) return 0;
            if (*p == 'K') wk++;
            if (*p == 'k') bk++;
            if (toupper((unsigned char)*p) == 'P' && (r == 0 || r == 7)) return 0;
            nb[r][c++] = *p;
        } else return 0;
    }
    if (r != 7 || c != 8 || wk != 1 || bk != 1) return 0;

    char side[16] = "w", cast[16] = "-", ep[16] = "-";
    int hm = 0, fm = 1;
    sscanf(p, " %15s %15s %15s %d %d", side, cast, ep, &hm, &fm);
    if (strcmp(side, "w") && strcmp(side, "b")) return 0;

    /* snapshot for rollback */
    char oldBoard[8][8];
    int oldTurn = whiteTurn, oldRights[4], oldEpR = enPassantRow, oldEpC = enPassantCol;
    int oldHm = halfmoveClock, oldFm = fullmoveNumber;
    memcpy(oldBoard, board, sizeof board);
    memcpy(oldRights, castlingRights, sizeof castlingRights);

    memcpy(board, nb, sizeof board);
    whiteTurn = !strcmp(side, "w");
    castlingRights[0] = strchr(cast, 'K') != NULL;
    castlingRights[1] = strchr(cast, 'Q') != NULL;
    castlingRights[2] = strchr(cast, 'k') != NULL;
    castlingRights[3] = strchr(cast, 'q') != NULL;
    enPassantRow = enPassantCol = -1;
    if (ep[0] >= 'a' && ep[0] <= 'h' && (ep[1] == '3' || ep[1] == '6')) {
        enPassantCol = ep[0] - 'a';
        enPassantRow = 8 - (ep[1] - '0');
    }
    halfmoveClock = hm < 0 ? 0 : hm;
    fullmoveNumber = fm < 1 ? 1 : fm;

    /* the side NOT to move must not be in check */
    int notToMove = whiteTurn ? BLACK : WHITE;
    if (isKingInCheck(notToMove)) {
        memcpy(board, oldBoard, sizeof board);
        memcpy(castlingRights, oldRights, sizeof castlingRights);
        whiteTurn = oldTurn; enPassantRow = oldEpR; enPassantCol = oldEpC;
        halfmoveClock = oldHm; fullmoveNumber = oldFm;
        return 0;
    }

    moveCount = 0;
    posCount = 0;
    startsBlack = !whiteTurn;
    startFullmove = fullmoveNumber;
    recordPosition();
    updateGameState();
    return 1;
}

static void initGame(void) {
    loadFEN("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

static void printFEN(void) {
    for (int r = 0; r < 8; r++) {
        int empty = 0;
        for (int c = 0; c < 8; c++) {
            if (board[r][c] == ' ') { empty++; continue; }
            if (empty) { printf("%d", empty); empty = 0; }
            putchar(board[r][c]);
        }
        if (empty) printf("%d", empty);
        if (r < 7) putchar('/');
    }
    printf(" %c ", whiteTurn ? 'w' : 'b');
    int any = 0;
    if (castlingRights[0]) { putchar('K'); any = 1; }
    if (castlingRights[1]) { putchar('Q'); any = 1; }
    if (castlingRights[2]) { putchar('k'); any = 1; }
    if (castlingRights[3]) { putchar('q'); any = 1; }
    if (!any) putchar('-');
    if (enPassantRow >= 0) { char sq[3]; squareName(enPassantRow, enPassantCol, sq); printf(" %s", sq); }
    else printf(" -");
    printf(" %d %d\n", halfmoveClock, fullmoveNumber);
}

/* ------------------------------------------------------------------ */
/* Display                                                             */
/* ------------------------------------------------------------------ */

static void capturedBy(int capturer, char *out) {
    int n = 0;
    for (const char *t = "QRBNP"; *t; t++) {
        char target = pieceFor(*t, 1 - capturer);
        for (int i = 0; i < moveCount; i++)
            if (moveHistory[i].capturedPiece == target && n < 30) { out[n++] = target; out[n++] = ' '; }
    }
    out[n] = 0;
}

static void displayGame(void) {
    char lines[12][64], panel[12][64];
    memset(lines, 0, sizeof lines);
    memset(panel, 0, sizeof panel);

    int wm = calculateMaterial(WHITE), bm = calculateMaterial(BLACK);
    char capW[64], capB[64];
    capturedBy(WHITE, capW);
    capturedBy(BLACK, capB);

    printf("\n==================== CHESS ====================\n");
    printf(" WHITE  material %2d (%+d)  took: %s\n", wm, wm - bm, capW);
    printf(" BLACK  material %2d (%+d)  took: %s\n\n", bm, bm - wm, capB);

    snprintf(lines[0], sizeof lines[0], "     a b c d e f g h");
    snprintf(lines[1], sizeof lines[1], "   +-----------------+");
    for (int r = 0; r < 8; r++) {
        char row[48];
        int n = snprintf(row, sizeof row, " %d | ", 8 - r);
        for (int c = 0; c < 8; c++) {
            row[n++] = board[r][c] == ' ' ? '.' : board[r][c];
            if (c < 7) row[n++] = ' ';
        }
        row[n] = 0;
        snprintf(lines[2 + r], sizeof lines[0], "%.40s |", row);
    }
    snprintf(lines[10], sizeof lines[0], "   +-----------------+");
    snprintf(lines[11], sizeof lines[0], "     a b c d e f g h");

    snprintf(panel[0], sizeof panel[0], "   MOVE HISTORY");
    snprintf(panel[1], sizeof panel[1], "   WHITE       BLACK");
    int totalRows = (startsBlack + moveCount + 1) / 2;
    int first = totalRows > 9 ? totalRows - 9 : 0;
    for (int row = first, k = 2; row < totalRows && k <= 10; row++, k++) {
        int wp = 2 * row - startsBlack, bp = 2 * row + 1 - startsBlack;
        const char *ws = (wp >= 0 && wp < moveCount) ? notation[wp] : "...";
        const char *bs = (bp >= 0 && bp < moveCount) ? notation[bp] : "";
        snprintf(panel[k], sizeof panel[k], "  %3d. %-9s %-9s", startFullmove + row, ws, bs);
    }
    for (int k = 0; k < 12; k++) printf("%-28s%s\n", lines[k], panel[k]);
}

/* ------------------------------------------------------------------ */
/* Input                                                               */
/* ------------------------------------------------------------------ */

static int readLine(const char *prompt, char *buf, size_t sz) {
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(buf, (int)sz, stdin)) return 0;
    buf[strcspn(buf, "\r\n")] = 0;
    return 1;
}

static int askYesNo(const char *q) {
    char b[64];
    if (!readLine(q, b, sizeof b)) return 0;
    char *p = b;
    while (isspace((unsigned char)*p)) p++;
    return tolower((unsigned char)*p) == 'y';
}

static char askPromotion(void) {
    char b[64];
    for (;;) {
        if (!readLine("Promote to (Q/R/B/N): ", b, sizeof b)) return 'Q';
        char c = (char)toupper((unsigned char)b[0]);
        if (c && strchr("QRBN", c)) return c;
        printf("Please enter Q, R, B or N.\n");
    }
}

static void compactInput(const char *in, char *out, size_t sz) {
    size_t n = 0;
    for (; *in && n < sz - 1; in++)
        if (!isspace((unsigned char)*in)) out[n++] = *in;
    out[n] = 0;
}

static int parseCoordinate(const char *t, int *fr, int *fc, int *tr, int *tc,
                           char *promo, char *prefix) {
    size_t n = strlen(t), i = 0;
    *prefix = 0; *promo = 0;
    if (n >= 1 && strchr("KQRBNPkqrbnp", t[0]) &&
        !(t[0] >= 'a' && t[0] <= 'h' && n > 1 && isdigit((unsigned char)t[1]))) {
        *prefix = t[0]; i = 1;
    }
    if (n < i + 4) return 0;
    if (t[i] < 'a' || t[i] > 'h' || t[i+1] < '1' || t[i+1] > '8' ||
        t[i+2] < 'a' || t[i+2] > 'h' || t[i+3] < '1' || t[i+3] > '8') return 0;
    if (n == i + 5) {
        if (!strchr("QRBNqrbn", t[i+4])) return 0;
        *promo = (char)toupper((unsigned char)t[i+4]);
    } else if (n != i + 4) return 0;
    *fc = t[i] - 'a';     *fr = 8 - (t[i+1] - '0');
    *tc = t[i+2] - 'a';   *tr = 8 - (t[i+3] - '0');
    return 1;
}

/* Strip annotations so "Nxe5+" and "Ne5" compare equal; accept 0-0 / o-o */
static void normalizeSAN(const char *in, char *out) {
    size_t n = 0;
    for (; *in && n < 40; in++) {
        char ch = *in;
        if (strchr("+#!?=xX", ch)) continue;
        if (ch == '0' || ch == 'o') ch = 'O';
        out[n++] = ch;
    }
    out[n] = 0;
    if (n >= 2 && strchr("qrbn", out[n-1]) && isdigit((unsigned char)out[n-2]))
        out[n-1] = (char)toupper((unsigned char)out[n-1]);
}

static void processMoveInput(const char *input) {
    char s[96], coord[96];
    compactInput(input, s, sizeof s);
    int side = whiteTurn ? WHITE : BLACK;

    size_t cn = 0;
    for (const char *q = s; *q; q++) if (!strchr("-xX:=", *q)) coord[cn++] = *q;
    coord[cn] = 0;

    int fr, fc, tr, tc;
    char promo, prefix;
    if (parseCoordinate(coord, &fr, &fc, &tr, &tc, &promo, &prefix)) {
        char sq[3], dq[3];
        squareName(fr, fc, sq); squareName(tr, tc, dq);
        char p = board[fr][fc];
        if (p == ' ') { printf("There is no piece on %s.\n", sq); return; }
        if (colorOf(p) != side) { printf("The piece on %s belongs to your opponent.\n", sq); return; }
        if (prefix && toupper((unsigned char)prefix) != toupper((unsigned char)p)) {
            printf("The piece on %s is not a %c.\n", sq, toupper((unsigned char)prefix));
            return;
        }
        Move m;
        int r = buildMove(fr, fc, tr, tc, promo, &m);
        if (r == -1) { promo = askPromotion(); r = buildMove(fr, fc, tr, tc, promo, &m); }
        if (r != 1) { printf("The piece on %s cannot move to %s.\n", sq, dq); return; }
        if (!leavesKingSafe(&m)) { printf("Illegal move: your king would be in check.\n"); return; }
        commitMove(&m);
        return;
    }

    Move list[MAX_MOVES];
    int cnt = generateLegalMoves(side, list);
    char a1[48], a2[48];
    normalizeSAN(s, a1);
    if (!a1[0]) return;
    strcpy(a2, a1);
    if (islower((unsigned char)a2[0])) a2[0] = (char)toupper((unsigned char)a2[0]);

    int found = -1;
    for (int pass = 0; pass < 2 && found < 0; pass++)
        for (int i = 0; i < cnt; i++) {
            char b[32], nb[48];
            sanBase(&list[i], b);
            normalizeSAN(b, nb);
            if (!strcmp(nb, pass ? a2 : a1)) { found = i; break; }
        }

    if (found < 0) {                       /* "e8" without a promotion piece */
        for (int i = 0; i < cnt && found < 0; i++) {
            if (!list[i].promotion) continue;
            char b[32], nb[48];
            sanBase(&list[i], b);
            normalizeSAN(b, nb);
            nb[strlen(nb) - 1] = 0;
            if (!strcmp(nb, a1) || !strcmp(nb, a2)) {
                char pc = askPromotion();
                for (int j = 0; j < cnt; j++)
                    if (list[j].fromRow == list[i].fromRow && list[j].fromCol == list[i].fromCol &&
                        list[j].toRow == list[i].toRow && list[j].toCol == list[i].toCol &&
                        list[j].promotion == pieceFor(pc, side)) { found = j; break; }
            }
        }
    }

    if (found < 0) {
        printf("Illegal, ambiguous or unrecognised move \"%s\".\n"
               "Try SAN (Nf3, exd5, O-O, Rad1) or coordinates (e2e4). Type 'moves' to list legal moves.\n", input);
        return;
    }
    commitMove(&list[found]);
}

/* ------------------------------------------------------------------ */
/* perft (debug / self-test)                                           */
/* ------------------------------------------------------------------ */

static unsigned long long perft(int depth, int color) {
    Move list[MAX_MOVES];
    int n = generateLegalMoves(color, list);
    if (depth == 1) return (unsigned long long)n;
    unsigned long long total = 0;
    for (int i = 0; i < n; i++) {
        makeMove(&list[i]);
        total += perft(depth - 1, 1 - color);
        unmakeMove(&list[i]);
    }
    return total;
}

/* ------------------------------------------------------------------ */
/* Help and main loop                                                  */
/* ------------------------------------------------------------------ */

static void showHelp(void) {
    printf("\nMOVES   SAN: e4  Nf3  Bxc6  exd5  O-O  O-O-O  e8=Q  Rad1  R1d1  (+ and # optional)\n"
           "        Coordinates: e2e4   e2 e4   Pe2e4   e7e8q   P a7 a8 Q\n"
           "COMMANDS\n"
           "  moves     list all legal moves        undo     take back the last move\n"
           "  draw      claim (3-fold / 50-move) or offer a draw\n"
           "  resign    resign the game             new      start a new game\n"
           "  fen       print current FEN           fen <..> load a position\n"
           "  perft N   count positions to depth N  quit     leave\n"
           "Uppercase = White, lowercase = Black, '.' = empty square.\n");
}

int main(int argc, char **argv) {
    char line[256], cmd[256];
    initGame();
    if (argc > 1 && !loadFEN(argv[1])) printf("Invalid FEN - using the standard start position.\n");
    printf("Terminal Chess - type 'help' for commands.\n");

    for (;;) {
        displayGame();

        if (gameResult != PLAYING) {
            printf("\n*** %s ***\n", resultMsg);
            if (!readLine("[u]ndo last move, [n]ew game, [q]uit > ", line, sizeof line)) break;
            char *p = line;
            while (isspace((unsigned char)*p)) p++;
            char c = (char)tolower((unsigned char)*p);
            if (c == 'u') { if (!undoLastMove()) printf("Nothing to undo.\n"); }
            else if (c == 'n') initGame();
            else if (c == 'q') break;
            continue;
        }

        int side = whiteTurn ? WHITE : BLACK;
        printf("\nMove %d - %s to move", fullmoveNumber, side == WHITE ? "WHITE" : "BLACK");
        if (isKingInCheck(side)) printf("   ** CHECK **");
        printf("\n");
        if (repetitionCount() >= 3) printf("Threefold repetition - type 'draw' to claim a draw.\n");
        if (halfmoveClock >= 100) printf("50-move rule - type 'draw' to claim a draw.\n");

        if (!readLine("> ", line, sizeof line)) break;
        char *p = line;
        while (isspace((unsigned char)*p)) p++;
        if (!*p) continue;
        size_t len = strlen(p);
        while (len && isspace((unsigned char)p[len - 1])) p[--len] = 0;
        for (size_t i = 0; p[i] && i < sizeof cmd - 1; i++) { cmd[i] = (char)tolower((unsigned char)p[i]); cmd[i + 1] = 0; }

        if (!strcmp(cmd, "quit") || !strcmp(cmd, "exit") || !strcmp(cmd, "q")) break;
        else if (!strcmp(cmd, "help") || !strcmp(cmd, "?")) showHelp();
        else if (!strcmp(cmd, "new")) { if (askYesNo("Start a new game? (y/n) ")) initGame(); }
        else if (!strcmp(cmd, "undo")) { if (!undoLastMove()) printf("Nothing to undo.\n"); }
        else if (!strcmp(cmd, "resign")) {
            if (askYesNo("Really resign? (y/n) "))
                setResult(RESIGNED, side == WHITE ? "WHITE resigns - Black wins!" : "BLACK resigns - White wins!");
        }
        else if (!strcmp(cmd, "draw")) {
            if (drawClaimable()) setResult(DRAW_CLAIMED, "DRAW - claimed under the repetition / 50-move rule.");
            else if (askYesNo(side == WHITE ? "White offers a draw. Does Black accept? (y/n) "
                                            : "Black offers a draw. Does White accept? (y/n) "))
                setResult(DRAW_AGREED, "DRAW - agreed by both players.");
            else printf("Draw declined.\n");
        }
        else if (!strcmp(cmd, "moves")) {
            Move list[MAX_MOVES];
            int n = generateLegalMoves(side, list);
            printf("%d legal moves:", n);
            for (int i = 0; i < n; i++) {
                char b[32];
                sanBase(&list[i], b);
                char suf = checkSuffix(&list[i]);
                if (suf) { size_t l = strlen(b); b[l] = suf; b[l + 1] = 0; }
                printf("%s%s", (i % 10 == 0) ? "\n  " : " ", b);
            }
            printf("\n");
        }
        else if (!strcmp(cmd, "fen")) printFEN();
        else if (!strncmp(cmd, "fen ", 4)) {
            if (!loadFEN(p + 4)) printf("Invalid FEN.\n");
        }
        else if (!strncmp(cmd, "perft", 5)) {
            int d = atoi(cmd + 5);
            if (d < 1 || d > 6) { printf("Usage: perft 1..6\n"); continue; }
            clock_t t0 = clock();
            unsigned long long nodes = perft(d, side);
            printf("perft(%d) = %llu  (%.2fs)\n", d, nodes, (double)(clock() - t0) / CLOCKS_PER_SEC);
        }
        else processMoveInput(p);
    }
    printf("Goodbye.\n");
    return 0;
}
