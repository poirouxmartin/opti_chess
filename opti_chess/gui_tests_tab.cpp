// Tests tab of the GUI: positions with their expected evaluation, Lichess puzzles, replay of a game, match
// against an earlier version. Lists, results and computations are in test_bench.h; this file draws them
// and runs the actions of their buttons.
// See also: gui_panel.cpp (the other tabs), ui.h (widgets), docs/TESTS-TAB.md.
#include "gui.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace {
	constexpr float PAD = 16.0f, GAP = 8.0f, PRIMARY_H = 56.0f, ROW_H = 27.0f;
	constexpr float SIDE_BY_SIDE = 500.0f; // tile where the list and the detail fit beside each other
	constexpr Color NO_BORDER = { 0, 0, 0, 0 };
	const string NO_VALUE = "\xE2\x80\x93", ARROW = " \xE2\x86\x92 ";
	using S = Ui::Size;
	using St = Ui::Style;
	using Al = Ui::Align;
	using Job = TestBench::Job;

	string label_of(const Score& s) { return eval_label(s.mate != 0 ? s.mate : s.cp, s.mate); }

	// "mate in 34": the distance matters less than the fact
	string reference_label(const Score& s) {
		if (s.mate == 0) return label_of(s);
		return string(tr(s.mate > 0 ? Txt::mate_in : Txt::mated_in)) + " " + to_string(abs(s.mate));
	}

	string thousands(const int n) { return n >= 1000 ? to_string(n / 1000) + "k" : to_string(n); }

	string percent1(const double x) {
		stringstream s;
		s << fixed << setprecision(1) << 100.0 * x << " %";
		return s.str();
	}

	// ">= 4" in words
	string bound_words(const string& text) {
		const size_t space = text.find(' ');
		const string sign = text.substr(0, space);
		return string(tr(sign == ">=" ? Txt::at_least : sign == "<=" ? Txt::at_most : sign == ">" ? Txt::above : Txt::below)) + text.substr(min(space, text.size()));
	}

	// The conditions of positions.txt, in the language of the interface
	string condition_label(const string& text) {
		if (text.rfind("best ", 0) == 0) return string(tr(Txt::best)) + text.substr(4);
		if (text.rfind("value ", 0) == 0) return string(tr(Txt::value)) + " " + bound_words(text.substr(6));
		if (text == "draw") return tr(Txt::draw);
		if (text == "no mate") return tr(Txt::no_false_mate);
		if (text == "stockfish") return tr(Txt::near_stockfish);
		return text;
	}

	Color verdict_color(const Verdict v) { return v == Verdict::pass ? ui::GOOD : v == Verdict::fail ? ui::TEXT : ui::DIM; }
}

void GUI::draw_verdict(const Verdict v, const float x, const float y_mid) {
	const Color c = verdict_color(v);
	_ui.ring(x, y_mid, 9.0f, c);
	if (v == Verdict::pass || v == Verdict::fail) _ui.icon(v == Verdict::pass ? Icon::check : Icon::cross, x - 6.0f, y_mid, 12.0f, c);
	else if (v == Verdict::open) _ui.text("?", x, y_mid, S::small, c, true, Al::center);
}

// Turns the wheel over `r` into a number of rows skipped, so that a row is never cut
void GUI::scroll_rows(const Rectangle& r, const int rows, const int visible, int& first) {
	if (_ui.hovered(r)) first -= (int)(3 * GetMouseWheelMove());
	first = clamp(first, 0, max(0, rows - visible));
	if (rows > visible) {
		const float h = r.height * visible / rows;
		_ui.box({ r.x + r.width - 3.0f, r.y + (r.height - h) * first / (rows - visible), 3.0f, h }, 1.5f, ui::LINE_STRONG, NO_BORDER);
	}
}

// Curve in pawns. bound: dashed line; marks: points circled; x_label: text under the axis for a value of x
void GUI::draw_curve(const Rectangle& r, const vector<pair<float, float>>& points, const float x_max, const optional<float> bound,
	const vector<int>& marks, const function<string(float)>& x_label) {
	constexpr float LIMIT = 15.0f; // a mate, or more, is drawn at the edge
	float low = 0.0f, high = 0.0f;
	const auto include = [&](const float v) {
		low = min(low, clamp(v, -LIMIT, LIMIT));
		high = max(high, clamp(v, -LIMIT, LIMIT));
	};
	for (auto const& [x, y] : points) include(y);
	if (bound) include(*bound);
	float step = 15.0f;
	for (const float s : { 0.5f, 1.0f, 2.0f, 5.0f })
		if ((high - low) / s <= 3.2f) { step = s; break; }
	low = floor(low / step) * step;
	high = max(ceil(high / step) * step, low + step);

	const Rectangle plot = { r.x + 42.0f, r.y + 6.0f, r.width - 50.0f, r.height - 26.0f };
	const auto at = [&](const float x, const float y) {
		return Vector2{ plot.x + plot.width * (x_max > 0.0f ? x / x_max : 0.0f), plot.y + plot.height * (high - clamp(y, low, high)) / (high - low) };
	};
	for (float v = low; v <= high + 0.01f; v += step) {
		const float y = at(0, v).y;
		_ui.box({ plot.x, y, plot.width, 1.0f }, 0.0f, ui::LINE, NO_BORDER);
		_ui.text(eval_label((int)lround(100 * v), 0, step < 1.0f), plot.x - 8.0f, y, S::small, ui::DIM, false, Al::right);
	}
	for (int i = 0; i <= 4; i++) {
		const float x = x_max * i / 4.0f;
		_ui.text(x_label(x), at(x, 0).x, r.y + r.height - 6.0f, S::small, ui::DIM, false, Al::center);
	}
	if (bound)
		for (float x = plot.x; x < plot.x + plot.width; x += 9.0f) {
			const float y = at(0, *bound).y;
			_ui.line({ x, y }, { min(x + 5.0f, plot.x + plot.width), y }, 1.5f, ui::GOOD);
		}
	for (size_t i = 1; i < points.size(); i++)
		_ui.line(at(points[i - 1].first, points[i - 1].second), at(points[i].first, points[i].second), 2.0f, ui::ACCENT_TEXT);
	for (const int i : marks) {
		const Vector2 p = at(points[i].first, points[i].second);
		_ui.box({ p.x - 3.5f, p.y - 3.5f, 7.0f, 7.0f }, 3.5f, ui::ACCENT, NO_BORDER);
	}
}

