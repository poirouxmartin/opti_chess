// Usage: UCI adapter for old GUI-only OptiChess commits (regression measurement only).
// Those commits have no UCI bestmove loop. This header provides one (uci_adapter_main).
// To use it:
// 1. git worktree add <dir> <old-commit>
// 2. In opti_chess/main.cpp of the worktree, replace `int main() {` by:
//      #include "<absolute path>/scripts/old_build_uci_adapter.h"
//      int main() { return uci_adapter_main();
// 3. Build opti_chess.vcxproj, Release|x64, with the VS18 MSBuild.
// 4. Run scripts/strength_match.py with the resulting exe as --engine.
// Discard the main.cpp edit in the worktree afterwards.
// Minimal UCI adapter for old GUI-only OptiChess commits (regression measurement only).
// Uses the version's own GUI search parameters and evaluator (main_GUI), GUI-sized
// grogros_zero chunks, the most explored root move, and the current UCI time budget.
#pragma once
#include <chrono>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>

inline int uci_adapter_main() {
	const int buffer_length = 1000000;
	transposition_table.init(5000000, nullptr, true);
	monte_board_buffer.init(buffer_length);
	monte_node_buffer.init(buffer_length);
	// Board::from_fen calls main_GUI._game_tree.new_tree(), which dereferences _root (null without the GUI init).
	main_GUI._game_tree._root = new GameTreeNode();
	main_GUI._game_tree._current_node = main_GUI._game_tree._root;
	std::string fen, line;
	std::vector<std::string> moves;
	Node* root = nullptr;
	while (std::getline(std::cin, line)) {
		std::istringstream iss(line);
		std::string tok, t;
		iss >> tok;
		if (tok == "uci") std::cout << "id name GrogrosOld" << std::endl << "uciok" << std::endl;
		else if (tok == "isready") std::cout << "readyok" << std::endl;
		else if (tok == "quit") break;
		else if (tok == "position") {
			fen.clear();
			moves.clear();
			iss >> t;
			if (t == "fen") {
				while (iss >> t && t != "moves") fen += (fen.empty() ? "" : " ") + t;
			}
			else iss >> t;
			while (iss >> t) moves.push_back(t);
		}
		else if (tok == "go") {
			int wtime = -1, btime = -1, winc = 0, binc = 0, movetime = -1, v = 0;
			while (iss >> t) {
				if (t == "wtime") { iss >> v; wtime = v; }
				else if (t == "btime") { iss >> v; btime = v; }
				else if (t == "winc") { iss >> v; winc = v; }
				else if (t == "binc") { iss >> v; binc = v; }
				else if (t == "movetime") { iss >> v; movetime = v; }
			}
			const auto start = std::chrono::steady_clock::now();
			if (root != nullptr) root->reset();
			Board* board = monte_board_buffer.get_first_free_board();
			if (fen.empty()) board->restart();
			else board->from_fen(fen);
			board->_is_active = true;
			main_GUI._board = board;
			for (const std::string& m : moves) {
				board->get_moves();
				const Move wanted = board->move_from_algebric_notation(m);
				bool found = false;
				for (int i = 0; i < board->_got_moves; i++) {
					if (board->_moves[i] == wanted) {
						board->make_move(board->_moves[i], false, true);
						found = true;
						break;
					}
				}
				if (!found) board->make_move(wanted, false, true); // old move generator missed a legal move
			}
			root = monte_node_buffer.get_first_free_node();
			root->_board = board;
			main_GUI._root_exploration_node = root;
			double budget;
			if (movetime > 0) budget = movetime / 1000.0;
			else {
				const int my_time = board->_player ? wtime : btime;
				const int my_inc = board->_player ? winc : binc;
				budget = (my_time / 30.0 + my_inc / 2.0) / 1000.0;
				budget = std::max(0.05, std::min(budget, 10.0));
				budget = std::min(budget, std::max(0.01, (my_time - 50) / 2.0 / 1000.0));
			}
			while (true) {
				root->grogros_zero(&monte_board_buffer, main_GUI._grogros_eval, main_GUI._alpha, main_GUI._beta,
					main_GUI._gamma, 50, main_GUI._quiescence_depth);
				const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
				if (elapsed >= budget || root->_nodes > buffer_length * 0.8 || root->_fully_explored) break;
			}
			Move best = root->get_most_explored_child_move();
			if (best.is_null_move()) {
				board->get_moves();
				best = board->_moves[0];
			}
			std::cout << "info nodes " << root->_nodes << " string iterations " << root->_iterations << std::endl;
			std::cout << "bestmove " << board->algebric_notation(best) << std::endl;
		}
	}
	return 0;
}
