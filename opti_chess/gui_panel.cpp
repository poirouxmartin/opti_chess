// The part of the GUI around the board: player rows, chances bar and the four tabs on the right
// (Play, Analysis, Position, Settings). Positions are on the 1280x720 page of ui.h.
//  - A click only stores a UiAction; the loop of main_gui.h runs it like the matching key.
//  - The analysis screen reads the TreeSnapshot, never the search tree.
// See also: gui.h, gui.cpp (board, worker, snapshot), ui.h (widgets), ui_text.h (strings).
#include "gui.h"
#include <algorithm>
#include <iomanip>
#include <sstream>

bool get_boost_mode(); // gui.cpp

namespace {
	constexpr float PANEL_X = 640.0f, PANEL_Y = 76.0f, PANEL_W = 624.0f, PANEL_H = 480.0f;
	constexpr float PANEL_RIGHT = PANEL_X + PANEL_W;
	constexpr float IN_X = PANEL_X + 16.0f, IN_RIGHT = PANEL_RIGHT - 16.0f; // inside the tile
	constexpr float PRIMARY_Y = 572.0f, PRIMARY_H = 56.0f;
	constexpr float NAV_Y = 648.0f;
	constexpr float BUTTON_H = 40.0f, GAP = 8.0f;
	constexpr float HALF_W = (IN_RIGHT - IN_X - GAP) / 2.0f;
	constexpr clock_t MESSAGE_TIME = 3 * CLOCKS_PER_SEC;
	const string NO_VALUE = "\xE2\x80\x93";
	using S = Ui::Size;
	using St = Ui::Style;
	using Al = Ui::Align;

	// "Ra8#", without the result move_label adds to it ("Ra8# 1-0")
	string short_label(const string& label) { return label.substr(0, label.find(' ')); }
	string percent(const float x) { return to_string((int)std::lround(100.0f * x)) + "%"; }
}

string eval_label(const int value, const int mate, const int decimals) {
	if (mate != 0) return (value > 0 ? "+M" : "-M") + to_string(abs(mate));
	const double unit = pow(10.0, decimals);
	const double shown = std::round(value / 100.0 * unit) / unit;
	stringstream s;
	if (shown != 0.0) s << showpos;
	s << fixed << setprecision(decimals) << (shown != 0.0 ? shown : 0.0); // never "-0.0"
	return s.str();
}

vector<AnalysisLine> analysis_lines(const Node& root, const Move& best, const Move& best_eval, const size_t max_lines, const int plies) {
	vector<AnalysisLine> lines;
	if (root._board == nullptr) return lines;
	const int color = root._board->get_color();
	vector<pair<Move, const ChildLink*>> moves;
	for (auto const& [move, link] : root._children)
		if (link._node != nullptr && link._node->_board != nullptr) moves.push_back({ move, &link });
	// The most explored moves, the two chosen ones always among them, then by value for the side to move
	const auto chosen = [&](const Move& m) { return m == best || m == best_eval; };
	std::sort(moves.begin(), moves.end(), [&](auto const& a, auto const& b) {
		if (chosen(a.first) != chosen(b.first)) return chosen(a.first);
		return (int)a.second->_chosen_iterations > (int)b.second->_chosen_iterations;
	});
	if (moves.size() > max_lines) moves.resize(max_lines);
	std::stable_sort(moves.begin(), moves.end(), [color](auto const& a, auto const& b) {
		return a.second->_node->_deep_evaluation._value * color > b.second->_node->_deep_evaluation._value * color;
	});

	const int iterations = max(1, (int)root._iterations);
	for (auto const& [move, link] : moves) {
		AnalysisLine line;
		line.label = short_label(root._board->move_label(move));
		const Evaluation e = link->_node->_deep_evaluation.shown();
		line.value = e._value;
		line.mate = root._board->is_eval_mate(e._value);
		line.wdl = e._wdl;
		line.share = min(1.0f, (float)(int)link->_chosen_iterations / iterations);
		line.best = move == best;
		const Node* node = link->_node;
		for (int ply = 0; ply < plies && !node->_is_terminal; ply++) {
			const Move next = node->get_display_continuation_move();
			if (next.is_null_move()) break;
			const auto it = node->_children.find(next);
			if (it == node->_children.end() || it->second._node == nullptr || it->second._node->_board == nullptr) break;
			line.line += (line.line.empty() ? "" : " ") + short_label(node->_board->move_label(next));
			node = it->second._node;
		}
		lines.push_back(line);
	}
	return lines;
}