// Title of a page of the tab, and the way back to the positions
void GUI::draw_tests_title(const Rectangle& tile, const Txt title, const bool can_copy) {
	const float y = tile.y + 31.0f, right = tile.x + tile.width - PAD;
	const float back_w = _ui.button_width(tr(Txt::positions), "");
	if (_ui.button({ right - back_w, y - 16.0f, back_w, 32.0f }, Icon::list, tr(Txt::positions), "", St::normal, 16.0f)) _test_view = TestView::positions;
	float room = right - back_w - GAP - tile.x - PAD;
	if (can_copy) {
		if (_ui.button({ right - back_w - GAP - 40.0f, y - 16.0f, 40.0f, 32.0f }, Icon::copy, "", "", St::normal, 16.0f)) ask(UiAction::tests_copy);
		room -= 48.0f;
	}
	_ui.text(_ui.ellipsis(tr(title), room, S::body, true), tile.x + PAD, y, S::body, ui::TEXT, true);
}

// Big figures side by side, with their legend
void GUI::draw_test_figures(const float x0, const float y, const float right, const vector<pair<string, string>>& figures) {
	float x = x0;
	const Color colors[3] = { ui::ACCENT_TEXT, ui::TEXT, ui::CHANCE_WHITE };
	for (size_t i = 0; i < figures.size(); i++) {
		_ui.text(figures[i].first, x, y, S::big, colors[min(i, (size_t)2)], true);
		_ui.text(_ui.ellipsis(figures[i].second, right - x, S::small), x, y + 27.0f, S::small, ui::DIM);
		x += max(_ui.text_width(figures[i].first, S::big, true), _ui.text_width(figures[i].second, S::small)) + 26.0f;
	}
}

void GUI::draw_progress(const float x0, const float y, const float right, const float part) {
	const Rectangle r = { x0, y - 6.0f, right - x0, 12.0f };
	_ui.box(r, 6.0f, ui::TILE, ui::LINE);
	if (part > 0.0f) _ui.box({ r.x, r.y, max(12.0f, r.width * min(1.0f, part)), r.height }, 6.0f, ui::ACCENT, NO_BORDER);
}

void GUI::draw_tests_tab(const Rectangle& tile) {
	_tests.load();
	switch (_test_view) {
	case TestView::positions: draw_test_positions(tile); break;
	case TestView::puzzles: draw_test_puzzles(tile); break;
	case TestView::review: draw_test_review(tile); break;
	case TestView::match: draw_test_match(tile); break;
	}

	// Main buttons
	const float w = _layout.kind == UiLayout::Kind::wide ? main_buttons_width() : tile.width, y = _layout.primary_y;
	// Two buttons; the second one is an icon alone in a narrow column
	const bool narrow = tile.width < SIDE_BY_SIDE;
	const float second_w = narrow ? 44.0f : (w - GAP) / 2.0f;
	const Rectangle left = { tile.x, y, w - GAP - second_w, PRIMARY_H }, right = { tile.x + w - second_w, y, second_w, PRIMARY_H };
	const auto second = [&](const Icon icon, const Txt label) { return _ui.button(right, icon, narrow ? "" : tr(label), "", St::normal, narrow ? 20.0f : 24.0f); };
	const Job job = _tests.job();
	const bool here = job != Job::none && (int)job - 1 == (int)_test_view;
	if (_test_view != TestView::positions && job != Job::none) {
		// Another page can be running: the button says which one it stops
		const Txt names[] = { Txt::positions, Txt::lichess, Txt::replay, Txt::match };
		const string label = string(tr(Txt::stop)) + (here ? "" : " (" + string(tr(names[(int)job - 1])) + ")");
		if (_ui.button({ tile.x, y, w, PRIMARY_H }, Icon::stop, label, "", St::primary, 24.0f)) ask(UiAction::tests_stop);
		return;
	}
	switch (_test_view) {
	case TestView::positions: {
		// "Check all", then the three other pages
		struct { Icon icon; Txt label; TestView view; } const pages[3] = {
			{ Icon::puzzle, Txt::lichess, TestView::puzzles }, { Icon::lens, Txt::replay, TestView::review }, { Icon::bot, Txt::match, TestView::match } };
		float page_w[3], pages_w = 0.0f;
		for (int i = 0; i < 3; i++) pages_w += (page_w[i] = narrow ? 44.0f : _ui.button_width(tr(pages[i].label), "")) + GAP;
		const Rectangle first = { tile.x, y, w - pages_w, PRIMARY_H };
		if (job != Job::none) {
			if (_ui.button(first, Icon::stop, tr(Txt::stop), "", St::primary, 24.0f)) ask(UiAction::tests_stop);
		}
		else if (_ui.button(first, Icon::flask, tr(Txt::check_all), narrow ? "" : "Ctrl+T", St::primary, 24.0f)) ask(UiAction::tests_check_all);
		float x = first.x + first.width + GAP;
		for (int i = 0; i < 3; i++) {
			if (_ui.button({ x, y, page_w[i], PRIMARY_H }, pages[i].icon, narrow ? "" : tr(pages[i].label), "")) {
				_test_view = pages[i].view;
				_test_first_row = 0;
				if (_test_view == TestView::puzzles && _tests.puzzles.played == 0) ask(UiAction::puzzles_start);
				if (_test_view == TestView::match) _tests.refresh_engines();
			}
			x += page_w[i] + GAP;
		}
		break;
	}
	case TestView::puzzles:
		if (_ui.button(left, Icon::puzzle, tr(Txt::run_again), "", St::primary, 24.0f)) ask(UiAction::puzzles_start);
		if (second(Icon::copy, Txt::copy_result)) ask(UiAction::tests_copy);
		break;
	case TestView::review:
		if (_ui.button(left, Icon::paste, tr(Txt::paste_pgn), "", St::primary, 24.0f)) ask(UiAction::review_paste);
		if (second(Icon::board, Txt::board_game)) ask(UiAction::review_board);
		break;
	case TestView::match:
		if (_tests.match.played.empty() && _tests.match.error.empty()) {
			if (_ui.button({ tile.x, y, w, PRIMARY_H }, Icon::play, tr(Txt::start_match), "", St::primary, 24.0f)) ask(UiAction::match_start);
			break;
		}
		if (_ui.button(left, Icon::bot, tr(Txt::new_match), "", St::primary, 24.0f)) _tests.match = MatchRun();
		if (second(Icon::copy, Txt::copy_result)) ask(UiAction::tests_copy);
		break;
	}
}

