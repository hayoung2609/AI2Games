// Clobber - 과제 5: Minimax + Alpha-Beta + Iterative Deepening
// 빌드: g++ -O2 -std=c++17 -o clobber clobber.cpp
#include <bits/stdc++.h>
using namespace std;
using Clock = chrono::steady_clock;

const int N = 8;                 // 보드 크기 (8x8)
const int WIN = 1000000;         // 이겼을 때 점수 — 평가 함수 값보다 훨씬 커야 함
const double TIME_LIMIT = 120.0; // 턴 제한 150ms, 안전 마진 30ms
const double FIRST_TIME = 500.0; // 첫 턴 제한 1000ms, perft 출력할 시간까지 넉넉하게
const int MAX_PLY = 64;          // 탐색 최대 깊이 (killer 배열 크기)

// 평가 함수 가중치 — 선형 결합: eval = sum w_i * f_i (강의 6쪽)
// 가중치는 진화 알고리즘 (1+1)-ES 로 튜닝함 (Evolutionary Algorithms 강의 16, 21쪽)
const int W_MOVES = 8;     // f1: 내 합법 수 - 상대 합법 수
const int W_ACTIVE = 8;    // f2: 움직일 수 있는 내 돌 - 움직일 수 있는 상대 돌
const int W_SAFE = 5;      // f3: 내 안전한 수 - 상대 안전한 수
const int W_TARGET = 19;   // f4: 내가 안전하게 잡을 수 있는 상대 돌 - 반대
const int W_DEFENDED = -14;// f5: 내 옆에 있지만 같은 편이 지켜 주는 상대 돌 - 반대

struct Move { int from, to; };   // 출발 칸, 도착 칸 번호 0..63 (번호 = 행*8 + 열, 0행 = 8번째 줄)

// ---------------- 비트보드 ----------------
// 64칸을 64비트 정수 하나로 표현. i번 비트가 1 이면 i번 칸에 돌이 있음
// popcount(1인 비트 개수)로 특징을 한 번에 셀 수 있어서 빠름 (강의 30쪽 ONBITS)
typedef unsigned long long U64;
const U64 FILE_A = 0x0101010101010101ULL;   // a열 (각 행의 0번 열)
const U64 FILE_H = 0x8080808080808080ULL;   // h열 (각 행의 7번 열)

// 모든 돌을 한 칸씩 밀어 놓은 비트보드
// 좌우로 밀 때는 끝 열 돌이 옆 행으로 넘어가지 않게 먼저 지워 줌
U64 up(U64 x)    { return x >> 8; }                 // 칸 i -> i-8 (위 행)
U64 down(U64 x)  { return x << 8; }                 // 칸 i -> i+8 (아래 행)
U64 left(U64 x)  { return (x & ~FILE_A) >> 1; }     // 칸 i -> i-1 (왼쪽 열)
U64 right(U64 x) { return (x & ~FILE_H) << 1; }     // 칸 i -> i+1 (오른쪽 열)
U64 neighbors(U64 x) { return up(x) | down(x) | left(x) | right(x); }  // 상하좌우 옆 칸 전부

int popcount(U64 x) { return __builtin_popcountll(x); }   // 1인 비트 개수 = 돌 개수
int lowestBit(U64 x) { return __builtin_ctzll(x); }      // 가장 낮은 1 비트의 번호 = 칸 번호

struct State {
    U64 w, b;                    // 흰 돌 위치, 검은 돌 위치

    U64 pieces(char player) const { return player == 'w' ? w : b; }

    // forward model 1: player 가 둘 수 있는 모든 수를 moves 에 넣고 개수 반환
    int legalMoves(char player, Move moves[]) const {
        U64 my = pieces(player), opp = (player == 'w') ? b : w;
        U64 movable = my & neighbors(opp);       // 옆에 상대 돌이 있는 내 돌만 움직일 수 있음
        int cnt = 0;
        while (movable) {
            int i = lowestBit(movable);          // 움직일 내 돌 하나 꺼냄
            movable &= movable - 1;              // 꺼낸 비트는 지움
            U64 targets = neighbors(1ULL << i) & opp;   // 이 돌 옆의 상대 돌 = 잡을 수 있는 돌
            while (targets) {
                int j = lowestBit(targets);
                targets &= targets - 1;
                moves[cnt++] = {i, j};           // i 에서 j 로 가서 잡는 수
            }
        }
        return cnt;
    }