// Asks the loop to run an action (main_gui.h)
void GUI::ask(const UiAction action, const int arg) {
	_ui_action = action;
	_ui_action_arg = arg;
}

UiAction GUI::take_action(int& arg) {
	const UiAction action = _ui_action;
	arg = _ui_action_arg;
	_ui_action = UiAction::none;
	return action;
}

void GUI::notify(const Txt message) {
	_message = message;
	_message_until = clock() + MESSAGE_TIME;
}

void GUI::set_minutes(const int minutes) {
	_initial_time_white = _initial_time_black = _time_white = _time_black = minutes * 60000;
}

void GUI::toggle_zero(const bool white) {
	const bool zero = !is_zero(white);
	(white ? _white_player : _black_player) = zero ? _grogros_zero_name : white ? "White" : "Black";
	(white ? _white_title : _black_title) = zero ? "BOT" : "";
	(white ? _white_elo : _black_elo) = zero ? _grogros_zero_elo : "?";
	(white ? _white_url : _black_url) = zero ? "https://images.chesscomfiles.com/uploads/v1/user/284728633.4af59e2f.50x50o.0c8cdf830b69.png" : "";
	(white ? _white_country : _black_country) = zero ? "57" : "";
	debug_log("[toggle] %s player: %s", white ? "White" : "Black", (white ? _white_player : _black_player).c_str());
}

bool GUI::is_zero(const bool white) const { return (white ? _white_player : _black_player) == _grogros_zero_name; }

// Name, captured pieces and clock of one side
void GUI::draw_player_row(const bool white, const float y_mid) {
	const string& name = white ? _white_player : _black_player;
	const string& title = white ? _white_title : _black_title;
	_ui.icon(title == "BOT" ? Icon::bot : Icon::user, 40.0f, y_mid, 20.0f, ui::TEXT);
	const string shown = is_zero(white) ? "GrogrosZero" : name == "White" ? tr(Txt::white) : name == "Black" ? tr(Txt::black) : name;
	const string fitted = _ui.ellipsis(shown, 260.0f, S::body, true);
	_ui.text(fitted, 68.0f, y_mid, S::body, ui::TEXT, true);

	// Captured pieces, then the material lead
	float x = 68.0f + _ui.text_width(fitted, S::body, true) + 12.0f;
	const float mini = _mini_piece_size / _ui.page.scale;
	const int* missing = white ? _missing_b_material : _missing_w_material;
	for (int i = 1; i < 6; i++) {
		for (int j = 0; j < missing[i]; j++) {
			const Rectangle at = _ui.page.map({ x, y_mid - mini / 2.0f, mini, mini });
			draw_texture(_mini_piece_textures[i - 1 + (white ? 6 : 0)], at.x, at.y, WHITE);
			x += mini / 2.0f;
		}
		if (missing[i] > 0) x += mini;
	}
	const int lead = _board->material_difference() * (white ? 1 : -1);
	if (lead > 0) _ui.text("+" + to_string(lead), x, y_mid, S::small, ui::DIM);

	// Clock: a click edits it (milliseconds, keypad digits, Enter)
	TextBox& clock_box = white ? _white_time_text_box : _black_time_text_box;
	clock_t& time_left = white ? _time_white : _time_black;
	const auto show = [&] { clock_box.text = clock_to_string(clock_box.value); };
	if (!clock_box.active) { clock_box.value = time_left; show(); }
	update_text_box(clock_box);
	if (!clock_box.active) { time_left = clock_box.value; show(); }
	const bool to_move = _board->_player == white;
	const float w = max(58.0f, _ui.text_width(clock_box.text, S::body, true) + 26.0f);
	const Rectangle r = { 608.0f - w, y_mid - 14.0f, w, 28.0f };
	const Rectangle px = _ui.page.map(r);
	clock_box.set_rect(px.x, px.y, px.width, px.height);
	_ui.box(r, ui::R_BUTTON, to_move ? ui::CHANCE_WHITE : ui::TILE_RAISED, clock_box.active ? ui::ACCENT : to_move ? ui::CHANCE_WHITE : ui::LINE);
	_ui.text(clock_box.text, r.x + w / 2.0f, y_mid, S::body, to_move ? ui::ON_ACCENT : ui::TEXT, true, Al::center);
}