// ---------- Positions ----------

void GUI::draw_test_positions(const Rectangle& tile) {
	const float x0 = tile.x + PAD, right = tile.x + tile.width - PAD;
	if (tile.width < SIDE_BY_SIDE) {
		// Narrow column: the list, or the detail
		if (_test_detail) draw_test_detail({ x0, tile.y, right - x0, tile.height });
		else draw_test_list({ x0, tile.y, right - x0, tile.height });
		return;
	}
	const float list_w = 0.367f * (right - x0);
	draw_test_list({ x0, tile.y, list_w, tile.height });
	_ui.box({ x0 + list_w + 10.0f, tile.y + 15.0f, 1.0f, tile.height - 30.0f }, 0.0f, ui::LINE, NO_BORDER);
	draw_test_detail({ x0 + list_w + 25.0f, tile.y, right - x0 - list_w - 25.0f, tile.height });
}

void GUI::draw_test_list(const Rectangle& r) {
	// Rows: the name of each section, then its positions
	struct Row { int position; string section; };
	vector<Row> rows;
	const vector<TestPosition>& list = _tests.positions;
	for (int i = 0; i < (int)list.size(); i++) {
		if (i == 0 || list[i].section != list[i - 1].section) rows.push_back({ -1, list[i].section });
		rows.push_back({ i, "" });
	}
	const float add_h = 32.0f, bottom = r.y + r.height - 22.0f - add_h - GAP;
	const Rectangle area = { r.x, r.y + 13.0f, r.width, bottom - r.y - 13.0f };
	const int visible = max(1, (int)(area.height / ROW_H));
	scroll_rows({ area.x, area.y, area.width + 6.0f, area.height }, (int)rows.size(), visible, _test_first_row);
	for (int k = 0; k < visible && _test_first_row + k < (int)rows.size(); k++) {
		const Row& row = rows[_test_first_row + k];
		const Rectangle box = { r.x, area.y + k * ROW_H, r.width, ROW_H };
		const float mid = box.y + ROW_H / 2.0f;
		if (row.position < 0) {
			int passed = 0, counted = 0;
			for (const TestPosition& p : list)
				if (p.section == row.section) {
					passed += p.verdict == Verdict::pass;
					counted += p.verdict == Verdict::pass || p.verdict == Verdict::fail;
				}
			const string count = counted > 0 ? to_string(passed) + " / " + to_string(counted) : "";
			_ui.text(count, box.x + box.width, mid, S::body, ui::DIM, false, Al::right);
			_ui.text(_ui.ellipsis(row.section, box.width - _ui.text_width(count, S::body) - GAP, S::body, true), box.x, mid, S::body, ui::TEXT, true);
			continue;
		}
		const TestPosition& p = list[row.position];
		const bool selected = row.position == _tests.selected;
		if (selected) _ui.box(box, 6.0f, ui::TILE_RAISED, ui::ACCENT);
		else if (_ui.hovered(box)) _ui.box(box, 6.0f, ui::TILE_RAISED, NO_BORDER);
		if (row.position == _tests.running_position()) _ui.icon(Icon::clock, box.x + 10.0f, mid, 18.0f, ui::ACCENT_TEXT);
		else draw_verdict(p.verdict, box.x + 19.0f, mid);
		_ui.text(_ui.ellipsis(p.name, box.width - 44.0f, S::small), box.x + 37.0f, mid, S::small, ui::CHANCE_WHITE);
		if (_ui.clicked(box)) ask(UiAction::tests_open, row.position);
	}
	if (_ui.button({ r.x, r.y + r.height - 22.0f - add_h, r.width, add_h }, Icon::add, tr(Txt::add_position), "", St::normal, 16.0f)) ask(UiAction::tests_add);
}

