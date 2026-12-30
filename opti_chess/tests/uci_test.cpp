#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <gtest/gtest.h>
#include "board.h"
#include "puzzle.h"
#include "exploration.h"
#include "gui.h"
#include "uci.h"
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace std;

namespace {

// Field n (space-separated) of a FEN
string fen_field(const string& fen, int n) {
    istringstream iss(fen);
    string f;
    for (int i = 0; i <= n; i++) iss >> f;
    return f;
}

vector<string> toks(initializer_list<const char*> l) {
    return vector<string>(l.begin(), l.end());
}

}

TEST(Uci, MoveToUciBasics) {
    Board b;
    b.from_fen(UCI_START_FEN);
    Move m;
    ASSERT_TRUE(uci_to_move(b, "e2e4", m));
    EXPECT_EQ(move_to_uci(b, m), "e2e4");
    ASSERT_TRUE(uci_to_move(b, "g1f3", m));
    EXPECT_EQ(move_to_uci(b, m), "g1f3");
    EXPECT_FALSE(uci_to_move(b, "e2e5", m));
    EXPECT_FALSE(uci_to_move(b, "zz99", m));
}

TEST(Uci, RoundTripAllLegalMoves) {
    const char* fens[] = {
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "n1n5/PPPk4/8/8/8/8/4Kppp/5N1N b - - 0 1",
    };
    for (int f = 0; f < 2; f++) {
        Board b;
        b.from_fen(fens[f]);
        b.get_moves();
        vector<Move> moves(b._moves, b._moves + b._got_moves);
        set<string> seen;
        for (const Move& legal : moves) {
            string text = move_to_uci(b, legal);
            EXPECT_TRUE(seen.insert(text).second) << "duplicate " << text;
            Move back;
            ASSERT_TRUE(uci_to_move(b, text, back)) << text;
            EXPECT_EQ(move_to_uci(b, back), text);
            EXPECT_EQ(back.start_row, legal.start_row);
            EXPECT_EQ(back.start_col, legal.start_col);
            EXPECT_EQ(back.end_row, legal.end_row);
            EXPECT_EQ(back.end_col, legal.end_col);
        }
        if (f == 0) {
            EXPECT_TRUE(seen.count("e1g1"));
            EXPECT_TRUE(seen.count("e1c1"));
        } else {
            // Black pawns on f2/g2/h2 promote on rank 1: at least one pawn move has all four suffixes
            int best = 0;
            for (const char* base : {"g2g1", "g2f1", "g2h1", "h2h1", "h2g1", "f2f1", "f2g1", "f2e1"}) {
                int n = 0;
                for (char s : string("qrbn")) n += (int)seen.count(string(base) + s);
                if (n > best) best = n;
            }
            EXPECT_EQ(best, 4);
        }
    }
}

TEST(Uci, ApplyPositionStartposMoves) {
    string fen = uci_apply_position(toks({"position", "startpos", "moves", "e2e4", "e7e5", "g1f3"}), UCI_START_FEN);
    EXPECT_EQ(fen_field(fen, 0), "rnbqkbnr/pppp1ppp/8/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R");
    EXPECT_EQ(fen_field(fen, 1), "b");
}

TEST(Uci, ApplyPositionStopsAtIllegalMove) {
    vector<string> info;
    string fen = uci_apply_position(toks({"position", "startpos", "moves", "e2e4", "e2e4"}), UCI_START_FEN, &info);
    EXPECT_EQ(fen_field(fen, 0), "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR");
    ASSERT_EQ(info.size(), 1u);
    EXPECT_EQ(info[0], "info string illegal move e2e4");
}

TEST(Uci, ApplyPositionBadFenKeepsCurrent) {
    vector<string> info;
    EXPECT_EQ(uci_apply_position(toks({"position", "fen", "garbage"}), UCI_START_FEN, &info), UCI_START_FEN);
    ASSERT_EQ(info.size(), 1u);
    EXPECT_EQ(info[0], "info string bad fen");

    info.clear();
    EXPECT_EQ(uci_apply_position(toks({"position", "foo"}), UCI_START_FEN, &info), UCI_START_FEN);
    EXPECT_TRUE(info.empty());
}