// Everything around the board
void GUI::draw_panel() {
	update_time();
	_current_fen = _board->to_fen();
	update_global_pgn();

	const bool white_below = _board_orientation;
	draw_player_row(!white_below, 28.0f);
	draw_player_row(white_below, 658.0f);

	// Evaluation of the position: hidden with the arrows (playing without help)
	const bool analysed = _tree_snapshot.valid && !_tree_snapshot.best_move.is_null_move();
	if (analysed) {
		Evaluation shown = _tree_snapshot.display_evaluation();
		Evaluation still = _tree_snapshot.static_evaluation;
		const bool all_explored = _tree_snapshot.children_count == _tree_snapshot.got_moves;
		if (!all_explored && (_board->_player ? still > shown : still < shown)) shown = still;
		_global_eval = (float)shown._value;
		_global_eval_text = eval_label(shown._value, _board->is_eval_mate(shown._value));
		_wdl = shown._wdl;
	}
	const Rectangle bar = { 16.0f, 64.0f, 16.0f, 568.0f };
	if (analysed && _drawing_arrows) _ui.chances(bar, _wdl.win_chance, _wdl.draw_chance, white_below);
	else _ui.box(bar, 8.0f, ui::TILE, { 0, 0, 0, 0 });

	// Tabs
	const pair<Icon, Txt> tabs[4] = { { Icon::play, Txt::play }, { Icon::chart, Txt::analysis }, { Icon::board, Txt::position }, { Icon::gear, Txt::settings } };
	const float tab_w = (PANEL_W - 12.0f) / 4.0f;
	for (int i = 0; i < 4; i++)
		if (_ui.button({ PANEL_X + i * (tab_w + 4.0f), 16.0f, tab_w, 48.0f }, tabs[i].first, tr(tabs[i].second), "", _tab == (UiTab)i ? St::on : St::ghost))
			_tab = (UiTab)i;

	// Settings has no main button: its tile goes down to the navigation row
	_ui.box({ PANEL_X, PANEL_Y, PANEL_W, _tab == UiTab::settings ? 552.0f : PANEL_H }, ui::R_TILE, ui::TILE, ui::LINE);
	switch (_tab) {
	case UiTab::play: draw_play_tab(); break;
	case UiTab::analysis: draw_analysis_tab(analysed); break;
	case UiTab::position: draw_position_tab(); break;
	case UiTab::settings: draw_settings_tab(); break;
	}

	// Navigation in the game, on every tab
	const float key_w = _ui.button_width("", "\xE2\x86\x90");
	if (_ui.button({ PANEL_X, NAV_Y, 46.0f, BUTTON_H }, Icon::first, "", "")) ask(UiAction::first);
	if (_ui.button({ PANEL_X + 54.0f, NAV_Y, key_w, BUTTON_H }, Icon::prev, "", "\xE2\x86\x90")) ask(UiAction::prev);
	if (_ui.button({ PANEL_X + 62.0f + key_w, NAV_Y, key_w, BUTTON_H }, Icon::next, "", "\xE2\x86\x92")) ask(UiAction::next);
	if (_ui.button({ PANEL_X + 70.0f + 2.0f * key_w, NAV_Y, 46.0f, BUTTON_H }, Icon::last, "", "")) ask(UiAction::last);
	const float flip_w = _ui.button_width(tr(Txt::flip), "F");
	if (_ui.button({ PANEL_RIGHT - flip_w, NAV_Y, flip_w, BUTTON_H }, Icon::flip, tr(Txt::flip), "F")) ask(UiAction::flip);

	// One short line between them: result of the last action, or why the bot does not move
	const float from = PANEL_X + 124.0f + 2.0f * key_w, to = PANEL_RIGHT - flip_w - GAP;
	const bool bot_waits = !_time && (is_zero(true) || is_zero(false));
	if (clock() < _message_until || bot_waits)
		_ui.text(_ui.ellipsis(tr(clock() < _message_until ? _message : Txt::bot_waits), to - from, S::small),
			(from + to) / 2.0f, NAV_Y + BUTTON_H / 2.0f, S::small, ui::DIM, false, Al::center);
}