    // forward model 2: 강의의 s.apply(move) — 원래 상태는 그대로 두고 새 상태를 만들어 반환
    State apply(const Move &m) const {
        State s = *this;
        U64 from = 1ULL << m.from, to = 1ULL << m.to;
        if (s.w & from) { s.w ^= from | to; s.b &= ~to; }   // 흰 돌이 이동, 도착 칸 검은 돌 제거
        else            { s.b ^= from | to; s.w &= ~to; }   // 검은 돌이 이동, 도착 칸 흰 돌 제거
        return s;
    }
};

char ME, OPP;                    // 내 색, 상대 색 ('w' 또는 'b')

// ---------------- 좌표 변환 (체스 표기 "e2e3") ----------------
// 칸 번호 -> "e2" 같은 이름. 0행이 8번째 줄이므로 줄 번호 = N - 행
string sqName(int i) {
    int r = i / N, c = i % N;
    string s;
    s += char('a' + c);
    s += char('0' + (N - r));
    return s;
}
string moveName(const Move &m) { return sqName(m.from) + sqName(m.to); }   // "출발칸도착칸"

// ---------------- 평가 함수 ----------------
// 특징 1 (f1): 합법 수 개수 차이
// 특징 2 (f2): "살아있는" 돌(옆에 상대 돌이 있는 돌) 개수 차이
//              옆에 상대 돌이 없는 돌은 다시는 못 움직이므로 쓸모가 없음
// 특징 3 (f3): "안전한 수" 개수 차이
//              안전한 수 = 잡은 뒤 도착 칸 옆에 다른 상대 돌이 없어서 바로 다시 잡히지 않는 수
// 특징 4 (f4): "안전한 목표" 돌 개수 차이
//              안전한 목표 = 같은 편 이웃이 없고 내 돌 옆에 있는 상대 돌
//              (f3 은 그런 수의 개수, f4 는 그런 상대 돌의 개수)
// 특징 5 (f5): "지켜지는 목표" 돌 개수 차이
//              지켜지는 목표 = 내 돌 옆에 있지만 같은 편 이웃도 있는 상대 돌
//              잡으면 다시 잡힐 수 있으므로 가중치가 음수

// 한 쪽(my) 기준으로 다섯 특징을 셈. 상대 기준은 my, opp 를 바꿔서 한 번 더 부름
void features(U64 my, U64 opp, int &moves, int &active, int &safe, int &target, int &defended) {
    // 합법 수 = 방향마다 "그 방향 옆에 상대 돌이 있는 내 돌" 수의 합
    moves = popcount(my & down(opp)) + popcount(my & up(opp))
          + popcount(my & right(opp)) + popcount(my & left(opp));
    active = popcount(my & neighbors(opp));   // 옆에 상대 돌이 하나라도 있는 내 돌
    U64 safeTarget = opp & ~neighbors(opp);   // 같은 편 이웃이 없는 상대 돌 (잡아도 반격 못 함)
    safe = popcount(my & down(safeTarget)) + popcount(my & up(safeTarget))
         + popcount(my & right(safeTarget)) + popcount(my & left(safeTarget));
    target = popcount(safeTarget & neighbors(my));                // 그중 내 돌 옆에 있는 것
    defended = popcount(opp & neighbors(opp) & neighbors(my));    // 내 돌 옆이지만 같은 편이 붙어 있는 것
}