TEST(Uci, ApplyPositionFenWithMoves) {
    string fen = uci_apply_position(
        toks({"position", "fen", "4k3/8/8/8/8/8/8/4K2R", "w", "K", "-", "0", "1", "moves", "e1g1"}), UCI_START_FEN);
    EXPECT_EQ(fen_field(fen, 0), "4k3/8/8/8/8/8/8/5RK1");
}

TEST(Uci, PositionReturnsRepetitionHistory) {
    RepetitionHistory history;
    string fen = uci_apply_position(
        toks({"position", "startpos", "moves", "g1f3", "g8f6", "f3g1", "f6g8", "g1f3", "g8f6", "f3g1", "f6g8"}),
        UCI_START_FEN, nullptr, &history);
    ASSERT_FALSE(history.empty());
    Board b;
    b.from_fen(fen);
    auto it = history.find(b._zobrist_key);
    ASSERT_NE(it, history.end());
    EXPECT_EQ(it->second, 3);
}

TEST(Uci, SearchSeesGameRepetition) {
    RepetitionHistory history;
    string fen = uci_apply_position(
        toks({"position", "fen", "k7/8/8/8/8/1q6/7K/8", "w", "-", "-", "0", "1", "moves",
            "h2g1", "a8b8", "g1h1", "b8a8", "h1g1", "a8b8", "g1h1", "b8a8"}),
        UCI_START_FEN, nullptr, &history);
    Board b;
    b.from_fen(fen);

    Puzzle p;
    p.fen = fen;
    p.category = PuzzleCategory::TACTIC;

    // Without the game history the engine sees a lost position (black up a queen)
    PuzzleResult r_fen_only = PuzzleRunner::run(p, BudgetMode::NODES, 3000.0);
    EXPECT_LT(r_fen_only.searched_eval_cp, -500);

    // With it, h1g1 makes the third occurrence: draw
    p.history = history;
    PuzzleResult r = PuzzleRunner::run(p, BudgetMode::NODES, 3000.0);
    EXPECT_EQ(move_to_uci(b, r.chosen_move), "h1g1");
    EXPECT_LT(abs(r.searched_eval_cp), 100);
}

// 4.6 (docs/ENGINE-FIX-0812.md): the budget must fit in the clock and follow movestogo
TEST(Uci, GoBudgetFitsTheClock) {
    // 1 s left, 3 s increment: winc/2 alone was 1.5 s, a loss on time
    UciBudget u = uci_go_budget(toks({"go", "wtime", "1000", "winc", "3000"}), true);
    EXPECT_EQ(u.mode, BudgetMode::TIME);
    EXPECT_LE(u.budget, 0.475 + 1e-9);

    // 30 ms left: the 50 ms floor overran the clock
    u = uci_go_budget(toks({"go", "btime", "30"}), false);
    EXPECT_LT(u.budget, 0.03);

    // 10 s for the last 5 moves of the control: 10 / (5 + 2), not 10 / 30
    u = uci_go_budget(toks({"go", "wtime", "10000", "movestogo", "5"}), true);
    EXPECT_NEAR(u.budget, 10.0 / 7.0, 1e-9);
}

// Card 1166: a clock "go" spends the GUI GrogrosZero time, time_to_play_move(clock, inc,
// grogros_time_share) * (1 + game advancement), capped by max_time_for_move
TEST(Uci, GoBudgetFollowsGrogrosZero) {
    // 15 min, no increment: 18 s, above the old 10 s cap
    UciBudget u = uci_go_budget(toks({"go", "wtime", "900000"}), true);
    EXPECT_EQ(u.mode, BudgetMode::TIME);
    EXPECT_NEAR(u.budget, 18.0, 1e-9);

    // 10 s + 0.1 s (match time control): 0.2 s + 0.075 s
    u = uci_go_budget(toks({"go", "btime", "10000", "binc", "100"}), false);
    EXPECT_NEAR(u.budget, 0.275, 1e-9);

    // Endgame (advancement 1) doubles the base: 3 min + 2 s gives 2 * (3.6 + 1.5) s
    u = uci_go_budget(toks({"go", "wtime", "180000", "winc", "2000"}), true, 1.0f);
    EXPECT_NEAR(u.budget, 10.2, 1e-9);

    // The doubled base is capped by max_time_for_move: 20 s + 5 s gives min(8.3, 2 + 3.75) s
    u = uci_go_budget(toks({"go", "wtime", "20000", "winc", "5000"}), true, 1.0f);
    EXPECT_NEAR(u.budget, 5.75, 1e-9);

    // Same values as the GUI helpers
    EXPECT_NEAR(uci_go_budget(toks({"go", "wtime", "300000", "winc", "3000"}), true).budget * 1000.0,
        min(static_cast<double>(time_to_play_move(300000, 3000, grogros_time_share)), max_time_for_move(300000, 3000)), 1e-6);
}