void GUI::draw_test_detail(const Rectangle& r) {
	if (_tests.selected >= (int)_tests.positions.size()) return;
	const TestPosition& p = _tests.positions[_tests.selected];
	const float right = r.x + r.width;
	const bool running = _tests.running_position() == _tests.selected;

	// Title
	float x = r.x, title_right = right - 28.0f, y = r.y + 25.0f;
	if (_layout.narrow) {
		if (_ui.button({ x, y - 14.0f, 32.0f, 28.0f }, Icon::prev, "", "", St::normal, 16.0f)) _test_detail = false;
		x += 40.0f;
	}
	if (p.added) {
		if (_ui.button({ title_right - 30.0f, y - 14.0f, 32.0f, 28.0f }, Icon::trash, "", "", St::normal, 16.0f)) ask(UiAction::tests_remove, _tests.selected);
		title_right -= 38.0f;
	}
	_ui.text(_ui.ellipsis(p.title, title_right - x, S::body, true), x, y, S::body, ui::CHANCE_WHITE, true);
	if (running) _ui.icon(Icon::clock, right - 20.0f, y, 20.0f, ui::ACCENT_TEXT);
	else draw_verdict(p.verdict, right - 10.0f, y);

	// The two best moves
	const float card_w = (r.width - GAP) / 2.0f;
	const auto card = [&](const float cx, const string& move, const string& value, const string& who, const Color ink) {
		const Rectangle box = { cx, r.y + 44.0f, card_w, 80.0f };
		_ui.box(box, ui::R_BUTTON, ui::TILE, ui::LINE);
		_ui.text(_ui.ellipsis(move, card_w - 24.0f, S::big, true), cx + 12.0f, box.y + 23.0f, S::big, ink, true);
		_ui.text(value, cx + 12.0f, box.y + 46.0f, S::body, ink);
		_ui.text(_ui.ellipsis(who, card_w - 24.0f, S::small), cx + 12.0f, box.y + 65.0f, S::small, ui::DIM);
	};
	if (p.curve.empty()) card(r.x, NO_VALUE, running ? "..." : tr(Txt::not_checked), "GrogrosZero", ui::ACCENT_TEXT);
	else card(r.x, p.curve.back().best, label_of(p.curve.back().score), "GrogrosZero", ui::ACCENT_TEXT);
	const string stockfish = p.added ? "Stockfish" : _tests.stockfish_name();
	if (p.stockfish.empty()) card(r.x + card_w + GAP, NO_VALUE, "", _tests.stockfish().empty() ? tr(Txt::no_stockfish) : stockfish, ui::CHANCE_WHITE);
	else card(r.x + card_w + GAP, p.stockfish[0].san, reference_label(p.stockfish[0].score), stockfish, ui::CHANCE_WHITE);

	// What is expected, each condition with its own result
	y = r.y + 141.0f;
	const vector<Condition> conditions = check_conditions(p);
	const bool undecided = p.expected.rfind("undecided:", 0) == 0;
	x = r.x;
	if (!_layout.narrow) {
		const string head = tr(undecided ? Txt::to_decide : known_failure(p) && p.verdict != Verdict::pass ? Txt::known_failure : Txt::expected);
		_ui.text(head, x, y, S::small, ui::DIM);
		x += _ui.text_width(head, S::small) + 10.0f;
	}
	const bool judged = p.done >= p.iterations && !running;
	for (const Condition& c : conditions) {
		const string label = _ui.ellipsis(condition_label(c.text), right - x - 18.0f, S::small, true);
		const Color ink = judged && c.verdict == Verdict::pass ? ui::GOOD : judged && c.verdict == Verdict::fail ? ui::TEXT : ui::CHANCE_WHITE;
		_ui.text(label, x, y, S::small, ink, true);
		x += _ui.text_width(label, S::small, true) + 4.0f;
		if (judged && (c.verdict == Verdict::pass || c.verdict == Verdict::fail)) _ui.icon(c.verdict == Verdict::pass ? Icon::check : Icon::cross, x, y, 12.0f, ink);
		x += 24.0f;
	}

	// Value over time
	y += 21.0f;
	_ui.text(tr(Txt::by_iterations), r.x, y, S::small, ui::DIM);
	string bound_label;
	double bound = 0.0;
	const bool has_bound = expected_bound(p, bound_label, bound);
	if (has_bound) _ui.text("- - " + (bound_label == "0.00" ? bound_label : bound_words(bound_label)), right, y, S::small, ui::GOOD, false, Al::right);
	vector<pair<float, float>> points;
	for (const CurvePoint& c : p.curve) points.push_back({ (float)c.x, (float)score_pawns(c.score) });
	draw_curve({ r.x, y + 9.0f, r.width, 128.0f }, points, (float)max(p.iterations, p.done), has_bound ? optional<float>((float)bound) : nullopt, {},
		[](const float v) { return thousands((int)v); });

	// Values of the moves
	y += 152.0f;
	const float c1 = r.x + 0.33f * r.width, c2 = r.x + 0.665f * r.width;
	_ui.text(tr(Txt::move), r.x, y, S::small, ui::DIM);
	_ui.text("GrogrosZero", c1, y, S::small, ui::DIM);
	_ui.text(stockfish, c2, y, S::small, ui::DIM);
	const float controls_y = r.y + r.height - 50.0f, copy_y = controls_y - 40.0f;
	const int rows = max(1, (int)((copy_y - 6.0f - y - 9.0f) / 19.0f));
	// Before the first check: the moves of Stockfish alone
	const vector<MoveScore>& moves = p.moves.empty() ? p.stockfish : p.moves;
	for (int i = 0; i < min(rows, (int)moves.size()); i++) {
		y += 19.0f;
		const MoveScore* reference = p.reference(moves[i].san);
		_ui.text(moves[i].san, r.x, y, S::small, ui::CHANCE_WHITE, true);
		_ui.text(p.moves.empty() ? NO_VALUE : label_of(moves[i].score), c1, y, S::small, ui::ACCENT_TEXT);
		_ui.text(reference != nullptr ? reference_label(reference->score) : NO_VALUE, c2, y, S::small, ui::CHANCE_WHITE);
	}

	if (_ui.button({ r.x, copy_y, r.width, 32.0f }, Icon::copy, tr(Txt::copy_report), "", St::normal, 16.0f)) ask(UiAction::tests_copy);

	// Length of the check, kept for each position
	const float mid = controls_y + 16.0f, segment_w = 48.0f;
	x = r.x;
	if (r.width >= 340.0f) {
		_ui.text(tr(Txt::iterations), x, mid, S::small, ui::DIM);
		x += _ui.text_width(tr(Txt::iterations), S::small) + 10.0f;
	}
	_ui.box({ x, controls_y, 3 * segment_w + 2.0f, 32.0f }, ui::R_BUTTON, ui::TILE_RAISED, ui::LINE);
	for (int i = 0; i < 3; i++)
		if (_ui.segment({ x + 1.0f + i * segment_w, controls_y + 1.0f, segment_w, 30.0f }, thousands(TEST_ITERATIONS[i]), p.iterations == TEST_ITERATIONS[i], i == 0, i == 2) && !running)
			ask(UiAction::tests_iterations, TEST_ITERATIONS[i]);
	x += 3 * segment_w + 2.0f + GAP;
	if (_tests.job() == Job::none) {
		if (_ui.button({ x, controls_y, right - x, 32.0f }, Icon::flask, tr(Txt::check), "", St::normal, 16.0f)) ask(UiAction::tests_check, _tests.selected);
	}
	else if (running) _ui.text(thousands(p.done) + " / " + thousands(p.iterations), right, mid, S::small, ui::ACCENT_TEXT, false, Al::right);
}