// 항상 "나(ME)" 기준 점수. 클수록 나에게 좋음
int evaluate(const State &s) {
    int myMoves, myActive, mySafe, myTarget, myDef, oppMoves, oppActive, oppSafe, oppTarget, oppDef;
    features(s.pieces(ME), s.pieces(OPP), myMoves, myActive, mySafe, myTarget, myDef);
    features(s.pieces(OPP), s.pieces(ME), oppMoves, oppActive, oppSafe, oppTarget, oppDef);
    int f1 = myMoves - oppMoves;
    int f2 = myActive - oppActive;
    int f3 = mySafe - oppSafe;
    int f4 = myTarget - oppTarget;
    int f5 = myDef - oppDef;
    return W_MOVES * f1 + W_ACTIVE * f2 + W_SAFE * f3 + W_TARGET * f4 + W_DEFENDED * f5;
}

// ---------------- (1) perft ----------------
// depth 수만큼 뒀을 때 나올 수 있는 모든 수순의 개수 — forward model 검증용
long long perft(const State &s, char player, int depth) {
    Move moves[256];
    int n = s.legalMoves(player, moves);
    if (depth == 1) return n;                        // 마지막 깊이는 합법 수 개수만 세면 됨
    char next = (player == 'w') ? 'b' : 'w';
    long long total = 0;
    for (int i = 0; i < n; i++) total += perft(s.apply(moves[i]), next, depth - 1);
    return total;
}

// ---------------- (1) 기본 Minimax (alpha-beta 없음) ----------------
// 강의 5쪽 의사코드 그대로. MAX = 나, MIN = 상대
// 둘 수가 없는 쪽이 짐 (terminal). ply 를 더하고 빼서 빨리 이기는 수 / 늦게 지는 수를 고름
int minimax(const State &s, bool isMax, int depth, int ply) {
    Move moves[256];
    char player = isMax ? ME : OPP;
    int n = s.legalMoves(player, moves);
    if (n == 0) return isMax ? -WIN + ply : WIN - ply;   // 내 차례에 수가 없으면 패배, 상대면 승리
    if (depth == 0) return evaluate(s);

    if (isMax) {
        int score = -2 * WIN;
        for (int i = 0; i < n; i++) {
            int value = minimax(s.apply(moves[i]), false, depth - 1, ply + 1);
            if (value > score) score = value;            // 나는 최댓값을 고름
        }
        return score;
    } else {
        int score = 2 * WIN;
        for (int i = 0; i < n; i++) {
            int value = minimax(s.apply(moves[i]), true, depth - 1, ply + 1);
            if (value < score) score = value;            // 상대는 최솟값을 고름
        }
        return score;
    }
}

// ---------------- 시간 관리 ----------------
Clock::time_point turnStart;     // 이번 턴 입력을 다 읽은 시각
double timeLimit;                // 이번 턴에 쓸 수 있는 시간 (ms)
const int TIMEOUT = 1;           // 시간 초과 때 던지는 예외 값 (강의 16쪽: 예외로 깊은 재귀를 한 번에 빠져나옴)
long long nodes;                 // 이번 턴에 방문한 노드 수 (디버깅용)

double elapsed() { return chrono::duration<double, milli>(Clock::now() - turnStart).count(); }

// ---------------- (5) Killer heuristic ----------------
// 강의 18쪽: 깊이(ply)마다 컷오프를 낸 수 2개를 기억해 두고 형제 노드에서 먼저 시도
Move killer[MAX_PLY][2];

bool sameMove(const Move &a, const Move &b) { return a.from == b.from && a.to == b.to; }

// 컷오프를 낸 수 저장 — 새 킬러가 첫째, 원래 첫째는 둘째로 밀림
void storeKiller(int ply, const Move &m) {
    if (sameMove(killer[ply][0], m)) return;   // 이미 첫째 킬러면 그대로
    killer[ply][1] = killer[ply][0];
    killer[ply][0] = m;
}

// 킬러 수가 이 상태에서도 합법이면 맨 앞으로 옮김 (합법 수 목록에 있는지 확인 = 합법성 검사)
void orderMoves(Move moves[], int n, int ply) {
    int front = 0;
    for (int k = 0; k < 2; k++) {
        for (int i = front; i < n; i++) {
            if (sameMove(moves[i], killer[ply][k])) {
                swap(moves[i], moves[front]);
                front++;
                break;
            }
        }
    }
}