void GUI::draw_play_tab() {
	_ui.text(tr(Txt::players), IN_X, 102.0f, S::body, ui::TEXT, true);
	const Icon who[2] = { Icon::user, Icon::bot };
	const string names[2] = { tr(Txt::human), "GrogrosZero" };
	for (int row = 0; row < 2; row++) {
		const bool white = row == 1;
		const float y = white ? 195.0f : 139.0f;
		_ui.text(tr(white ? Txt::white : Txt::black), IN_X, y, S::body, ui::TEXT);
		float w[2];
		for (int i = 0; i < 2; i++) w[i] = _ui.text_width(names[i], S::body, true) + 46.0f;
		float x = IN_X + 72.0f;
		_ui.box({ x, y - 20.0f, w[0] + w[1] + 2.0f, 40.0f }, ui::R_BUTTON, ui::TILE_RAISED, ui::LINE);
		x += 1.0f;
		for (int i = 0; i < 2; i++) {
			if (_ui.segment({ x, y - 19.0f, w[i], 38.0f }, names[i], is_zero(white) == (i == 1), i == 0, i == 1, &who[i]))
				ask(UiAction::toggle_zero, white);
			x += w[i];
		}
		// The arrow of the key is the side of the board where the player sits
		_ui.key_right(white == _board_orientation ? "Ctrl+\xE2\x86\x93" : "Ctrl+\xE2\x86\x91", IN_RIGHT, y);
	}

	_ui.text(tr(Txt::minutes), IN_X, 249.0f, S::body, ui::TEXT, true);
	_ui.key_right("Num 1-9", IN_RIGHT, 249.0f);
	for (int m = 1; m <= 9; m++) {
		const Rectangle r = { IN_X + (m - 1) * 66.0f, 266.0f, 58.0f, 48.0f };
		const bool on = _initial_time_white == m * 60000 && _initial_time_black == m * 60000;
		_ui.box(r, ui::R_BUTTON, _ui.hovered(r) ? ui::LINE : ui::TILE_RAISED, on ? ui::ACCENT : ui::LINE);
		_ui.text(to_string(m), r.x + r.width / 2.0f, r.y + r.height / 2.0f, S::body, on ? ui::ACCENT_TEXT : ui::TEXT, false, Al::center);
		if (_ui.clicked(r)) ask(UiAction::minutes, m);
	}

	_ui.text(tr(Txt::game), IN_X, 347.0f, S::body, ui::TEXT, true);
	struct { Icon icon; Txt label; const char* key; UiAction action; } const buttons[3] = {
		{ Icon::add, Txt::new_game, "Ctrl+N", UiAction::new_game },
		{ Icon::clock, Txt::reset_clock, "R", UiAction::reset_clock },
		{ Icon::puzzle, Txt::puzzle, "Ctrl+P", UiAction::puzzle },
	};
	float x = IN_X;
	for (auto const& b : buttons) {
		const float w = _ui.button_width(tr(b.label), b.key);
		if (_ui.button({ x, 369.0f, w, BUTTON_H }, b.icon, tr(b.label), b.key)) ask(b.action);
		x += w + GAP;
	}
	if (_ui.button({ PANEL_X, PRIMARY_Y, PANEL_W, PRIMARY_H }, _time ? Icon::stop : Icon::play, tr(_time ? Txt::stop_clock : Txt::start_clock), "Space", St::primary, 24.0f))
		ask(UiAction::toggle_clock);
}

