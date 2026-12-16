#pragma once

#include "board.h"
#include "puzzle.h"
#include <string>
#include <vector>

// Standard chess start position
extern const std::string UCI_START_FEN;

// UCI text of a move (e2e4); promotion suffix only for pawn moves to the last rank
std::string move_to_uci(const Board& b, const Move& m);

// Finds the legal move matching a UCI string; false if none
bool uci_to_move(Board& b, const std::string& s, Move& out);

// Applies "position startpos|fen ... [moves ...]" tokens to the current FEN and returns the new FEN.
// Bad FEN keeps current; an illegal move stops the move list. Diagnostics are appended to *info (no newline).
// On success *history (if given) receives the repetition history of the game (positions before the root included);
// it is left untouched on a bad FEN or unknown token.
std::string uci_apply_position(const std::vector<std::string>& tok, const std::string& current, std::vector<std::string>* info = nullptr,
	RepetitionHistory* history = nullptr);

// Claimable draw (halfmove clock >= 100 or a third occurrence of the root): search it as the position before the claim.
// Rewrites the FEN clock to 99 and caps the root repetition count at 2, in place.
void uci_reopen_claimable_draw(std::string& fen, RepetitionHistory& history);

struct UciBudget {
	BudgetMode mode = BudgetMode::NODES;
	double budget = 2000.0;
};

// Search budget of a "go" command. Precedence: nodes > movetime > own wtime/btime
// (the GUI GrogrosZero time: 2 % of the clock + 3/4 inc, times 1 + adv, capped by max_time_for_move;
// at least 50 ms, at most half the clock left after a 50 ms lag) > infinite (20000 nodes) > default 2000 nodes.
// depth has no effect.
// adv: game advancement of the position (Board::_adv after game_advancement(), 0 opening .. 1 endgame).
UciBudget uci_go_budget(const std::vector<std::string>& tok, bool white_to_move, float adv = 0.0f);

// UCI score of a white-POV eval from the side to move: "cp <n>", or "mate <n>" for mate scores
std::string uci_score(const Board& b, int white_eval);