// ---------- Lichess puzzles ----------

void GUI::draw_test_puzzles(const Rectangle& tile) {
	const PuzzleRun& run = _tests.puzzles;
	const float x0 = tile.x + PAD, right = tile.x + tile.width - PAD, bottom = tile.y + tile.height;
	const bool narrow = tile.width < SIDE_BY_SIDE;
	draw_tests_title(tile, Txt::lichess, false);

	const int total = (int)run.puzzles.size(), difference = run.against_reference();
	vector<pair<string, string>> figures = { { run.played > 0 ? percent1((double)run.solved / run.played) : NO_VALUE, tr(Txt::solved) },
		{ to_string(run.solved), string(tr(Txt::of)) + " " + to_string(run.played) + " " + tr(Txt::played) } };
	if (!run.reference.empty() && !narrow)
		figures.push_back({ (difference > 0 ? "+" : "") + to_string(difference), string(tr(Txt::against)) + " " + run.reference_name + ", " + tr(Txt::same_puzzles) });
	draw_test_figures(x0, tile.y + 80.0f, right, figures);

	float y = tile.y + 137.0f;
	draw_progress(x0, y, right, total > 0 ? (float)run.played / total : 0.0f);
	y += 20.0f;
	_ui.text(to_string(run.played) + " / " + to_string(total), x0, y, S::small, ui::DIM);
	string left = to_string(PUZZLE_ITERATIONS) + " " + tr(Txt::per_puzzle);
	if (_tests.job() == Job::puzzles && run.played > 100) {
		const int seconds = (int)(run.seconds * (total - run.played) / run.played);
		left = string(tr(Txt::about)) + " " + (seconds >= 60 ? to_string((seconds + 30) / 60) + " min" : to_string(seconds) + " s") + " " + tr(Txt::left);
	}
	_ui.text(left, right, y, S::small, ui::DIM, false, Al::right);

	// Solved by rating
	y += 31.0f;
	const float bars_w = narrow ? right - x0 : 0.48f * (right - x0);
	const float list_top = y;
	_ui.text(tr(Txt::by_rating), x0, y, S::body, ui::TEXT, true);
	for (const PuzzleRun::Band& b : run.bands()) {
		y += narrow ? 22.0f : 29.0f;
		const string label = b.from == 0 ? string(tr(Txt::up_to)) + " " + to_string(b.to) : b.to > 10000 ? string(tr(Txt::over)) + " " + to_string(b.from)
			: to_string(b.from) + " " + tr(Txt::to) + " " + to_string(b.to);
		_ui.text(label, x0, y, S::small, ui::DIM);
		const Rectangle bar = { x0 + 92.0f, y - 5.0f, bars_w - 92.0f - 52.0f, 10.0f };
		_ui.box(bar, 5.0f, ui::TILE_RAISED, NO_BORDER);
		const float part = b.played > 0 ? (float)b.solved / b.played : 0.0f;
		if (part > 0.0f) _ui.box({ bar.x, bar.y, max(10.0f, bar.width * part), bar.height }, 5.0f, ui::CHANCE_WHITE, NO_BORDER);
		_ui.text(b.played > 0 ? to_string((int)lround(100 * part)) + " %" : NO_VALUE, x0 + bars_w, y, S::small, ui::CHANCE_WHITE, true, Al::right);
	}

	// Missed puzzles, last one first
	const float lx = narrow ? x0 : x0 + 0.52f * (right - x0);
	y = narrow ? y + 26.0f : list_top;
	_ui.text(tr(Txt::missed), lx, y, S::body, ui::TEXT, true);
	y += 13.0f;
	const Rectangle area = { lx, y, right - lx, bottom - 12.0f - y };
	const int visible = max(0, (int)(area.height / 26.0f));
	scroll_rows(area, (int)run.missed.size(), visible, _test_first_row);
	for (int k = 0; k < visible && _test_first_row + k < (int)run.missed.size(); k++) {
		const int i = run.missed[_test_first_row + k];
		const Rectangle row = { lx, y + 26.0f * k, area.width - 6.0f, 26.0f };
		const float mid = row.y + 13.0f;
		if (_ui.hovered(row)) _ui.box(row, 6.0f, ui::TILE_RAISED, NO_BORDER);
		draw_verdict(Verdict::fail, lx + 12.0f, mid);
		_ui.text(run.puzzles[i].san, lx + 30.0f, mid, S::small, ui::CHANCE_WHITE, true);
		// A right move whose value does not show the gain is not solved (PuzzleRunner)
		_ui.text(run.chosen[i] == run.puzzles[i].san ? tr(Txt::value_too_low) : string(tr(Txt::not_move)) + " " + run.chosen[i], lx + 0.42f * area.width, mid, S::small, ui::DIM);
		_ui.text(to_string(run.puzzles[i].rating), row.x + row.width - 4.0f, mid, S::small, ui::DIM, false, Al::right);
		if (_ui.clicked(row)) ask(UiAction::puzzle_open, i);
	}
}