void GUI::draw_analysis_tab(const bool analysed) {
	if (_show_details) {
		draw_details();
	}
	else {
		string best = NO_VALUE, eval = NO_VALUE, depth = NO_VALUE;
		if (analysed) {
			for (auto const& line : _tree_snapshot.lines)
				if (line.best) best = line.label;
			eval = _global_eval_text;
			depth = to_string(_tree_snapshot.main_depth);
		}
		const pair<string, Txt> numbers[3] = { { best, Txt::best_move }, { eval, Txt::evaluation }, { depth, Txt::depth } };
		float x = IN_X;
		for (int i = 0; i < 3; i++) {
			_ui.text(numbers[i].first, x, 113.0f, S::big, i == 1 ? ui::ACCENT_TEXT : ui::TEXT, true);
			_ui.text(tr(numbers[i].second), x, 136.0f, S::small, ui::DIM);
			x += max(_ui.text_width(numbers[i].first, S::big, true), _ui.text_width(tr(numbers[i].second), S::small)) + 32.0f;
		}
		const float arrows_w = _ui.button_width(tr(Txt::arrows), "H");
		if (_ui.button({ IN_RIGHT - arrows_w, 101.0f, arrows_w, BUTTON_H }, Icon::arrow, tr(Txt::arrows), "H", _drawing_arrows ? St::on : St::normal))
			ask(UiAction::arrows);

		if (analysed) {
			_ui.chances({ IN_X, 165.0f, IN_RIGHT - IN_X, 8.0f }, _wdl.win_chance, _wdl.draw_chance);
			_ui.text(string(tr(Txt::white)) + " " + percent(_wdl.win_chance), IN_X, 184.0f, S::small, ui::DIM);
			_ui.text(string(tr(Txt::draw)) + " " + percent(_wdl.draw_chance), (IN_X + IN_RIGHT) / 2.0f, 184.0f, S::small, ui::DIM, false, Al::center);
			_ui.text(string(tr(Txt::black)) + " " + percent(_wdl.lose_chance), IN_RIGHT, 184.0f, S::small, ui::DIM, false, Al::right);
			float y = 207.0f;
			for (auto const& line : _tree_snapshot.lines) {
				_ui.box({ PANEL_X + 1.0f, y, PANEL_W - 2.0f, 1.0f }, 0.0f, ui::LINE, { 0, 0, 0, 0 });
				if (line.best) _ui.box({ PANEL_X + 1.0f, y + 1.0f, PANEL_W - 2.0f, 43.0f }, 0.0f, ui::TILE_RAISED, { 0, 0, 0, 0 });
				const float mid = y + 22.0f;
				_ui.text(line.label, PANEL_X + 12.0f, mid, S::body, ui::TEXT, true);
				_ui.text(eval_label(line.value, line.mate), 724.0f, mid, S::body, line.best ? ui::ACCENT_TEXT : ui::TEXT, true);
				_ui.text(_ui.ellipsis(line.line, 260.0f, S::small), 792.0f, mid, S::small, ui::DIM);
				_ui.chances({ 1071.0f, mid - 4.0f, 120.0f, 8.0f }, line.wdl.win_chance, line.wdl.draw_chance);
				_ui.text(percent(line.share), PANEL_RIGHT - 12.0f, mid, S::small, ui::DIM, false, Al::right);
				y += 44.0f;
			}
		}
		else {
			_ui.icon(Icon::chart, PANEL_X + PANEL_W / 2.0f - 24.0f, 280.0f, 48.0f, ui::LINE_STRONG);
			_ui.text(tr(Txt::no_analysis), PANEL_X + PANEL_W / 2.0f, 324.0f, S::body, ui::DIM, false, Al::center);
		}

		struct { Icon icon; Txt label; const char* key; UiAction action; } const buttons[3] = {
			{ Icon::trash, Txt::clear, "Del", UiAction::clear },
			{ Icon::branch, Txt::promote, "Ctrl+L", UiAction::promote },
			{ Icon::chart, Txt::details, "", UiAction::none },
		};
		x = IN_X;
		for (auto const& b : buttons) {
			const float w = _ui.button_width(tr(b.label), b.key);
			if (_ui.button({ x, 443.0f, w, BUTTON_H }, b.icon, tr(b.label), b.key)) {
				if (b.action == UiAction::none) _show_details = true;
				else ask(b.action);
			}
			x += w + GAP;
		}
	}

	const float w = (PANEL_W - GAP) / 2.0f;
	if (_ui.button({ PANEL_X, PRIMARY_Y, w, PRIMARY_H }, _grogros_analysis ? Icon::stop : Icon::play, tr(_grogros_analysis ? Txt::stop : Txt::analyze),
		_grogros_analysis ? "Ctrl+H" : "Ctrl+G", St::primary, 24.0f))
		ask(_grogros_analysis ? UiAction::stop : UiAction::analyze);
	if (_ui.button({ PANEL_X + w + GAP, PRIMARY_Y, w, PRIMARY_H }, Icon::best, tr(Txt::play_best), "P", St::normal, 24.0f))
		ask(UiAction::play_best);
}

