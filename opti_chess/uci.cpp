#include "uci.h"
#include <algorithm>
#include <cstdlib>
#include <sstream>

using namespace std;

const string UCI_START_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

// Square names: file a-h, rank 1-8; promotion suffix only for pawn moves to last rank
string move_to_uci(const Board& b, const Move& m) {
    string s;
    s += char('a' + m.start_col);
    s += char('1' + m.start_row);
    s += char('a' + m.end_col);
    s += char('1' + m.end_row);
    int piece = b._array[m.start_row][m.start_col];
    if ((piece == 1 || piece == 7) && (m.end_row == 0 || m.end_row == 7))
        s += "qrbn"[m.get_promo_piece()];
    return s;
}

// Legal move matching a UCI string
bool uci_to_move(Board& b, const string& s, Move& out) {
    b.get_moves();
    for (int i = 0; i < b._got_moves; i++) {
        if (move_to_uci(b, b._moves[i]) == s) {
            out = b._moves[i];
            return true;
        }
    }
    return false;
}

// Applies "position" tokens to a FEN, returns the resulting FEN; *history receives the game repetition history on success
string uci_apply_position(const vector<string>& tok, const string& cur, vector<string>* info, RepetitionHistory* history) {
    if (tok.size() < 2) return cur;
    string fen;
    size_t i = 2;
    if (tok[1] == "startpos") {
        fen = UCI_START_FEN;
    } else if (tok[1] == "fen") {
        for (; i < tok.size() && i < 8 && tok[i] != "moves"; i++) {
            if (!fen.empty()) fen += ' ';
            fen += tok[i];
        }
    } else {
        return cur;
    }
    Board b;
    b.from_fen(fen);
    if (!b.fen_ok()) {
        if (info) info->push_back("info string bad fen");
        return cur;
    }
    if (i < tok.size() && tok[i] == "moves") {
        for (size_t j = i + 1; j < tok.size(); j++) {
            Move m;
            if (!uci_to_move(b, tok[j], m)) {
                if (info) info->push_back("info string illegal move " + tok[j]);
                break;
            }
            b.make_move(m, false, true);
        }
    }
    if (history) *history = b._positions_history;
    return b.to_fen();
}

void uci_reopen_claimable_draw(string& fen, RepetitionHistory& history) {
    // A claimable draw is not a finished game in UCI: search it as the position before the claim, so every
    // non-resetting move stays a draw and a capture or pawn move is valued normally
    istringstream in(fen);
    vector<string> f;
    for (string s; in >> s;) f.push_back(s);
    if (f.size() == 6 && stoi(f[4]) >= max_half_moves) {
        f[4] = to_string(max_half_moves - 1);
        fen = f[0];
        for (size_t i = 1; i < f.size(); i++) fen += " " + f[i];
    }
    Board b;
    b.from_fen(fen);
    auto it = history.find(b._zobrist_key);
    if (it != history.end() && it.value() > 2) it.value() = 2;
}

UciBudget uci_go_budget(const vector<string>& tok, bool white, float adv) {
    long long nodes = 0, movetime = 0, depth = 0, wtime = 0, btime = 0, winc = 0, binc = 0, movestogo = 0;
    bool infinite = false;
    for (size_t i = 1; i < tok.size(); i++) {
        if (tok[i] == "infinite") { infinite = true; continue; }
        if (i + 1 >= tok.size()) break;
        const string& key = tok[i];
        char* end = nullptr;
        long long v = strtoll(tok[i + 1].c_str(), &end, 10);
        if (end != tok[i + 1].c_str() && *end == '\0') {
            if (key == "nodes") nodes = v;
            else if (key == "movetime") movetime = v;
            else if (key == "depth") depth = v;
            else if (key == "wtime") wtime = v;
            else if (key == "btime") btime = v;
            else if (key == "winc") winc = v;
            else if (key == "binc") binc = v;
            else if (key == "movestogo") movestogo = v;
        }
        i++;
    }

    long long mytime = white ? wtime : btime;
    long long myinc = white ? winc : binc;

    UciBudget ub;
    if (nodes > 0) {
        ub.budget = (double)nodes;
    } else if (movetime > 0) {
        ub.mode = BudgetMode::TIME;
        ub.budget = movetime / 1000.0;
    } else if (mytime > 0) {
        ub.mode = BudgetMode::TIME;
        // GrogrosZero time, as in the GUI (gui.cpp play_grogros_zero_move, without its in-search
        // adjustments): a share of the clock plus 3/4 of the increment, longer in the endgame,
        // capped by max_time_for_move
        double ms;
        if (movestogo > 0) {
            // UCI only: spread the clock over the moves left before the next control (2 spare),
            // never below the GUI share. max_time_for_move (a tenth of the clock) assumes sudden
            // death, so only the half-clock bound applies here
            const double share = max(static_cast<double>(grogros_time_share), 1.0 / (movestogo + 2.0));
            ms = min((mytime * share + 0.75 * myinc) * (1.0 + adv), mytime / 2.0);
        } else {
            const int t = static_cast<int>(mytime), inc = static_cast<int>(myinc);
            ms = min(time_to_play_move(t, inc, grogros_time_share) * (1.0 + adv), max_time_for_move(t, inc));
        }
        ub.budget = max(ms / 1000.0, 0.05);
        // Never more than half of the clock left after the GUI lag margin: with a short
        // clock, winc/2 or the 50 ms floor alone could exceed it (loss on time)
        constexpr double lag_ms = 50.0;
        ub.budget = min(ub.budget, max(0.01, (mytime - lag_ms) / 2.0 / 1000.0));
    } else if (infinite) {
        ub.budget = 20000.0;
    } else if (depth > 0) {
        ub.budget = 2000.0;
    }
    return ub;
}

string uci_score(const Board& b, int white_eval) {
    if (int mate = b.is_eval_mate(white_eval); mate != 0)
        return "mate " + to_string(b._player ? mate : -mate);
    return "cp " + to_string(b._player ? white_eval : -white_eval);
}
