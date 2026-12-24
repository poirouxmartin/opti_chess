#include "board.h"
#include "puzzle.h"
#include "exploration.h"
#include "zobrist.h"
#include "uci.h"
#include <chrono>
#include <climits>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cstdlib>
#include <cstdint>

using namespace std;

static int usage() {
    cerr << "usage: opti_chess_cli perft <depth> [fen...]\n"
         << "       opti_chess_cli perft-bulk <depth> [fen...]\n"
         << "       opti_chess_cli divide <depth> [fen...]\n"
         << "       opti_chess_cli perft-suite [quick|full] [bulk]\n"
         << "       opti_chess_cli bench [iterations]\n"
         << "       opti_chess_cli uci\n"
         << "       opti_chess_cli search <iterations> [fen...]   (OPTI_NO_DAG=1: tree mode)\n"
         << "       opti_chess_cli solve <max_iterations> <uci,uci|-> <min_value> <fen...>   (winning moves | - = side to move lost)\n"
         << "       opti_chess_cli absolve <max_depth> <fen...>   (experimental alpha-beta + TT)\n";
    return 2;
}

static double now_s() {
    return chrono::duration<double>(chrono::steady_clock::now().time_since_epoch()).count();
}

// Joins argv[from..] into a FEN, start position if none given
static string fen_from_args(int argc, char** argv, int from) {
    string fen;
    for (int i = from; i < argc; i++) {
        if (!fen.empty()) fen += ' ';
        fen += argv[i];
    }
    return fen.empty() ? UCI_START_FEN : fen;
}

static int cmd_perft(int argc, char** argv, bool bulk) {
    if (argc < 3) return usage();
    int depth = (int)strtoll(argv[2], nullptr, 10);
    Board b;
    b.from_fen(fen_from_args(argc, argv, 3));
    if (!b.fen_ok()) { cerr << "bad fen\n"; return 2; }
    double t0 = now_s();
    long long n = bulk ? b.count_nodes_bulk(depth) : b.count_nodes_at_depth(depth, false);
    double ms = (now_s() - t0) * 1000.0;
    cout << "nodes=" << n << " time_ms=" << fixed << setprecision(1) << ms
         << " mnps=" << setprecision(2) << (ms > 0 ? n / ms / 1000.0 : 0.0) << endl;
    return 0;
}

static int cmd_divide(int argc, char** argv) {
    if (argc < 3) return usage();
    int depth = (int)strtoll(argv[2], nullptr, 10);
    string fen = fen_from_args(argc, argv, 3);
    Board b;
    b.from_fen(fen);
    if (!b.fen_ok()) { cerr << "bad fen\n"; return 2; }
    b.get_moves();
    long long total = 0;
    for (int i = 0; i < b._got_moves; i++) {
        Move m = b._moves[i];
        string uci = move_to_uci(b, m);
        // Depth-1 count from a fresh board; depth 1 is one leaf per move
        long long n = 1;
        if (depth > 1) {
            Board c;
            c.from_fen(fen);
            c.make_move(m);
            n = c.count_nodes_at_depth(depth - 1, false);
        }
        total += n;
        cout << uci << ": " << n << endl;
    }
    cout << "total=" << total << endl;
    return 0;
}

struct SuiteRow {
    const char* name;
    const char* fen;
    int quick_depth;
    long long quick_nodes;
    int full_depth;
    long long full_nodes;
};