TEST(Uci, GoBudgetPrecedence) {
    UciBudget u = uci_go_budget(toks({"go", "nodes", "500", "movetime", "100"}), true);
    EXPECT_EQ(u.mode, BudgetMode::NODES);
    EXPECT_DOUBLE_EQ(u.budget, 500.0);

    u = uci_go_budget(toks({"go", "movetime", "250"}), true);
    EXPECT_EQ(u.mode, BudgetMode::TIME);
    EXPECT_NEAR(u.budget, 0.25, 1e-9);

    // GrogrosZero time (card 1166, 2026-12-11): 2 % of 60 s + 3/4 of 1 s (was 60/30 + 1/2 = 2.5 s)
    auto clock = toks({"go", "wtime", "60000", "btime", "1000", "winc", "1000", "binc", "0"});
    u = uci_go_budget(clock, true);
    EXPECT_EQ(u.mode, BudgetMode::TIME);
    EXPECT_NEAR(u.budget, 1.95, 1e-9);
    u = uci_go_budget(clock, false);
    EXPECT_EQ(u.mode, BudgetMode::TIME);
    EXPECT_NEAR(u.budget, 0.05, 1e-9);

    // No 10 s cap any more (card 1166): 2 % of one hour
    u = uci_go_budget(toks({"go", "wtime", "3600000"}), true);
    EXPECT_EQ(u.mode, BudgetMode::TIME);
    EXPECT_NEAR(u.budget, 72.0, 1e-9);

    u = uci_go_budget(toks({"go", "infinite"}), true);
    EXPECT_EQ(u.mode, BudgetMode::NODES);
    EXPECT_DOUBLE_EQ(u.budget, 20000.0);

    u = uci_go_budget(toks({"go"}), true);
    EXPECT_EQ(u.mode, BudgetMode::NODES);
    EXPECT_DOUBLE_EQ(u.budget, 2000.0);

    u = uci_go_budget(toks({"go", "depth", "12"}), true);
    EXPECT_EQ(u.mode, BudgetMode::NODES);
    EXPECT_DOUBLE_EQ(u.budget, 2000.0);

    u = uci_go_budget(toks({"go", "nodes", "abc"}), true);
    EXPECT_EQ(u.mode, BudgetMode::NODES);
    EXPECT_DOUBLE_EQ(u.budget, 2000.0);
}

TEST(Uci, ScoreCpAndMate) {
    Board w;
    w.from_fen("r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4");
    EXPECT_EQ(uci_score(w, 48), "cp 48");
    EXPECT_EQ(uci_score(w, 99900000), "mate 1");
    EXPECT_EQ(uci_score(w, 99600000), "mate 4");

    Board bl;
    bl.from_fen("r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR b KQkq - 4 4");
    EXPECT_EQ(uci_score(bl, 48), "cp -48");
}

// Tree mode (g_runner_use_dag off): no node is published in the DAG node map
TEST(Uci, RunnerTreeModeKeepsNodeMapEmpty) {
    Puzzle p;
    p.fen = "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3";
    p.category = PuzzleCategory::TACTIC;
    const bool prev = g_runner_use_dag;
    g_runner_use_dag = true;
    PuzzleRunner::run(p, BudgetMode::NODES, 300.0);
    const size_t dag_nodes = node_map.size();
    g_runner_use_dag = false;
    PuzzleRunner::run(p, BudgetMode::NODES, 300.0);
    const size_t tree_nodes = node_map.size();
    g_runner_use_dag = prev;
    EXPECT_GT(dag_nodes, 0u);
    EXPECT_EQ(tree_nodes, 0u);
}