// ---------------- (2) Alpha-Beta (fail-hard) ----------------
// 강의 9쪽 의사코드. template 대신 bool isMax 로 MAX/MIN 구분
// alpha = 내가 보장받는 최소 점수, beta = 상대가 허락하는 최대 점수
int alphabeta(const State &s, bool isMax, int alpha, int beta, int depth, int ply) {
    nodes++;
    if ((nodes & 255) == 0 && elapsed() > timeLimit) throw TIMEOUT;   // 256 노드마다 시간 확인

    Move moves[256];
    char player = isMax ? ME : OPP;
    int n = s.legalMoves(player, moves);
    if (n == 0) return isMax ? -WIN + ply : WIN - ply;   // terminal
    if (depth == 0) return evaluate(s);

    orderMoves(moves, n, ply);                            // 킬러 수부터 보면 컷오프가 빨리 남

    if (isMax) {
        for (int i = 0; i < n; i++) {
            int value = alphabeta(s.apply(moves[i]), false, alpha, beta, depth - 1, ply + 1);
            if (value >= beta) { storeKiller(ply, moves[i]); return beta; }  // beta-cutoff: 상대가 이 가지를 안 고름
            if (value > alpha) alpha = value;                                // alpha 가 minimax 의 max 역할
        }
        return alpha;
    } else {
        for (int i = 0; i < n; i++) {
            int value = alphabeta(s.apply(moves[i]), true, alpha, beta, depth - 1, ply + 1);
            if (value <= alpha) { storeKiller(ply, moves[i]); return alpha; } // alpha-cutoff: 내가 이 가지를 안 고름
            if (value < beta) beta = value;                                   // beta 가 minimax 의 min 역할
        }
        return beta;
    }
}

// 루트: 내 수마다 alphabeta 를 돌려 가장 좋은 수의 위치(bestIndex)를 찾음
Move rootBest;   // 이번 반복에서 지금까지 끝까지 본 루트 수 중 최선 (시간 초과 대비용)

int searchRoot(const State &s, Move moves[], int n, int depth, int &bestIndex) {
    int alpha = -2 * WIN, beta = 2 * WIN;
    bestIndex = 0;
    for (int i = 0; i < n; i++) {
        int value = alphabeta(s.apply(moves[i]), false, alpha, beta, depth - 1, 1);
        if (value > alpha) { alpha = value; bestIndex = i; rootBest = moves[i]; }
    }
    return alpha;
}

// ---------------- (2) 정적 분석으로 기본 깊이 정하기 ----------------
// 강의 14쪽의 "ifology". 합법 수가 많을수록(분기 수가 클수록) 얕게 탐색
// 값은 CodinGame 서버 로그를 보고 기본 깊이가 시간 안에 끝나도록 맞춤
int staticDepth(const State &s) {
    Move tmp[256];
    int b = s.legalMoves(ME, tmp) + s.legalMoves(OPP, tmp);   // 양쪽 합법 수
    if (b > 100) return 3;
    if (b > 60)  return 4;
    if (b > 40)  return 5;
    if (b > 25)  return 6;
    if (b > 15)  return 7;
    if (b > 8)   return 8;
    return 10;
}

// ---------------- (3) Iterative Deepening ----------------
// 강의 15쪽: 기본 깊이부터 시작해서 시간이 남는 동안 깊이를 1씩 늘림
int totalExtraPlies = 0;   // 게임 시작부터 ID 로 더 탐색한 깊이의 합 (턴 메시지로 출력)