static const SuiteRow SUITE[] = {
    {"startpos", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 5, 4865609, 6, 119060324},
    {"kiwipete", "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 4, 4085603, 5, 193690690},
    {"pos3", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 5, 674624, 6, 11030083},
    {"pos4", "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 4, 422333, 5, 15833292},
    {"pos5", "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 4, 2103487, 5, 89941194},
    {"pos6", "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10", 4, 3894594, 5, 164075551},
    {"storm", "n1n5/PPPk4/8/8/8/8/4Kppp/5N1N b - - 0 1", 4, 182838, 5, 3605103},
};

static int cmd_suite(int argc, char** argv) {
    bool full = false;
    if (argc > 2) {
        string mode = argv[2];
        if (mode == "full") full = true;
        else if (mode != "quick") return usage();
    }
    bool bulk = false;
    if (argc > 3) {
        if (string(argv[3]) == "bulk") bulk = true;
        else return usage();
    }
    cout << "mode: " << (bulk ? "bulk counting" : "copy-make") << endl;
    const int rows = (int)(sizeof(SUITE) / sizeof(SUITE[0]));
    int ok = 0;
    long long total_nodes = 0;
    double total_ms = 0.0;
    cout << left << setw(10) << "name" << right << setw(4) << "d" << setw(14) << "nodes"
         << setw(14) << "expected" << setw(6) << "ok" << setw(12) << "ms" << setw(10) << "Mnps" << endl;
    for (const SuiteRow& r : SUITE) {
        int depth = full ? r.full_depth : r.quick_depth;
        long long expected = full ? r.full_nodes : r.quick_nodes;
        Board b;
        b.from_fen(r.fen);
        double t0 = now_s();
        long long n = bulk ? b.count_nodes_bulk(depth) : b.count_nodes_at_depth(depth, false);
        double ms = (now_s() - t0) * 1000.0;
        bool good = n == expected;
        if (good) ok++;
        total_nodes += n;
        total_ms += ms;
        cout << left << setw(10) << r.name << right << setw(4) << depth << setw(14) << n
             << setw(14) << expected << setw(6) << (good ? "OK" : "FAIL")
             << fixed << setw(12) << setprecision(1) << ms
             << setw(10) << setprecision(2) << (ms > 0 ? n / ms / 1000.0 : 0.0) << endl;
    }
    cout << "TOTAL nodes=" << total_nodes << " time_ms=" << fixed << setprecision(1) << total_ms
         << " mnps=" << setprecision(2) << (total_ms > 0 ? total_nodes / total_ms / 1000.0 : 0.0) << endl;
    cout << "RESULT: " << ok << "/" << rows << " OK" << endl;
    return ok == rows ? 0 : 1;
}

static int cmd_bench(int argc, char** argv) {
    long long iters = 2000;
    if (argc > 2) {
        iters = strtoll(argv[2], nullptr, 10);
        if (iters <= 0) return usage();
    }
    static const char* FENS[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
        "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
        "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
        "r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4",
        "8/8/8/3k4/8/1PK5/8/8 w - - 5 17",
        "2rq1rk1/1p2bpp1/p1n2n1p/3pNb2/2pP1P2/P1N1PBB1/1P4PP/R2Q1RK1 w - - 0 1",
    };
    const int count = (int)(sizeof(FENS) / sizeof(FENS[0]));
    // "bench <iters> reverse": same searches in reverse order, same signature expected
    const bool reverse = argc > 3 && string(argv[3]) == "reverse";
    string keys[sizeof(FENS) / sizeof(FENS[0])];
    long long sum_nodes = 0;
    double sum_ms = 0.0;
    for (int k = 0; k < count; k++) {
        const int i = reverse ? count - 1 - k : k;
        Puzzle p;
        p.fen = FENS[i];
        p.category = PuzzleCategory::TACTIC;
        double t0 = now_s();
        PuzzleResult r = PuzzleRunner::run(p, BudgetMode::NODES, (double)iters);
        double ms = (now_s() - t0) * 1000.0;
        Board b;
        b.from_fen(FENS[i]);
        string uci = move_to_uci(b, r.chosen_move);
        cout << i << " bestmove=" << uci << " eval=" << r.actual_eval_cp << " iters=" << r.iterations
             << " nodes=" << r.total_nodes << " ms=" << fixed << setprecision(1) << ms << endl;
        sum_nodes += r.total_nodes;
        sum_ms += ms;
        keys[i] = uci + to_string(r.total_nodes);
    }
    // Hash of bestmove followed by node count, per position, in position order
    uint64_t hash = 1469598103934665603ULL; // FNV-1a 64-bit offset basis
    for (int i = 0; i < count; i++)
        for (char c : keys[i]) {
            hash ^= (unsigned char)c;
            hash *= 1099511628211ULL;
        }
    // Same source, other compiler = other search trajectory on long runs (Fine #70 S4 flips between
    // MSVC 14.51 and 14.52) while this short bench may keep its signature: record the toolset.
#ifdef _MSC_FULL_VER
    cout << "compiler=MSVC " << _MSC_FULL_VER << endl;
#endif
    cout << "total nodes=" << sum_nodes << " ms=" << fixed << setprecision(1) << sum_ms
         << " nodes/s=" << setprecision(0) << (sum_ms > 0 ? sum_nodes / (sum_ms / 1000.0) : 0.0) << endl;
    cout << "signature=" << hex << setw(16) << setfill('0') << hash << dec << setfill(' ') << endl;
    if (g_qstats_on)
        dump_qstats(); // OPTI_QSTATS: quiescence exit census
    return 0;
}

static void cmd_go(const vector<string>& tok, const string& fen, const RepetitionHistory& hist) {
    // Tree mode for games unless OPTI_DAG=1 (see g_runner_use_dag in puzzle.h)
    g_runner_use_dag = getenv("OPTI_DAG") != nullptr;
    Board b;
    b.from_fen(fen);
    bool white = b._player;

    string root_fen = fen;
    RepetitionHistory root_hist = hist;
    uci_reopen_claimable_draw(root_fen, root_hist);
    Puzzle p;
    p.fen = root_fen;
    p.history = root_hist;
    p.category = PuzzleCategory::TACTIC;
    b.game_advancement(); // the GUI GrogrosZero time grows with it
    UciBudget ub = uci_go_budget(tok, white, b._adv);

    PuzzleResult r = PuzzleRunner::run(p, ub.mode, ub.budget);
    // Searched value (actual_eval_cp is the root static eval)
    long long ms = (long long)(r.time_s * 1000.0 + 0.5);
    cout << "info nodes " << r.total_nodes << " time " << ms << " score " << uci_score(b, r.searched_eval_cp) << endl;

    // Chosen move must be among the legal moves, otherwise 0000
    string best = "0000";
    Move legal;
    string want = move_to_uci(b, r.chosen_move);
    if (uci_to_move(b, want, legal)) best = want;
    cout << "bestmove " << best << endl;
}

// DAG counters (exploration_diag.cpp)
extern thread_local long long g_dag_link_hits;
extern thread_local long long g_dag_link_misses;
extern thread_local long long g_dag_recheck_hits;
extern long long g_parent_ref_drops;

// Searches a FEN like PuzzleRunner NODES mode (DAG on unless OPTI_NO_DAG) and
// prints the SEARCHED root value (white POV), not the static eval, at 10 steps (OPTI_SEARCH_STEPS)
static int cmd_search(int argc, char** argv) {
    if (argc < 3) return usage();
    const int iters = atoi(argv[2]);
    const string fen = fen_from_args(argc, argv, 3);
    static Evaluator evaluator;
    reset_search_state();
    g_tt_node_dag = getenv("OPTI_NO_DAG") == nullptr;
    g_tt_main_search = getenv("OPTI_TT_MAIN") != nullptr;

    Board b;
    b.from_fen(fen);
    Node root(&b);
    const double t0 = now_s();
    int done = 0;
    // OPTI_SEARCH_STEPS=n: n progress lines instead of 10 (value stability traces)
    const char* steps_env = getenv("OPTI_SEARCH_STEPS");
    const int steps = steps_env != nullptr && atoi(steps_env) > 0 ? atoi(steps_env) : 10;
    for (int step = 1; step <= steps; step++) {
        const int target = (int)((long long)iters * step / steps);
        if (target > done)
            root.grogros_zero(&monte_board_buffer, &evaluator, 0.005, 5.0, 1.10, target - done, 10, nullptr, nullptr, 0);
        done = target;
        const Move bm = root.get_most_explored_child_move();
        // GUI header rule (TreeSnapshot::display_evaluation): deep value of the best-score child
        const Move hm = root.get_best_score_move(0.005, 5.0);
        const auto hit = hm.is_null_move() ? root._children.end() : root._children.find(hm);
        const int header = hit != root._children.end() && hit->second._node ? hit->second._node->_deep_evaluation._value : root._deep_evaluation._value;
        cout << "iters " << done
             << " ms " << (long long)((now_s() - t0) * 1000.0)
             << " boards " << (monte_board_buffer._length - (int)monte_board_buffer._free_indices.size())
             << " value " << root._deep_evaluation._value
             << " best " << (bm.is_null_move() ? string("0000") : move_to_uci(b, bm))
             << " depth " << root.get_main_depth(0.005, 5.0)
             << " pruned " << g_pruned_nodes
             << " map " << node_map.size() << " hits " << g_dag_link_hits << " misses " << g_dag_link_misses
             << " reps " << g_dag_recheck_hits
             << " proven " << (int)root._proven
             << " header " << header << " hbest " << (hm.is_null_move() ? string("0000") : move_to_uci(b, hm))
             << " kids " << root.children_count() << "/" << (int)b._got_moves
             << " static " << root._static_evaluation._value << endl;
    }
    // OPTI_SEARCH_CENSUS=1: read-only iterative DFS over the explored graph.
    // Key = board->_zobrist_key, the same key node_map is indexed with (exploration_diag.cpp:1079, 1248, 1270).
    const char* census_env = getenv("OPTI_SEARCH_CENSUS");
    if (census_env != nullptr && string(census_env) == "1") {
        unordered_set<Node*> visited;
        unordered_map<uint64_t, int> nodes_per_key;
        int terminal = 0;
        int maxdepth = 0;
        int fifty_term = 0, fifty_shared = 0, term_draw = 0, max_clock = 0;
        int refs_full = 0, pc_over = 0;
        int ply_hist[64] = {};
        int expanded = 0, stale_low = 0, stale_high = 0, with_path = 0;
        vector<pair<Node*, int>> stack;
        stack.push_back({ &root, 0 });
        while (!stack.empty()) {
            const pair<Node*, int> top = stack.back();
            stack.pop_back();
            Node* n = top.first;
            if (!visited.insert(n).second) continue;
            if (top.second > maxdepth) maxdepth = top.second;
            if (n->_is_terminal) terminal++;
            if (n->_n_parent_refs == Node::max_parent_refs) refs_full++;
            if (n->_parent_count > Node::max_parent_refs) pc_over++;
            if (n->_board != nullptr) max_clock = max(max_clock, (int)n->_board->_half_moves_count);
            if (n->_is_terminal && n->_board != nullptr) {
                if (n->_board->_half_moves_count >= max_half_moves) {
                    fifty_term++;
                    if (n->_parent_count > 1) fifty_shared++;
                }
                if (n->_board->_game_over_value == draw) term_draw++;
            }
            nodes_per_key[n->_board != nullptr ? n->_board->_zobrist_key : 0]++;
            // True game-ply distance from the root (DFS labels overcount in a DAG)
            if (n->_board != nullptr) {
                const int d = (2 * n->_board->_moves_count + !n->_board->_player) - (2 * b._moves_count + !b._player);
                if (d >= 0 && d < 64) ply_hist[d]++;
            }
            // Stale value: stored value differs from the best stored child value
            // (path-local draws are invisible here, nodes with a path value counted apart)
            if (!n->_is_terminal && n->_board != nullptr) {
                const int color = n->_board->get_color();
                long long best = LLONG_MIN;
                for (auto const& [cm, cl] : n->_children)
                    if (cl._node != nullptr) best = max(best, (long long)cl._node->_deep_evaluation._value * color);
                if (best != LLONG_MIN) {
                    expanded++;
                    const long long own = (long long)n->_deep_evaluation._value * color;
                    if (n->_has_path_value) with_path++;
                    else if (own < best) stale_low++;
                    else if (own > best && !n->_is_stand_pat_eval) stale_high++;
                }
            }
            for (auto const& [cm, cl] : n->_children)
                if (cl._node != nullptr) stack.push_back({ cl._node, top.second + 1 });
        }
        int dup_keys = 0;
        int max_dup = 0;
        for (auto const& [key, cnt] : nodes_per_key) {
            if (cnt > 1) dup_keys++;
            if (cnt > max_dup) max_dup = cnt;
        }
        cout << "census nodes=" << visited.size() << " distinct_keys=" << nodes_per_key.size()
             << " dup_keys=" << dup_keys << " max_dup=" << max_dup
             << " terminal=" << terminal << " maxdepth=" << maxdepth
             << " fifty_term=" << fifty_term << " fifty_shared=" << fifty_shared
             << " max_clock=" << max_clock << " term_draw=" << term_draw << " ref_drops=" << g_parent_ref_drops
             << " refs_full=" << refs_full << " pc_over=" << pc_over << endl;
        cout << "stale expanded=" << expanded << " low=" << stale_low << " high=" << stale_high
             << " with_path=" << with_path << endl;
        cout << "plies";
        for (int d = 0; d < 64; d++)
            if (ply_hist[d] != 0) cout << " " << d << ":" << ply_hist[d];
        cout << endl;
    }
    // OPTI_SEARCH_MINIMAX=1: recompute a plain minimax over the explored graph
    // (leaf = stored value, partially expanded node = max(static, best child),
    // path repetitions ignored) and compare it with the stored values.
    if (getenv("OPTI_SEARCH_MINIMAX") != nullptr) {
        const int root_ply = 2 * b._moves_count + !b._player;
        auto ply_of = [&](const Node* x) { return 2 * x->_board->_moves_count + !x->_board->_player - root_ply; };
        unordered_map<const Node*, long long> memo;
        int leaf_hist[64] = {}, partial_hist[64] = {}, diff_hist[64] = {};
        int diffs = 0, shown = 0;
        // Iterative post-order DFS (graphs can be deep)
        vector<pair<Node*, bool>> st;
        unordered_set<const Node*> opened; // expanded once (cycles: never reopen)
        st.push_back({ &root, false });
        while (!st.empty()) {
            auto [n, done_kids] = st.back();
            st.pop_back();
            if (memo.count(n)) continue;
            if (!done_kids) {
                if (!opened.insert(n).second) continue;
                st.push_back({ n, true });
                for (auto const& [cm, cl] : n->_children)
                    if (cl._node != nullptr && !memo.count(cl._node) && !opened.count(cl._node)) st.push_back({ cl._node, false });
                continue;
            }
            const int d = ply_of(n);
            const int dd = d < 0 ? 0 : (d > 63 ? 63 : d);
            const int color = n->_board->get_color();
            long long best = LLONG_MIN;
            int kids = 0;
            for (auto const& [cm, cl] : n->_children) {
                if (cl._node == nullptr) continue;
                auto it = memo.find(cl._node);
                if (it == memo.end()) continue; // cycle back-edge (non-layered DAG): skip
                kids++;
                best = max(best, it->second * color);
            }
            long long v;
            if (n->_is_terminal || kids == 0) {
                v = n->_deep_evaluation._value;
                if (!n->_is_terminal) leaf_hist[dd]++;
            } else {
                if (kids < (int)n->_board->_got_moves) {
                    partial_hist[dd]++;
                    if (n->_static_evaluation._evaluated)
                        best = max(best, (long long)n->_static_evaluation._value * color);
                }
                v = best * color;
            }
            memo[n] = v;
            if (v != n->_deep_evaluation._value) {
                diffs++;
                diff_hist[dd]++;
                if (shown < 8) {
                    shown++;
                    cout << "mmdiff ply " << d << " stored " << n->_deep_evaluation._value << " minimax " << v
                         << " kids " << kids << "/" << (int)n->_board->_got_moves << " sp " << n->_is_stand_pat_eval
                         << " path " << n->_has_path_value << " pc " << n->_parent_count << " fen " << n->_board->to_fen() << endl;
                }
            }
        }
        cout << "minimax root stored " << root._deep_evaluation._value << " recomputed " << memo[&root]
             << " nodes " << memo.size() << " diffs " << diffs << endl;
        for (auto const& [m, link] : root._children)
            if (link._node != nullptr)
                cout << "minimax " << move_to_uci(b, m) << " stored " << link._node->_deep_evaluation._value
                     << " recomputed " << memo[link._node] << " visits " << link._chosen_iterations << endl;
        auto hist = [](const char* tag, const int* h) {
            cout << tag;
            for (int d = 0; d < 64; d++)
                if (h[d] != 0) cout << " " << d << ":" << h[d];
            cout << endl;
        };
        hist("mm_leaves", leaf_hist);
        hist("mm_partial", partial_hist);
        hist("mm_diffs", diff_hist);
        // OPTI_SEARCH_COPIES="<fen>": every node of that position (all plies)
        if (const char* copies_fen = getenv("OPTI_SEARCH_COPIES")) {
            Board cb;
            cb.from_fen(copies_fen);
            for (auto const& [cn, cv] : memo)
                if (cn->_board->_zobrist_key == cb._zobrist_key)
                    cout << "copy ply " << ply_of(cn) << " stored " << cn->_deep_evaluation._value << " minimax " << cv
                         << " it " << cn->_iterations << " kids " << cn->_children.size() << "/" << (int)cn->_board->_got_moves
                         << " pc " << cn->_parent_count << " sp " << cn->_is_stand_pat_eval << endl;
        }
    }
    cout << "pv " << root.get_exploration_variants(0.005, 5.0, true, false, 60) << endl;

    // OPTI_SEARCH_DUMP=1: root children, then the children of the most explored one
    if (getenv("OPTI_SEARCH_DUMP") != nullptr) {
        auto dump = [](Node& n, const char* tag) {
            for (auto const& [m, link] : n._children) {
                if (link._node == nullptr) continue;
                Node* c = link._node;
                cout << tag << " " << move_to_uci(*n._board, m)
                     << " visits " << link._chosen_iterations
                     << " stored " << c->_deep_evaluation._value
                     << " avg " << c->_deep_evaluation._avg_score
                     << " unc " << c->_deep_evaluation._uncertainty
                     << " winnable " << c->_deep_evaluation._winnable_white << "/" << c->_deep_evaluation._winnable_black
                     << " standpat " << c->_is_stand_pat_eval
                     << " kids " << c->children_count() << "/" << (int)c->_board->_got_moves
                     << " pathval " << (c->_has_path_value ? to_string(c->_path_value._value) : string("-"))
                     << " pc " << c->_parent_count << endl;
                cout << "   line " << c->get_exploration_variants(0.005, 5.0, true, false, 40) << endl;
            }
        };
        // Origin of a node's value: follow children holding the same value
        auto origin = [](Node* n, const char* tag) {
            const int v = n->_deep_evaluation._value;
            string path;
            for (int d = 0; d < 200 && n != nullptr; d++) {
                Node* next = nullptr;
                for (auto const& [m, link] : n->_children)
                    if (link._node != nullptr && link._node->_deep_evaluation._value == v) {
                        next = link._node;
                        path += move_to_uci(*n->_board, m) + " ";
                        break;
                    }
                if (next == nullptr) {
                    cout << tag << " depth " << d << " fen " << n->_board->to_fen()
                         << " terminal " << n->_is_terminal << " standpat " << n->_is_stand_pat_eval
                         << " static " << n->_static_evaluation._value << " deep " << n->_deep_evaluation._value
                         << " avg " << n->_deep_evaluation._avg_score << " qdepth " << n->_quiescence_depth
                         << " kids " << n->children_count() << "/" << (int)n->_board->_got_moves
                         << " path " << path << endl;
                    break;
                }
                n = next;
            }
        };
        origin(&root, "origin");
        for (auto const& [m, link] : root._children)
            if (link._node != nullptr) origin(link._node, ("origin_" + move_to_uci(*root._board, m)).c_str());
        dump(root, "root");
        const Move bm = root.get_most_explored_child_move();
        if (!bm.is_null_move()) dump(*root._children[bm]._node, "best");
    }

    // OPTI_SEARCH_LINE="a1b1 a7b7 ...": walk a given line in the explored graph,
    // print each node and the stored value of every child (where the value is lost)
    if (const char* line_env = getenv("OPTI_SEARCH_LINE")) {
        const string line = line_env;
        Node* n = &root;
        size_t pos = 0;
        for (int ply = 0; n != nullptr; ply++) {
            while (pos < line.size() && line[pos] == ' ') pos++;
            const size_t end = line.find(' ', pos);
            const string mv = pos < line.size() ? line.substr(pos, end == string::npos ? string::npos : end - pos) : string();
            pos = end == string::npos ? line.size() : end;
            cout << "line " << ply << " deep " << n->_deep_evaluation._value << " static " << n->_static_evaluation._value
                 << " kids " << n->children_count() << "/" << (int)n->_board->_got_moves << " fe " << n->_fully_explored
                 << " sp " << n->_is_stand_pat_eval << " it " << n->_iterations << " pc " << n->_parent_count
                 << " term " << n->_is_terminal << " next " << (mv.empty() ? string("-") : mv) << " |";
            Node* next = nullptr;
            for (auto const& [m, link] : n->_children) {
                if (link._node == nullptr) continue;
                const string u = move_to_uci(*n->_board, m);
                cout << " " << u << ":" << link._node->_deep_evaluation._value << "/" << link._chosen_iterations;
                if (u == mv) next = link._node;
            }
            cout << endl;
            if (mv.empty()) break;
            n = next;
        }
    }
    return 0;
}

// Time to solve: searches in chunks of 500 iterations up to max_iters and
// reports the first chunk from which the step is found, holding until the
// end. Found: every legal root move is expanded, the most explored move is
// one of the expected (winning) UCI moves (comma list) valued >= min_value
// for the side to move, and every non-expected move is valued below +200.
// "-" = the side to move is lost: every move leaves the opponent
// >= min_value. Exit code 0 = solved.
static int cmd_solve(int argc, char** argv) {
    if (argc < 6) return usage();
    const int max_iters = atoi(argv[2]);
    const string expected = argv[3];
    const int min_value = atoi(argv[4]);
    const string fen = fen_from_args(argc, argv, 5);
    static Evaluator evaluator;
    reset_search_state();
    g_tt_node_dag = getenv("OPTI_NO_DAG") == nullptr;

    Board b;
    b.from_fen(fen);
    Node root(&b);
    const int color = b.get_color();
    Board legal_board;
    legal_board.from_fen(fen);
    legal_board.get_moves();
    const int n_legal = legal_board._got_moves;
    auto is_expected = [&](const string& mv) {
        if (expected == "-") return true;
        return ("," + expected + ",").find("," + mv + ",") != string::npos;
    };
    const double t0 = now_s();
    long long solved_at = -1;
    double solved_ms = 0;
    int solved_win = 0, solved_other = 0;
    int done = 0;
    string best = "0000";
    int value = 0;
    const char* trace_env = getenv("OPTI_SOLVE_TRACE");
    const bool trace = trace_env != nullptr;
    const bool trace_children = trace && atoi(trace_env) >= 2;
    const char* from_env = getenv("OPTI_SOLVE_TRACE_FROM");
    const int trace_from = from_env != nullptr ? atoi(from_env) : 0;
    while (done < max_iters) {
        const int chunk = min(500, max_iters - done);
        root.grogros_zero(&monte_board_buffer, &evaluator, 0.005, 5.0, 1.10, chunk, 10, nullptr, nullptr, 0);
        done += chunk;
        const Move bm = root.get_most_explored_child_move();
        best = bm.is_null_move() ? string("0000") : move_to_uci(b, bm);
        value = root._deep_evaluation._value * color;
        // Found (Martin, 2026-12-24): the played move is an expected (winning)
        // move valued >= min_value and every other root move stays below
        // kNotWinningMax, so the engine holds no other move as winning.
        // expected "-": the side to move is lost, every move must leave the
        // opponent >= min_value.
        // Every legal root move must have a node: an unexpanded move is unchecked.
        constexpr int kNotWinningMax = 200;
        int win_v = INT_MIN, other_v = INT_MIN, expanded = 0;
        for (auto const& [m, link] : root._children) {
            if (link._node == nullptr) continue;
            ++expanded;
            const int v = link._node->_deep_evaluation._value * color;
            if (expected == "-") win_v = max(win_v, v);
            else if (move_to_uci(b, m) == best) win_v = v;
            else if (!is_expected(move_to_uci(b, m))) other_v = max(other_v, v);
        }
        // "-": report the winner's (opponent's) minimum, positive when it wins.
        if (expected == "-" && win_v != INT_MIN) win_v = -win_v;
        const bool all_expanded = expanded == n_legal;
        const bool ok = all_expanded && (expected == "-"
                                             ? win_v != INT_MIN && win_v >= min_value
                                             : is_expected(best) && win_v >= min_value && other_v < kNotWinningMax);
        if (ok && solved_at < 0) { solved_at = done; solved_ms = (now_s() - t0) * 1000.0; solved_win = win_v; solved_other = other_v; }
        if (!ok) solved_at = -1;
        if (trace)
            cout << "trace " << done << " " << best << " " << root._deep_evaluation._value
                 << " win " << win_v << " other " << other_v << " expanded " << expanded << "/" << n_legal << endl;
        // OPTI_SOLVE_DIAG=1: walk the graph from the root (depth = shortest
        // distance); "exp" = expanded search nodes (_iterations > 0, set to 1
        // at expansion), "any" = every created node. Reports the max expanded
        // depth and the shallowest node where the opponent of the root side
        // has one pawn less (a promotion would count too).
        if (getenv("OPTI_SOLVE_DIAG") != nullptr) {
            const int opp_pawn = color == 1 ? b_pawn : w_pawn;
            auto opp_pawns = [&](const Board& x) {
                int n = 0;
                for (int r = 0; r < 8; r++)
                    for (int c = 0; c < 8; c++) n += x._array[r][c] == opp_pawn;
                return n;
            };
            const int root_pawns = opp_pawns(b);
            std::unordered_map<const Node*, int> seen;
            vector<const Node*> frontier{ &root };
            seen[&root] = 0;
            int max_sel_depth = 0, win_sel_depth = -1, win_any_depth = -1, sel_nodes = 0;
            for (int d = 0; !frontier.empty(); d++) {
                vector<const Node*> next;
                for (const Node* n : frontier) {
                    const bool sel = n->_iterations.load() > 0;
                    if (sel) { sel_nodes++; max_sel_depth = max(max_sel_depth, d); }
                    if (opp_pawns(*n->_board) < root_pawns) {
                        if (win_any_depth < 0) win_any_depth = d;
                        if (sel && win_sel_depth < 0) win_sel_depth = d;
                    }
                    for (auto const& [m, link] : n->_children)
                        if (link._node != nullptr && !seen.contains(link._node)) {
                            seen[link._node] = d + 1;
                            next.push_back(link._node);
                        }
                }
                frontier.swap(next);
            }
            cout << "diag " << done << " best " << best << " value " << root._deep_evaluation._value
                 << " nodes " << seen.size() << " exp_nodes " << sel_nodes << " max_exp_depth " << max_sel_depth
                 << " pawn_win_exp_depth " << win_sel_depth << " pawn_win_any_depth " << win_any_depth << endl;
        }
        // OPTI_SOLVE_TRACE_PATH=e3f2,c7d7: dump the edges under the node reached by these UCI moves
        if (const char* path = getenv("OPTI_SOLVE_TRACE_PATH"); path != nullptr && trace && done >= trace_from) {
            Node* n = &root;
            std::stringstream ss(path);
            string mv;
            while (n != nullptr && std::getline(ss, mv, ',')) {
                Node* next = nullptr;
                for (auto const& [m, link] : n->_children)
                    if (link._node != nullptr && move_to_uci(*n->_board, m) == mv) next = link._node;
                n = next;
            }
            if (n != nullptr)
                for (auto const& [m, link] : n->_children)
                    if (link._node != nullptr)
                        cout << "  path " << path << " " << move_to_uci(*n->_board, m) << " visits " << link._chosen_iterations.load()
                             << " value " << link._node->_deep_evaluation._value << " avg " << link._node->_deep_evaluation._avg_score
                             << " draw " << link._node->_deep_evaluation._wdl.draw_chance << " terminal " << link._node->_is_terminal << endl;
        }
        // OPTI_SOLVE_TRACE=2: also dump every root edge from OPTI_SOLVE_TRACE_FROM on
        // (visits, white-POV value, WDL, avg score, proven flag, arena use)
        if (trace_children && done >= trace_from) {
            cout << "  boards " << (monte_board_buffer._length - (int)monte_board_buffer._free_indices.size())
                 << " nodes " << (monte_node_buffer._length - (int)monte_node_buffer._free_indices.size()) << endl;
            vector<pair<int, Move>> edges;
            for (auto const& [m, link] : root._children) edges.push_back({ link._chosen_iterations.load(), m });
            sort(edges.begin(), edges.end(), [](auto const& x, auto const& y) { return x.first > y.first; });
            for (auto const& [visits, m] : edges) {
                const Node* c = root._children.at(m)._node;
                cout << "  edge " << move_to_uci(b, m) << " visits " << visits;
                if (c != nullptr) {
                    const Evaluation& e = c->_deep_evaluation;
                    cout << " value " << e._value << " wdl " << e._wdl.win_chance << "/" << e._wdl.draw_chance << "/" << e._wdl.lose_chance
                         << " avg " << e._avg_score << " iters " << c->_iterations.load() << " parents " << c->_parent_count
                         << " proven " << (int)c->_proven;
                }
                cout << endl;
                // OPTI_SOLVE_TRACE=3: one more ply (the replies) under every root edge
                if (c != nullptr && atoi(trace_env) >= 3)
                    for (auto const& [m2, l2] : c->_children)
                        if (l2._node != nullptr)
                            cout << "    reply " << move_to_uci(*c->_board, m2) << " visits " << l2._chosen_iterations.load()
                                 << " value " << l2._node->_deep_evaluation._value << " avg " << l2._node->_deep_evaluation._avg_score
                                 << " draw " << l2._node->_deep_evaluation._wdl.draw_chance << endl;
            }
        }
    }
    const double total_ms = (now_s() - t0) * 1000.0;
    if (solved_at >= 0)
        cout << "solved iters " << solved_at << " ms " << (long long)solved_ms
             << " win " << solved_win << " other "
             << (solved_other == INT_MIN ? string("-") : to_string(solved_other));
    else
        cout << "unsolved";
    cout << " | final best " << best << " value " << value << " iters " << done
         << " ms " << (long long)total_ms
         << " boards " << (monte_board_buffer._length - (int)monte_board_buffer._free_indices.size())
         << " proven " << (int)root._proven << endl;
    if (g_qstats_on)
        dump_qstats(); // OPTI_QSTATS: quiescence census
    return solved_at >= 0 ? 0 : 1;
}

// ---------------------------------------------------------------------------
// Experimental alpha-beta + TT solver (absolve). Independent of GrogrosZero:
// measures how fast a classical iterative-deepening negamax with a
// transposition table solves positions such as the Fine #70 ladder.
// Evaluation: material + pawn advancement only (side to move POV).
// Repetition of a position on the current path = draw.
// ---------------------------------------------------------------------------
namespace ab {

constexpr int MATE = 100000;
constexpr int INF = 1000000;

struct TTEntry {
    uint64_t key = 0;
    int score = 0;
    int8_t depth = -1;
    uint8_t flag = 0; // 1 exact, 2 lower, 3 upper
    Move best;
};

static vector<TTEntry> tt;
static long long nodes = 0;
static vector<uint64_t> path;

static int evaluate_light(const Board& b) {
    static constexpr int values[13] = { 0, 100, 320, 330, 500, 900, 0, 100, 320, 330, 500, 900, 0 };
    int score = 0;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            const int p = b._array[r][c];
            if (p == 0) continue;
            int v = values[p];
            if (p == 1) v += 6 * r;          // white pawn advancement
            if (p == 7) v += 6 * (7 - r);    // black pawn advancement
            score += p <= 6 ? v : -v;
        }
    return b._player ? score : -score;
}

static bool is_capture(const Board& b, const Move& m) {
    return b._array[m.end_row][m.end_col] != 0;
}

static int negamax(Board& b, int depth, int alpha, int beta, int ply) {
    nodes++;
    // Repetition on the current path: draw
    for (size_t i = 0; i + 1 < path.size(); i++)
        if (path[i] == b._zobrist_key) return 0;

    TTEntry& e = tt[b._zobrist_key & (tt.size() - 1)];
    Move tt_move;
    if (e.key == b._zobrist_key) {
        tt_move = e.best;
        if (e.depth >= depth) {
            int s = e.score;
            if (s > MATE - 1000) s -= ply; else if (s < -MATE + 1000) s += ply;
            if (e.flag == 1) return s;
            if (e.flag == 2 && s >= beta) return s;
            if (e.flag == 3 && s <= alpha) return s;
        }
    }

    b.get_moves();
    if (b._got_moves == 0)
        return b._player_in_check ? -(MATE - ply) : 0;
    if (depth <= 0)
        return evaluate_light(b);

    // Order: TT move, captures (victim value), the rest
    const int n = b._got_moves;
    Move moves[max_moves];
    int keys[max_moves];
    for (int i = 0; i < n; i++) {
        moves[i] = b._moves[i];
        keys[i] = 0;
        if (moves[i] == tt_move) keys[i] = 1 << 20;
        else if (is_capture(b, moves[i])) keys[i] = 1000 + b._array[moves[i].end_row][moves[i].end_col];
    }
    for (int i = 1; i < n; i++) {
        const Move m = moves[i]; const int k = keys[i]; int j = i - 1;
        while (j >= 0 && keys[j] < k) { moves[j + 1] = moves[j]; keys[j + 1] = keys[j]; j--; }
        moves[j + 1] = m; keys[j + 1] = k;
    }

    const int alpha0 = alpha;
    int best = -INF;
    Move best_move;
    for (int i = 0; i < n; i++) {
        Board child(b);
        child.make_move(moves[i], false, false); // no history map: no allocation per node
        child.get_zobrist_key();
        path.push_back(child._zobrist_key);
        const int s = -negamax(child, depth - 1, -beta, -alpha, ply + 1);
        path.pop_back();
        if (s > best) { best = s; best_move = moves[i]; }
        if (s > alpha) alpha = s;
        if (alpha >= beta) break;
    }

    int stored = best;
    if (stored > MATE - 1000) stored += ply; else if (stored < -MATE + 1000) stored -= ply;
    e.key = b._zobrist_key;
    e.score = stored;
    e.depth = (int8_t)min(depth, 127);
    e.flag = best <= alpha0 ? 3 : (best >= beta ? 2 : 1);
    e.best = best_move;
    return best;
}

} // namespace ab

// absolve <max_depth> <fen>: iterative deepening, one line per depth
static int cmd_absolve(int argc, char** argv) {
    if (argc < 4) return usage();
    const int max_depth = atoi(argv[2]);
    const string fen = fen_from_args(argc, argv, 3);
    ab::tt.assign(size_t(1) << 22, ab::TTEntry());
    Board b;
    b.from_fen(fen);
    const double t0 = now_s();
    for (int d = 1; d <= max_depth; d++) {
        ab::nodes = 0;
        ab::path.assign(1, b._zobrist_key);
        Board root(b);
        const int score = ab::negamax(root, d, -ab::INF, ab::INF, 0);
        const ab::TTEntry& e = ab::tt[b._zobrist_key & (ab::tt.size() - 1)];
        const string best = e.key == b._zobrist_key ? move_to_uci(b, e.best) : string("0000");
        cout << "depth " << d << " score " << score << " best " << best
             << " nodes " << ab::nodes << " ms " << (long long)((now_s() - t0) * 1000.0) << endl;
    }
    return 0;
}

static int cmd_uci() {
    string cur = UCI_START_FEN;
    RepetitionHistory hist;
    string line;
    while (getline(cin, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3); // UTF-8 BOM from PowerShell pipes
        istringstream iss(line);
        vector<string> tok;
        string t;
        while (iss >> t) tok.push_back(t);
        if (tok.empty()) continue;
        const string& c = tok[0];
        if (c == "uci") {
            cout << "id name OptiChess" << endl;
            cout << "id author Martin" << endl;
            cout << "uciok" << endl;
        } else if (c == "isready") {
            cout << "readyok" << endl;
        } else if (c == "ucinewgame") {
            cur = UCI_START_FEN;
            hist.clear();
        } else if (c == "position") {
            vector<string> info;
            RepetitionHistory h; // stays empty when the position is rejected
            cur = uci_apply_position(tok, cur, &info, &h);
            if (!h.empty()) hist = h;
            for (const string& msg : info) cout << msg << endl;
        } else if (c == "go") {
            cmd_go(tok, cur, hist);
        } else if (c == "quit") {
            return 0;
        }
        // stop and unknown commands are ignored
    }
    return 0;
}

int main(int argc, char** argv) {
    // Fixed seed for reproducible bench/search unless the caller sets one
    if (!getenv("OPTI_SEED")) {
#ifdef _WIN32
        _putenv_s("OPTI_SEED", "42");
#else
        setenv("OPTI_SEED", "42", 1);
#endif
    }
    if (argc < 2) return usage();
    string cmd = argv[1];
    if (cmd == "perft") return cmd_perft(argc, argv, false);
    if (cmd == "perft-bulk") return cmd_perft(argc, argv, true);
    if (cmd == "divide") return cmd_divide(argc, argv);
    if (cmd == "perft-suite") return cmd_suite(argc, argv);
    if (cmd == "bench") return cmd_bench(argc, argv);
    if (cmd == "uci") return cmd_uci();
    if (cmd == "search") return cmd_search(argc, argv);
    if (cmd == "solve") return cmd_solve(argc, argv);
    if (cmd == "absolve") return cmd_absolve(argc, argv);
    return usage();
}