// Everything the engine reports, as text: lines, search figures, static evaluation, FEN, PGN
void GUI::draw_details() {
	const float back_w = _ui.button_width(tr(Txt::back), "");
	if (_ui.button({ IN_X, 88.0f, back_w, BUTTON_H }, Icon::prev, tr(Txt::back), "")) _show_details = false;
	_ui.text(to_string(GetFPS()) + " FPS", IN_RIGHT, 108.0f, S::small, ui::DIM, false, Al::right);

	const TreeSnapshot& s = _tree_snapshot;
	string text = worker_status_text(_compute_running.load(std::memory_order_acquire), _worker_blocked_full.load(std::memory_order_acquire), s.iterations)
		+ "\nalpha: " + to_string(_alpha) + ", beta: " + to_string(_beta) + ", gamma: " + to_string(_gamma) + ", q_depth: " + to_string(_quiescence_depth);
	if (s.valid) {
		// Components of the static evaluation, computed once per position
		if (!_board->_displayed_components) evaluate_position(true, true);
		const Evaluation e = s.display_evaluation();
		text += "\nTime: " + clock_to_string(s.time_spent, true)
			+ "\nQdepth: " + (s.iterations == 0 ? to_string(s.quiescence_depth) : "N/A")
			+ "\nConfidence: " + to_string(100 - (int)(100 * e._uncertainty)) + "%"
			+ "\nWinnable: " + to_string((int)(e._winnable_white * 100)) + "% / " + to_string((int)(e._winnable_black * 100)) + "%"
			+ "\n" + e._wdl.to_string() + "\nScore: " + score_string(e._avg_score)
			+ "\nTree nodes: " + int_to_round_string(s.nodes) + " (" + int_to_round_string((int)s.nps) + " N/s avg)"
			+ "\nIterations: " + int_to_round_string(s.iterations) + " (" + int_to_round_string((int)s.ips) + " I/s avg)"
			+ "\nForced explorations: " + to_string((long long)g_forced_fired)
			+ "\n\n" + s.exploration_variants
			+ "\n\nSTATIC EVAL\n" + _eval_components
			+ "\n\n" + s.tt_stats
			+ "\n" + buffer_status_text(s.arena_boards_used, s.arena_boards_cap, s.arena_nodes_used, s.arena_nodes_cap, s.tt_used, s.tt_cap, s.nodemap_used);
	}
	text += "\n\nFEN\n" + _current_fen + "\n\nPGN\n" + _global_pgn;
	const Rectangle r = _ui.page.map({ IN_X, 140.0f, IN_RIGHT - IN_X, 404.0f });
	slider_text(text, r.x, r.y, r.width, r.height, 15.0f * _ui.page.scale, &_details_slider, ui::TEXT, 6.0f * _ui.page.scale);
}