// Games are played in DAG mode by default, in the runner (UCI go) and in the GUI
TEST(Uci, GamesUseTheDagByDefault) {
    EXPECT_TRUE(g_runner_use_dag);
    EXPECT_TRUE(main_GUI._tt_node_dag);
}

// A timed DAG search refreshes the graph values periodically, not after every
// iteration (a full refresh per iteration made game searches quadratic)
TEST(Uci, RunnerTimeModeRefreshesDagPeriodically) {
    Puzzle p;
    p.fen = "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3";
    p.category = PuzzleCategory::TACTIC;
    const bool prev = g_runner_use_dag;
    g_runner_use_dag = true;
    const long long before = g_dag_refresh_count;
    PuzzleRunner::run(p, BudgetMode::TIME, 0.5);
    const long long refreshes = g_dag_refresh_count - before;
    g_runner_use_dag = prev;
    EXPECT_GE(refreshes, 1);
    EXPECT_LE(refreshes, 10);
}

uint64_t dag_key_of(const Board& b); // exploration_diag.cpp

// A node_map entry whose live node holds another position (a recycled slot reused
// before its stale entry was erased) must not be linked as the child
TEST(Uci, DagNodeMapEntryOfAnotherPositionIsNotLinked) {
    static Evaluator evaluator;
    reset_search_state();
    const bool prev = g_tt_node_dag;
    g_tt_node_dag = true;
    Board start;
    start.from_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    Move e4, d4;
    ASSERT_TRUE(uci_to_move(start, "e2e4", e4));
    ASSERT_TRUE(uci_to_move(start, "d2d4", d4));
    Board after_e4;
    after_e4.copy_data(start, false, false);
    after_e4.make_move(e4, false, true);
    // Decoy: a live node of the position after d2d4, registered under the e2e4 key
    Board* decoy_board = monte_board_buffer.get_first_free_board();
    ASSERT_TRUE(decoy_board != nullptr);
    decoy_board->copy_data(start, false, false);
    decoy_board->_is_active = true;
    decoy_board->make_move(d4, false, true);
    Node* decoy = monte_node_buffer.get_first_free_node();
    ASSERT_TRUE(decoy != nullptr);
    decoy->reset(false);
    decoy->_board = decoy_board;
    decoy->_is_active = true;
    node_map[dag_key_of(after_e4)] = decoy;

    Node root(&start);
    root.grogros_zero(&monte_board_buffer, &evaluator, 0.005, 5.0, 1.10, 60, 10);
    const auto it = root._children.find(e4);
    ASSERT_TRUE(it != root._children.end());
    g_tt_node_dag = prev;
    EXPECT_NE(it->second._node, decoy);
    EXPECT_EQ(it->second._node->_board->_zobrist_key, after_e4._zobrist_key);
}

// Batch callers (GUI worker) can skip the end-of-call refresh while it is not due
TEST(Uci, DagFinalRefreshCanBeDeferred) {
    Puzzle p;
    p.fen = "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3";
    p.category = PuzzleCategory::TACTIC;
    const bool prev = g_runner_use_dag;
    g_runner_use_dag = true;
    // 200 nodes: below the 256-iteration refresh period, so only the final refresh can fire
    const long long before = g_dag_refresh_count;
    PuzzleRunner::run(p, BudgetMode::NODES, 200.0);
    const long long with_final = g_dag_refresh_count - before;
    g_dag_skip_final_refresh = true;
    PuzzleRunner::run(p, BudgetMode::NODES, 200.0);
    g_dag_skip_final_refresh = false;
    const long long deferred = g_dag_refresh_count - before - with_final;
    g_runner_use_dag = prev;
    EXPECT_EQ(with_final, 1);
    EXPECT_EQ(deferred, 0);
}