// ---------- Replay of a game ----------

void GUI::draw_test_review(const Rectangle& tile) {
	const GameReview& review = _tests.review;
	const float x0 = tile.x + PAD, right = tile.x + tile.width - PAD, bottom = tile.y + tile.height;
	const bool narrow = tile.width < SIDE_BY_SIDE, running = _tests.job() == Job::review;
	draw_tests_title(tile, narrow ? Txt::replay : Txt::replay_game, !review.points.empty() && !running);
	if (review.points.empty()) {
		const float cx = tile.x + tile.width / 2.0f, cy = tile.y + tile.height / 2.0f;
		_ui.icon(Icon::lens, cx - 24.0f, cy - 40.0f, 48.0f, ui::LINE_STRONG);
		_ui.text(tr(Txt::replay_hint_1), cx, cy + 8.0f, S::body, ui::DIM, false, Al::center);
		_ui.text(tr(Txt::replay_hint_2), cx, cy + 32.0f, S::body, ui::DIM, false, Al::center);
		return;
	}

	float y = tile.y + 65.0f;
	const int total = (int)review.points.size();
	const string judge = string(tr(Txt::values_by)) + " " + review.judge + (running || review.known < total ? ", " + to_string(review.known) + " / " + to_string(total) : "");
	const float judge_w = _ui.text_width(judge, S::small);
	const string players = (review.game.white.empty() ? tr(Txt::white) : review.game.white) + " - " + (review.game.black.empty() ? tr(Txt::black) : review.game.black) + "  " + review.game.result;
	_ui.text(_ui.ellipsis(players, narrow ? right - x0 : right - x0 - judge_w - 16.0f, S::body, true), x0, y, S::body, ui::CHANCE_WHITE, true);
	if (narrow) y += 22.0f;
	_ui.text(judge, narrow ? x0 : right, y, S::small, ui::DIM, false, narrow ? Al::left : Al::right);
	y += 24.0f;
	if (running) draw_progress(x0, y, right, (float)review.known / total);
	else if (!review.game.error.empty()) _ui.text(string(tr(Txt::pgn_stops)) + " " + review.game.error, x0, y, S::small, ui::ACCENT_TEXT);

	// Value of every position, the drops marked
	const vector<GameReview::Drop> drops = review.drops();
	vector<pair<float, float>> points;
	for (int i = 0; i < total && review.points[i].known; i++) points.push_back({ (float)i, (float)score_pawns(review.points[i].score) });
	vector<int> marks;
	for (auto const& d : drops)
		if (d.ply + 1 < (int)points.size()) marks.push_back(d.ply + 1);
	y += 14.0f;
	draw_curve({ x0, y, right - x0, 132.0f }, points, (float)(total - 1), nullopt, marks, [&](const float v) {
		const string n = review.move_number(min((int)lround(v), total - 1));
		return n.substr(0, n.find('.'));
	});

	// The drops
	y += 154.0f;
	_ui.text(_ui.ellipsis(string(tr(Txt::drops)) + (drops.empty() ? "" : " (" + to_string(drops.size()) + ")"), right - x0, S::body, true), x0, y, S::body, ui::TEXT, true);
	y += 13.0f;
	if (drops.empty() && !running) _ui.text(tr(Txt::no_drop), x0, y + 13.0f, S::small, ui::DIM);
	const Rectangle area = { x0, y, right - x0, bottom - 12.0f - y };
	const int visible = max(0, (int)(area.height / 26.0f));
	scroll_rows(area, (int)drops.size(), visible, _test_first_row);
	for (int k = 0; k < visible && _test_first_row + k < (int)drops.size(); k++) {
		const GameReview::Drop& d = drops[_test_first_row + k];
		const Rectangle row = { x0, y + 26.0f * k, area.width - 6.0f, 26.0f };
		const float mid = row.y + 13.0f, w = row.width;
		if (_ui.hovered(row)) _ui.box(row, 6.0f, ui::TILE_RAISED, NO_BORDER);
		_ui.text(review.move_number(d.ply) + d.move, x0 + 6.0f, mid, S::small, ui::CHANCE_WHITE, true);
		_ui.text(string(tr(Txt::best)) + " " + d.best, x0 + (narrow ? 0.25f : 0.27f) * w, mid, S::small, ui::DIM);
		_ui.text(label_of(d.before) + ARROW + label_of(d.after), narrow ? row.x + w - 4.0f : x0 + 0.53f * w, mid, S::small, ui::CHANCE_WHITE, false, narrow ? Al::right : Al::left);
		if (!narrow) _ui.text(eval_label(-(int)lround(100 * d.loss), 0), row.x + w - 6.0f, mid, S::small, ui::ACCENT_TEXT, true, Al::right);
		if (_ui.clicked(row)) ask(UiAction::review_open, d.ply);
	}
}