Move chooseMove(const State &s) {
    Move moves[256];
    int n = s.legalMoves(ME, moves);

    int baseDepth = staticDepth(s);
    int depth = baseDepth;
    int doneDepth = 0;          // 끝까지 탐색을 마친 가장 깊은 깊이
    Move best = moves[0];       // 최악의 경우를 대비한 기본값: 첫 번째 합법 수
    int bestScore = 0;
    rootBest = moves[0];

    while (true) {
        try {
            int bestIndex;
            int score = searchRoot(s, moves, n, depth, bestIndex);
            // 이번 반복을 끝까지 마쳤을 때만 최선수를 바꿈 (강의 16쪽: 덜 끝난 반복 값은 믿지 않음)
            best = moves[bestIndex];
            bestScore = score;
            doneDepth = depth;
            // 최선수를 맨 앞으로 — 다음 반복에서 먼저 탐색 (강의 17쪽 Reordering Root Moves)
            swap(moves[0], moves[bestIndex]);
        } catch (int e) {
            // 시간 초과: 직전 반복의 결과를 사용
            // 기본 깊이조차 못 끝냈다면, 그 반복에서 끝까지 본 루트 수 중 최선을 씀
            if (doneDepth == 0) best = rootBest;
            break;
        }
        if (bestScore >= WIN - MAX_PLY || bestScore <= -WIN + MAX_PLY) break;  // 승패가 확정되면 더 볼 필요 없음
        if (depth >= MAX_PLY - 1) break;
        depth++;
    }

    int extra = max(0, doneDepth - baseDepth);   // ID 덕분에 더 본 깊이
    totalExtraPlies += extra;
    cerr << "base " << baseDepth << " done " << doneDepth << " extra " << extra
         << " score " << bestScore << " nodes " << nodes << " time " << elapsed() << endl;
    return best;
}

// ---------------- 첫 턴 테스트: 초기 위치에서 perft 1~3 출력 ----------------
void firstTurnTests() {
    State init = {0, 0};
    for (int i = 0; i < N * N; i++) {
        int r = i / N, c = i % N;
        if ((r + c) % 2 == 0) init.w |= 1ULL << i;     // a8 은 흰 칸 -> 흰 돌
        else                  init.b |= 1ULL << i;     // 나머지 칸 -> 검은 돌
    }
    for (int d = 1; d <= 3; d++)
        cerr << "perft(" << d << ") = " << perft(init, 'w', d) << endl;
}

// ---------------- 입력 ----------------
// 보드 한 줄인지 확인 (길이 N, 'w' 'b' '.' 만 포함)
bool isBoardRow(const string &t) {
    if ((int)t.size() != N) return false;
    for (char ch : t) if (ch != 'w' && ch != 'b' && ch != '.') return false;
    return true;
}

int main() {
    int boardSize;
    string color;
    cin >> boardSize >> color;
    ME = color[0];
    OPP = (ME == 'w') ? 'b' : 'w';

    bool firstTurn = true;
    while (true) {
        State s = {0, 0};
        string token;
        int row = 0;
        // 보드 N 줄을 읽음 (보드 줄이 아닌 토큰은 건너뜀)
        while (row < N && (cin >> token)) {
            if (!isBoardRow(token)) continue;
            for (int c = 0; c < N; c++) {
                if (token[c] == 'w') s.w |= 1ULL << (row * N + c);
                if (token[c] == 'b') s.b |= 1ULL << (row * N + c);
            }
            row++;
        }
        if (row < N) break;     // 입력 끝
        string lastAction;      // 상대의 마지막 수 (첫 턴은 "null")
        int actionsCount;       // 이번 턴 내 합법 수 개수
        cin >> lastAction >> actionsCount;
        turnStart = Clock::now();
        timeLimit = firstTurn ? FIRST_TIME : TIME_LIMIT;
        nodes = 0;

        if (firstTurn) {
            firstTurnTests();
            // 기본 minimax 와 alpha-beta 가 같은 값을 주는지 확인 (깊이 2)
            // 깊이 3 minimax 는 가지치기가 없어서 첫 턴 시간을 넘김
            Move moves[256];
            int n = s.legalMoves(ME, moves);
            int mm = -2 * WIN;
            for (int i = 0; i < n; i++) mm = max(mm, minimax(s.apply(moves[i]), false, 1, 1));
            int bi;
            int ab = searchRoot(s, moves, n, 2, bi);
            cerr << "minimax(2) = " << mm << "  alphabeta(2) = " << ab
                 << "  time " << elapsed() << "ms" << endl;
        }

        Move m = chooseMove(s);
        cout << moveName(m) << " " << totalExtraPlies << endl;   // 수 + 메시지(ID 추가 깊이 합)
        firstTurn = false;
    }
}