// The move "go" answers (cmd_go in cli.cpp): "0000" unless the searched move is legal
static string searched_bestmove(const string& fen, const PuzzleResult& r) {
    Board b;
    b.from_fen(fen);
    Move legal;
    string want = move_to_uci(b, r.chosen_move);
    return uci_to_move(b, want, legal) ? want : "0000";
}

// A claimable draw as root (50-move clock or threefold) must still get a legal move
TEST(Uci, ClaimableDrawRootStillGetsAMove) {
    // Halfmove clock 141 in the FEN, empty history
    string fen = "8/8/1k6/1p2K3/1P6/8/8/8 w - - 141 111";
    RepetitionHistory history;
    uci_reopen_claimable_draw(fen, history);
    Puzzle p;
    p.fen = fen;
    p.history = history;
    p.category = PuzzleCategory::TACTIC;
    PuzzleResult r = PuzzleRunner::run(p, BudgetMode::NODES, 200.0);
    EXPECT_NE(searched_bestmove(fen, r), "0000");

    // Third occurrence of the start position through the move list
    RepetitionHistory threefold;
    string root = uci_apply_position(
        toks({"position", "startpos", "moves", "g1f3", "g8f6", "f3g1", "f6g8", "g1f3", "g8f6", "f3g1", "f6g8"}),
        UCI_START_FEN, nullptr, &threefold);
    uci_reopen_claimable_draw(root, threefold);
    Puzzle q;
    q.fen = root;
    q.history = threefold;
    q.category = PuzzleCategory::TACTIC;
    PuzzleResult s = PuzzleRunner::run(q, BudgetMode::NODES, 200.0);
    EXPECT_NE(searched_bestmove(root, s), "0000");
}

// A TIME budget shorter than the first completed iteration must still return a legal move
// (separate trees, 2 threads: the merge of empty trees gave a null move, UCI answered 0000)
TEST(Uci, ShortTimeBudgetAlwaysGivesALegalMove) {
    // Restores OPTI_THREADS on scope exit, also when an assertion fails
    struct ThreadsEnv {
        ThreadsEnv() { _putenv_s("OPTI_THREADS", "2"); }
        ~ThreadsEnv() { _putenv_s("OPTI_THREADS", ""); }
    } env;
    const char* fens[] = {
        "r1bq1rk1/pp2bppp/2n1pn2/3p4/2PP4/2N1PN2/PP3PPP/R2QKB1R w KQ - 0 8",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "5rk1/1bq2p2/ppn1NRp1/2p4p/2P4Q/NP2P1P1/P6r/R4K2 w - - 0 21",
        "r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5Q2/PPPP1PPP/RNB1K1NR w KQkq - 4 4",
        UCI_START_FEN.c_str(),
    };
    int nulls = 0;
    for (int round = 0; round < 6; round++) {
        for (const char* fen : fens) {
            Puzzle p;
            p.fen = fen;
            p.category = PuzzleCategory::TACTIC;
            const PuzzleResult r = PuzzleRunner::run(p, BudgetMode::TIME, 0.002);
            Board b;
            b.from_fen(fen);
            b.get_moves();
            bool legal = false;
            for (int i = 0; i < b._got_moves; i++)
                if (b._moves[i] == r.chosen_move) legal = true;
            if (!legal) nulls++;
            EXPECT_TRUE(legal) << fen << " round " << round;
        }
    }
    EXPECT_EQ(nulls, 0);
}

// A flag left set by an aborted TIME search must not stop a later NODES search
TEST(Uci, NodesSearchIgnoresAStaleAbortFlag) {
    // Clears the flag on scope exit, also when an assertion fails
    struct AbortGuard {
        ~AbortGuard() { g_search_abort = false; }
    } guard;
    g_search_abort = true;
    Puzzle p;
    p.fen = UCI_START_FEN;
    p.category = PuzzleCategory::TACTIC;
    const PuzzleResult r = PuzzleRunner::run(p, BudgetMode::NODES, 200.0);
    EXPECT_GT(r.iterations, 1);
    Board b;
    b.from_fen(UCI_START_FEN);
    b.get_moves();
    bool legal = false;
    for (int i = 0; i < b._got_moves; i++)
        if (b._moves[i] == r.chosen_move) legal = true;
    EXPECT_TRUE(legal);
}