void GUI::draw_position_tab() {
	struct Item { Icon icon; Txt label; const char* key; UiAction action; };
	const auto section = [this](const float y, const Txt title, const initializer_list<Item> items) {
		_ui.text(tr(title), IN_X, y, S::body, ui::TEXT, true);
		int i = 0;
		for (const Item& it : items) {
			const Rectangle r = { IN_X + (i % 2) * (HALF_W + GAP), y + 21.0f + (i / 2) * (BUTTON_H + GAP), HALF_W, BUTTON_H };
			if (_ui.button(r, it.icon, tr(it.label), it.key)) ask(it.action);
			i++;
		}
	};
	section(102.0f, Txt::clipboard, { { Icon::paste, Txt::paste_fen, "V", UiAction::paste_fen }, { Icon::copy, Txt::copy_fen, "X", UiAction::copy_fen }, { Icon::copy, Txt::copy_pgn, "C", UiAction::copy_pgn } });
	section(245.0f, Txt::files, { { Icon::save, Txt::save, "S", UiAction::save }, { Icon::paste, Txt::load, "L", UiAction::load }, { Icon::camera, Txt::screenshot, "Tab", UiAction::screenshot } });
	section(388.0f, Txt::other, { { Icon::puzzle, Txt::puzzle, "Ctrl+P", UiAction::puzzle }, { Icon::globe, Txt::chesscom, "Q", UiAction::chesscom } });
	if (_ui.button({ PANEL_X, PRIMARY_Y, PANEL_W, PRIMARY_H }, Icon::add, tr(Txt::new_game), "Ctrl+N", St::primary, 24.0f))
		ask(UiAction::new_game);
}

void GUI::draw_settings_tab() {
	const auto toggle = [this](const float y, const Icon icon, const Txt label, const char* key, const bool on, const UiAction action) {
		if (_ui.toggle_row(IN_X, IN_RIGHT, y, icon, tr(label), key, on)) ask(action);
	};
	_ui.text(tr(Txt::search), IN_X, 102.0f, S::body, ui::TEXT, true);
	toggle(133.0f, Icon::branch, Txt::graph, "O", _tt_node_dag, UiAction::graph);
	toggle(177.0f, Icon::save, Txt::main_table, "I", _tt_main_search, UiAction::main_table);

	const float y = 223.0f;
	_ui.icon(Icon::chart, IN_X, y, 20.0f, ui::TEXT);
	_ui.text(tr(Txt::forced), IN_X + 28.0f, y, S::body, ui::TEXT);
	const int periods[5] = { FORCED_OFF, 1024, 256, 64, 16 };
	float w[5], total = 0.0f;
	for (int i = 0; i < 5; i++) {
		w[i] = _ui.text_width(i == 0 ? tr(Txt::off) : to_string(periods[i]), S::body, true) + 24.0f;
		total += w[i];
	}
	float x = IN_RIGHT - total - 2.0f;
	_ui.key_right("Y", x - GAP, y);
	_ui.box({ x, y - 20.0f, total + 2.0f, 40.0f }, ui::R_BUTTON, ui::TILE_RAISED, ui::LINE);
	x += 1.0f;
	for (int i = 0; i < 5; i++) {
		const bool on = i == 0 ? g_forced_every >= FORCED_OFF : g_forced_every == periods[i];
		if (_ui.segment({ x, y - 19.0f, w[i], 38.0f }, i == 0 ? tr(Txt::off) : to_string(periods[i]), on, i == 0, i == 4)) ask(UiAction::forced, periods[i]);
		x += w[i];
	}

	toggle(269.0f, Icon::bolt, Txt::boost, "Ctrl+B", get_boost_mode(), UiAction::boost);
	_ui.text(tr(Txt::site_link), IN_X, 317.0f, S::body, ui::TEXT, true);
	toggle(348.0f, Icon::link, Txt::follow_board, "Ctrl+Q", _binding_full, UiAction::follow_board);
	toggle(392.0f, Icon::bot, Txt::auto_play, "Ctrl+A", _click_bind, UiAction::auto_play);
	_ui.text(tr(Txt::window), IN_X, 439.0f, S::body, ui::TEXT, true);
	toggle(470.0f, Icon::full, Txt::full_screen, "F11", IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE), UiAction::full_screen);
}