// ---------- Match ----------

void GUI::draw_test_match(const Rectangle& tile) {
	const MatchRun& match = _tests.match;
	const float x0 = tile.x + PAD, right = tile.x + tile.width - PAD, bottom = tile.y + tile.height;
	const bool narrow = tile.width < SIDE_BY_SIDE, running = _tests.job() == Job::match;
	draw_tests_title(tile, narrow ? Txt::match : Txt::match_title, false);
	const string time = to_string(MATCH_BASE_MS / 1000) + " s + " + eval_label(MATCH_INCREMENT_MS / 10, 0, 1).substr(1) + " s";
	float y = tile.y + 72.0f;

	if (!running && match.played.empty() && match.error.empty()) {
		// Choice of the opponent and of the number of games
		_ui.text(tr(Txt::opponent), x0, y, S::body, ui::TEXT, true);
		y += 16.0f;
		const float games_y = bottom - 96.0f;
		const Rectangle area = { x0, y, right - x0, games_y - 30.0f - y };
		if (_tests.engines.empty()) {
			_ui.text(tr(Txt::no_engine_1), x0, y + 14.0f, S::small, ui::DIM);
			_ui.text(tr(Txt::no_engine_2), x0, y + 34.0f, S::small, ui::DIM);
		}
		const int visible = (int)(area.height / 36.0f);
		scroll_rows(area, (int)_tests.engines.size(), visible, _test_first_row);
		for (int k = 0; k < visible && _test_first_row + k < (int)_tests.engines.size(); k++) {
			const int i = _test_first_row + k;
			const Rectangle row = { x0, y + 36.0f * k, area.width - 6.0f, 32.0f };
			const bool on = i == _tests.engine;
			_ui.box(row, 6.0f, on || _ui.hovered(row) ? ui::TILE_RAISED : ui::TILE, on ? ui::ACCENT : ui::LINE);
			const string& path = _tests.engines[i];
			const size_t slash = path.find_last_of("/\\");
			const string name = path.substr(slash == string::npos ? 0 : slash + 1);
			_ui.icon(Icon::bot, row.x + 10.0f, row.y + 16.0f, 16.0f, on ? ui::ACCENT_TEXT : ui::DIM);
			_ui.text(_ui.ellipsis(name.substr(0, name.size() - 4), row.width - 44.0f, S::body), row.x + 34.0f, row.y + 16.0f, S::body, on ? ui::ACCENT_TEXT : ui::CHANCE_WHITE);
			if (_ui.clicked(row)) _tests.engine = i;
		}
		_ui.text(tr(Txt::games), x0, games_y, S::body, ui::TEXT, true);
		const float w = 62.0f;
		_ui.box({ x0, games_y + 18.0f, 3 * w + 2.0f, 40.0f }, ui::R_BUTTON, ui::TILE_RAISED, ui::LINE);
		for (int i = 0; i < 3; i++)
			if (_ui.segment({ x0 + 1.0f + i * w, games_y + 19.0f, w, 38.0f }, to_string(MATCH_GAMES[i]), _tests.games == MATCH_GAMES[i], i == 0, i == 2)) _tests.games = MATCH_GAMES[i];
		const float tx = narrow ? x0 : x0 + 3 * w + 18.0f;
		_ui.text(string(tr(Txt::clock_each)) + " " + time, tx, narrow ? games_y + 74.0f : games_y + 30.0f, S::small, ui::DIM);
		if (!narrow) _ui.text(tr(Txt::both_colours), tx, games_y + 48.0f, S::small, ui::DIM);
		return;
	}

	// Score
	_ui.text(_ui.ellipsis(string(tr(Txt::against)) + " " + match.opponent + ", " + time, right - x0, S::small), x0, tile.y + 54.0f, S::small, ui::DIM);
	const int played = (int)match.played.size();
	double elo = 0.0, margin = 0.0;
	const bool has_elo = match.elo(elo, margin);
	draw_test_figures(x0, tile.y + 86.0f, right, {
		{ played > 0 ? percent1(match.score()) : NO_VALUE, tr(Txt::score) },
		{ to_string(match.won()) + " - " + to_string(match.drawn()) + " - " + to_string(match.lost()), tr(Txt::won_drawn_lost) },
		{ has_elo ? (elo > 0 ? "+" : "") + to_string((int)lround(elo)) : NO_VALUE, has_elo ? "Elo, \xC2\xB1 " + to_string((int)lround(margin)) : "Elo" } });
	y = tile.y + 143.0f;
	draw_progress(x0, y, right, (float)played / match.games);
	y += 20.0f;
	_ui.text(to_string(played) + " / " + to_string(match.games), x0, y, S::small, ui::DIM);
	if (!match.error.empty()) _ui.text(tr(Txt::interrupted), right, y, S::small, ui::ACCENT_TEXT, false, Al::right);
	else if (running && match.current_game > 0)
		_ui.text(string(tr(Txt::game)) + " " + to_string(match.current_game) + ", " + tr(Txt::move_word) + " " + to_string((match.current_ply + 1) / 2), right, y, S::small, ui::DIM, false, Al::right);

	// Games, last one first
	y += 30.0f;
	_ui.text(tr(Txt::games_open), x0, y, S::body, ui::TEXT, true);
	y += 13.0f;
	const Rectangle area = { x0, y, right - x0, bottom - 12.0f - y };
	const int visible = max(0, (int)(area.height / 26.0f));
	scroll_rows(area, played, visible, _test_first_row);
	for (int k = 0; k < visible && _test_first_row + k < played; k++) {
		const int i = played - 1 - _test_first_row - k;
		const MatchRun::Game& g = match.played[i];
		const Rectangle row = { x0, y + 26.0f * k, area.width - 6.0f, 26.0f };
		const float mid = row.y + 13.0f, w = row.width;
		if (_ui.hovered(row)) _ui.box(row, 6.0f, ui::TILE_RAISED, NO_BORDER);
		const bool is_draw = g.result == "1/2-1/2", win = !is_draw && g.new_is_white == (g.result == "1-0");
		_ui.text(to_string(i + 1), x0 + 24.0f, mid, S::small, ui::DIM, false, Al::right);
		_ui.text(tr(is_draw ? Txt::drawn : win ? Txt::won : Txt::lost), x0 + 38.0f, mid, S::small, is_draw ? ui::CHANCE_WHITE : win ? ui::GOOD : ui::TEXT, true);
		_ui.text(string(tr(Txt::with)) + " " + tr(g.new_is_white ? Txt::white : Txt::black), x0 + 0.24f * w, mid, S::small, ui::DIM);
		_ui.text(to_string(((int)g.sans.size() + 1) / 2) + " " + tr(Txt::moves), x0 + 0.52f * w, mid, S::small, ui::DIM);
		const Txt reason = g.reason == "mate" ? Txt::mate : g.reason == "time" ? Txt::on_time : g.reason == "illegal" ? Txt::illegal : g.reason == "length" ? Txt::too_long : Txt::draw;
		_ui.text(tr(reason), row.x + w - 6.0f, mid, S::small, ui::DIM, false, Al::right);
		if (_ui.clicked(row)) ask(UiAction::match_open, i);
	}
}

// ---------- Actions ----------

// Puts a game on the board, at the position before the move `ply`; the arrows go through the rest
void GUI::load_game(const PgnGame& game, const int ply) {
	if (game.fens.empty()) return;
	load_FEN(game.fens[0], false);
	if (!_board_orientation) switch_orientation();
	std::lock_guard<std::mutex> lock(_tree_mutex);
	GameTreeNode* target = _game_tree._root;
	for (int i = 0; i < (int)game.moves.size(); i++) {
		_game_tree.add_child(game.moves[i], "");
		if (!_game_tree.select_next_node(game.moves[i])) break;
		if (i + 1 == ply) target = _game_tree._current_node;
	}
	_game_tree._current_node = target;
	install_position(target->_board); // a pool-owned copy, as in select_previous_node
	_pgn = _game_tree.tree_display();
	log_position("game");
}

void GUI::replay_pgn(const string& pgn) {
	_test_view = TestView::review;
	if (_tests.start_review(pgn)) {
		_test_first_row = 0;
		load_game(_tests.review.game, 0);
	}
	else notify(_tests.job() != Job::none ? Txt::job_running : Txt::bad_pgn);
}

void GUI::run_tests_action(const UiAction action, const int arg) {
	const auto copy = [&](const string& text) {
		SetClipboardText(text.c_str());
		notify(Txt::report_copied);
	};
	switch (action) {
	case UiAction::tests_open:
		if (arg >= (int)_tests.positions.size()) break;
		_tests.selected = arg;
		_test_detail = true;
		load_FEN(_tests.positions[arg].fen);
		break;
	case UiAction::tests_check: _tests.check(arg); break;
	case UiAction::tests_check_all: _tests.check_all(); break;
	case UiAction::tests_stop: _tests.stop(); break;
	case UiAction::tests_iterations: _tests.set_iterations(_tests.selected, arg); break;
	case UiAction::tests_add:
		if (_tests.add_position(_board->to_fen())) {
			_test_first_row = 1 << 20; // to the end of the list
			_test_detail = true;
			_tests.check(_tests.selected);
		}
		else notify(Txt::already_there);
		break;
	case UiAction::tests_remove:
		_tests.remove_added(arg);
		_test_detail = false;
		break;
	case UiAction::tests_copy:
		if (_test_view == TestView::puzzles) copy(_tests.puzzles.report());
		else if (_test_view == TestView::review) copy(_tests.review.report());
		else if (_test_view == TestView::match) copy(_tests.match.report());
		else if (_tests.selected < (int)_tests.positions.size()) copy(bug_report(_tests.positions[_tests.selected]));
		break;
	case UiAction::puzzles_start:
		_test_first_row = 0;
		if (!_tests.start_puzzles() && _tests.job() == Job::none) notify(Txt::no_puzzles);
		break;
	case UiAction::puzzle_open: load_FEN(_tests.puzzles.puzzles[arg].fen); break;
	case UiAction::review_paste: {
		const char* text = GetClipboardText(); // null when it holds no text
		replay_pgn(text != nullptr ? text : "");
		break;
	}
	case UiAction::review_board: replay_pgn(_global_pgn); break;
	case UiAction::review_open: load_game(_tests.review.game, arg); break;
	case UiAction::match_start:
		_test_first_row = 0;
		if (!_tests.start_match()) notify(Txt::no_engine_1);
		break;
	case UiAction::match_open:
		if (arg < (int)_tests.match.played.size()) load_game(parse_pgn(_tests.match.pgn(_tests.match.played[arg])), 0);
		break;
	default: break;
	}
}

// Each frame: results of the running job, and a PGN file dropped on the window
void GUI::update_tests() {
	_tests.poll();
	if (!IsFileDropped()) return;
	const FilePathList files = LoadDroppedFiles();
	stringstream text;
	if (files.count > 0) text << ifstream(files.paths[0], ios::binary).rdbuf();
	UnloadDroppedFiles(files);
	_tab = UiTab::tests;
	replay_pgn(text.str());
}
