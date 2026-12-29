#include "test_bench.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace {
	constexpr const char* POSITIONS_FILE = "resources/tests/positions.txt";
	constexpr const char* REFERENCE_ENGINE_FILE = "resources/tests/stockfish.txt";
	constexpr const char* KNOWN_FAILURE = "known failure:";
	constexpr const char* ADDED_FILE = "data/test_positions.txt";
	constexpr const char* ITERATIONS_FILE = "data/test_iterations.txt";
	constexpr const char* PUZZLES_FILE = "tests/lichess_5000.txt";
	constexpr const char* REFERENCE_FILE = "tests/lichess_5000_ref.txt";
	constexpr const char* REVIEW_FILE = "data/review.pgn";
	constexpr const char* ADDED_SECTION = "Added positions";
	constexpr double DRAW_BAND = 0.50;  // pawns
	constexpr double MATE_PAWNS = 1000.0;
	constexpr double REVIEW_CLAMP = 10.0; // +15 to +12 is not a mistake

	string trim(const string& s) {
		const size_t from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
		return from == string::npos ? "" : s.substr(from, to - from + 1);
	}

	vector<string> split(const string& s, const char separator) {
		vector<string> parts;
		std::stringstream in(s);
		for (string part; std::getline(in, part, separator);) parts.push_back(trim(part));
		return parts;
	}

	vector<string> words(const string& s) {
		std::istringstream in(s);
		vector<string> result;
		for (string w; in >> w;) result.push_back(w);
		return result;
	}

	string read_file(const string& path) {
		std::ifstream in(path, std::ios::binary);
		std::stringstream text;
		text << in.rdbuf();
		return text.str();
	}

	string pawns_label(const double pawns) {
		std::ostringstream s;
		if (pawns != 0.0) s << std::showpos;
		s << std::fixed << std::setprecision(2) << pawns;
		return s.str();
	}

	string score_label(const Score& s) {
		if (s.mate != 0) return string(s.mate > 0 ? "White" : "Black") + " mates in " + std::to_string(std::abs(s.mate));
		return pawns_label(s.cp / 100.0);
	}

	bool white_to_move(const string& fen) { return fen.find(" b ") == string::npos; }

	string pad(string s, const size_t width) {
		s.resize(std::max(s.size(), width), ' ');
		return s;
	}

	double seconds_since(const std::chrono::steady_clock::time_point t) {
		return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
	}
}

// ---------- Values ----------

string score_token(const Score& s) {
	const int v = s.mate != 0 ? s.mate : s.cp;
	return (s.mate != 0 ? "#" : "") + string(v > 0 ? "+" : "") + std::to_string(v);
}

Score parse_score(const string& token) {
	Score s;
	const bool mate = !token.empty() && token[0] == '#';
	(mate ? s.mate : s.cp) = std::atoi(token.c_str() + mate);
	return s;
}

double score_pawns(const Score& s) {
	if (s.mate != 0) return s.mate > 0 ? MATE_PAWNS : -MATE_PAWNS;
	return s.cp / 100.0;
}

// ---------- Positions ----------

const MoveScore* TestPosition::reference(const string& san) const {
	for (const MoveScore& m : stockfish)
		if (m.san == san) return &m;
	return nullptr;
}

void TestPosition::clear_result() {
	verdict = Verdict::none;
	curve.clear();
	moves.clear();
	mates.clear();
	done = full = 0;
	crashed = false;
	seconds = 0.0;
}

vector<TestPosition> parse_positions(const string& text) {
	vector<TestPosition> result;
	std::stringstream in(text);
	for (string line; std::getline(in, line);) {
		line = trim(line);
		if (line.empty() || line[0] == '#') continue;
		vector<string> f = split(line, '|');
		if (f.size() < 5) continue;
		TestPosition p;
		p.section = f[0], p.name = f[1], p.title = f[2], p.fen = f[3], p.expected = f[4];
		Board b;
		b.from_fen(p.fen);
		if (!b.fen_ok()) continue;
		if (f.size() > 5)
			for (const string& part : split(f[5], ',')) {
				const vector<string> w = words(part);
				if (w.size() == 2) p.stockfish.push_back({ w[0], parse_score(w[1]) });
			}
		result.push_back(p);
	}
	return result;
}

string position_line(const TestPosition& p) {
	string line = p.section + "|" + p.name + "|" + p.title + "|" + p.fen + "|" + p.expected + "|";
	for (size_t i = 0; i < p.stockfish.size(); i++)
		line += (i > 0 ? ", " : "") + p.stockfish[i].san + " " + score_token(p.stockfish[i].score);
	return line;
}

static Verdict check_condition(const TestPosition& p, const string& text) {
	if (p.curve.empty()) return Verdict::none;
	const CurvePoint& last = p.curve.back();
	const double value = score_pawns(last.score);
	const vector<string> w = words(text);
	const auto verdict = [](const bool ok) { return ok ? Verdict::pass : Verdict::fail; };
	if (w.empty()) return Verdict::open;
	if (w[0] == "best") return verdict(std::find(w.begin() + 1, w.end(), last.best) != w.end());
	if (w[0] == "draw") return verdict(std::abs(value) < DRAW_BAND);
	if (w[0] == "value" && w.size() == 3) {
		const double bound = std::atof(w[2].c_str());
		return verdict(w[1] == ">=" ? value >= bound : w[1] == "<=" ? value <= bound : w[1] == ">" ? value > bound : value < bound);
	}
	if (text == "no mate") {
		// A mate received after a bad move can be real; one given by the side to move, or as the value of the position, is not
		return verdict(p.mates.empty() && std::none_of(p.curve.begin(), p.curve.end(), [](const CurvePoint& c) { return c.score.mate != 0; }));
	}
	if (w[0] == "stockfish") {
		const MoveScore* chosen = p.reference(last.best);
		if (chosen == nullptr || p.stockfish.empty()) return Verdict::open;
		const double loss = (score_pawns(p.stockfish[0].score) - score_pawns(chosen->score)) * (white_to_move(p.fen) ? 1 : -1);
		return verdict(loss <= DRAW_BAND);
	}
	return Verdict::open; // unknown condition: never shown as good
}

vector<Condition> check_conditions(const TestPosition& p) {
	static const string UNDECIDED = "undecided:";
	vector<Condition> result;
	if (p.expected.rfind(UNDECIDED, 0) == 0) {
		string rest = p.expected.substr(UNDECIDED.size());
		for (size_t at; (at = rest.find(" or ")) != string::npos; rest = rest.substr(at + 4)) result.push_back({ trim(rest.substr(0, at)) });
		result.push_back({ trim(rest) });
	}
	else for (const string& c : split(known_failure(p) ? p.expected.substr(string(KNOWN_FAILURE).size()) : p.expected, ';')) result.push_back({ c });
	for (Condition& c : result) c.verdict = check_condition(p, c.text);
	return result;
}

Verdict check_position(const TestPosition& p) {
	if (p.curve.empty()) return Verdict::none;
	if (p.expected.rfind("undecided:", 0) == 0) return Verdict::open;
	Verdict result = Verdict::pass;
	for (const Condition& c : check_conditions(p)) {
		if (c.verdict == Verdict::fail) return Verdict::fail;
		if (c.verdict != Verdict::pass) result = Verdict::open;
	}
	return result;
}

bool known_failure(const TestPosition& p) { return p.expected.rfind(KNOWN_FAILURE, 0) == 0; }

bool expected_bound(const TestPosition& p, string& label, double& pawns) {
	for (const Condition& c : check_conditions(p)) {
		const vector<string> w = words(c.text);
		if (!w.empty() && w[0] == "draw") {
			label = "0.00";
			pawns = 0.0;
			return true;
		}
		if (w.size() == 3 && w[0] == "value") {
			pawns = std::atof(w[2].c_str());
			label = w[1] + " " + (pawns > 0.0 ? "+" : "") + w[2];
			return true;
		}
	}
	return false;
}

string bug_report(const TestPosition& p) {
	std::ostringstream s;
	s << "OptiChess, " << p.title << "\nBuild: " << __DATE__ << " " << __TIME__ << "\nFEN: " << p.fen << "\n";
	const char* names[] = { "not run", "OK", "WRONG", "not decided" };
	s << "Result: " << names[(int)p.verdict] << (p.verdict == Verdict::fail && known_failure(p) ? " (known failure)" : "") << (p.crashed ? ", the calculation ended before its last iteration" : "") << "\n";
	for (const Condition& c : check_conditions(p)) s << "Expected: " << c.text << " (" << names[(int)c.verdict] << ")\n";
	if (!p.stockfish.empty()) s << "Stockfish: " << p.stockfish[0].san << " " << score_label(p.stockfish[0].score) << "\n";
	if (p.curve.empty()) return s.str();
	s << "GrogrosZero: " << p.curve.back().best << " " << score_label(p.curve.back().score) << " after " << p.done << " iterations ("
		<< std::fixed << std::setprecision(1) << p.seconds << " s)\n";
	if (p.full > 0) s << "Memory full from iteration " << p.full << ": the values depend on the free memory\n";
	s << "\nMove     GrogrosZero       Stockfish         Visits\n";
	for (const MoveScore& m : p.moves) {
		const MoveScore* sf = p.reference(m.san);
		s << pad(m.san, 9) << pad(score_label(m.score), 18) << pad(sf != nullptr ? score_label(sf->score) : "-", 18) << m.visits << "\n";
	}
	for (const CurvePoint& m : p.mates) s << "Mate shown from iteration " << m.x << ": " << m.best << " " << score_label(m.score) << "\n";
	s << "\nIterations: move and value\n";
	for (const CurvePoint& c : p.curve) s << c.x << ": " << c.best << " " << score_label(c.score) << "\n";
	return s.str();
}

// ---------- Puzzles ----------

vector<LichessPuzzle> load_puzzles(const string& path) {
	vector<LichessPuzzle> result;
	std::ifstream in(path);
	for (string line; std::getline(in, line);) {
		if (line.empty() || line[0] == '#') continue;
		const vector<string> f = split(line, '|');
		if (f.size() < 3) continue;
		const size_t r = f[2].rfind("_r");
		result.push_back({ f[0], f[1], r == string::npos ? 0 : std::atoi(f[2].c_str() + r + 2) });
	}
	return result;
}

int PuzzleRun::against_reference() const {
	int difference = 0;
	for (size_t i = 0; i < results.size() && i < reference.size(); i++)
		if (results[i] != '?') difference += (results[i] == '1') - (reference[i] == '1');
	return difference;
}

vector<PuzzleRun::Band> PuzzleRun::bands() const {
	vector<Band> b = { { "up to 1200", 0, 1200, 0, 0 }, { "1200 to 1500", 1200, 1500, 0, 0 }, { "1500 to 1800", 1500, 1800, 0, 0 },
		{ "1800 to 2100", 1800, 2100, 0, 0 }, { "over 2100", 2100, 100000, 0, 0 } };
	for (size_t i = 0; i < results.size(); i++) {
		if (results[i] == '?') continue;
		for (Band& band : b)
			if (puzzles[i].rating >= band.from && puzzles[i].rating < band.to) {
				band.played++;
				band.solved += results[i] == '1';
			}
	}
	return b;
}

string PuzzleRun::report() const {
	std::ostringstream s;
	s << "OptiChess, Lichess puzzles\nBuild: " << __DATE__ << " " << __TIME__ << "\n" << solved << " solved of " << played << " played ("
		<< std::fixed << std::setprecision(1) << (played > 0 ? 100.0 * solved / played : 0.0) << " %), " << PUZZLE_ITERATIONS << " iterations per puzzle, "
		<< std::setprecision(0) << seconds << " s\n";
	if (!reference.empty()) {
		int gained = 0, lost = 0;
		for (size_t i = 0; i < results.size() && i < reference.size(); i++) {
			gained += results[i] == '1' && reference[i] == '0';
			lost += results[i] == '0' && reference[i] == '1';
		}
		s << "Against " << reference_name << ", same puzzles: " << std::showpos << against_reference() << std::noshowpos << " (" << gained << " more, " << lost << " lost)\n";
	}
	for (const Band& b : bands()) s << b.label << ": " << b.solved << " / " << b.played << "\n";
	s << "\nMissed (another move, or the right one with a value that does not show the gain): FEN | expected | played | rating\n";
	for (auto it = missed.rbegin(); it != missed.rend(); ++it) s << puzzles[*it].fen << " | " << puzzles[*it].san << " | " << chosen[*it] << " | " << puzzles[*it].rating << "\n";
	return s.str();
}

// ---------- Games ----------

string san_of(Board& b, const Move& m) {
	const string label = b.move_label(m);
	return label.substr(0, label.find(' '));
}

Move san_to_move(Board& b, const string& san) {
	b.get_moves();
	string s;
	for (const char c : san)
		if (string("+#!?x=-").find(c) == string::npos) s += c == '0' ? 'O' : c;
	if (s.empty()) return Move();
	const int row0 = b._player ? 0 : 7;
	if (s == "OO" || s == "OOO") {
		for (int i = 0; i < b._got_moves; i++) {
			const Move& m = b._moves[i];
			const int piece = b._array[m.start_row][m.start_col];
			if ((piece == w_king || piece == b_king) && m.start_row == row0 && m.start_col == 4 && m.end_col == (s == "OO" ? 6 : 2)) return m;
		}
		return Move();
	}
	const string pieces = "PNBRQK";
	size_t piece = pieces.find(s[0]);
	if (piece == string::npos) piece = 0; // a pawn move starts with its file ("bxa5" is not a bishop)
	else s.erase(0, 1);
	size_t promotion = string::npos;
	if (piece == 0 && !s.empty()) {
		promotion = string("QRBN").find((char)std::toupper((unsigned char)s.back()));
		// "axb" does not exist, but "ab" would: a file letter is only a promotion after a digit
		if (promotion != string::npos && s.size() >= 3 && std::isdigit((unsigned char)s[s.size() - 2])) s.pop_back();
		else promotion = string::npos;
	}
	if (s.size() < 2) return Move();
	const int end_col = s[s.size() - 2] - 'a', end_row = s[s.size() - 1] - '1';
	const string from = s.substr(0, s.size() - 2);
	for (int i = 0; i < b._got_moves; i++) {
		const Move& m = b._moves[i];
		if (m.end_col != end_col || m.end_row != end_row) continue;
		if ((b._array[m.start_row][m.start_col] - 1) % 6 != (int)piece) continue;
		bool ok = true;
		for (const char c : from) ok = ok && (std::isdigit((unsigned char)c) ? m.start_row == c - '1' : m.start_col == c - 'a');
		if (!ok) continue;
		if (piece == 0 && (m.end_row == 0 || m.end_row == 7) && m.get_promo_piece() != (promotion == string::npos ? 0 : (int)promotion)) continue;
		if (b.is_legal(m)) return m;
	}
	return Move();
}

PgnGame parse_pgn(const string& pgn) {
	PgnGame g;
	const auto header = [&](const string& tag) {
		const string open = "[" + tag + " \"";
		const size_t at = pgn.find(open);
		if (at == string::npos) return string();
		const size_t from = at + open.size();
		return pgn.substr(from, pgn.find('"', from) - from);
	};
	g.white = header("White"), g.black = header("Black"), g.result = header("Result"), g.fen = header("FEN");
	Board b;
	if (g.fen.empty()) b.restart();
	else b.from_fen(g.fen);
	if (!b.fen_ok()) {
		g.error = "FEN";
		return g;
	}
	g.fens.push_back(b.to_fen());

	int depth = 0;
	bool ended = false; // a file can hold other games after this one
	string token;
	const auto end_token = [&] {
		string t = token;
		token.clear();
		if (t.empty() || t[0] == '$' || !g.error.empty()) return;
		if (t == "1-0" || t == "0-1" || t == "1/2-1/2" || t == "*") {
			if (g.result.empty() || g.result == "*") g.result = t;
			ended = true;
			return;
		}
		// "12." and "12...", alone or stuck to the move
		if (std::isdigit((unsigned char)t[0]) && t.rfind("0-0", 0) != 0) {
			const size_t at = t.find_first_not_of("0123456789.");
			if (at == string::npos) return;
			t = t.substr(at);
		}
		if (t.find_first_not_of('.') == string::npos) return;
		const Move m = san_to_move(b, t);
		if (m.is_null_move()) {
			g.error = t;
			return;
		}
		g.sans.push_back(san_of(b, m));
		g.moves.push_back(m);
		b.make_move(m, false, true);
		g.fens.push_back(b.to_fen());
	};
	bool line_start = true;
	for (size_t i = 0; i < pgn.size() && !ended; i++) {
		const char c = pgn[i];
		if (c == '{' || c == ';' || (c == '[' && line_start) || (c == '%' && line_start)) {
			end_token();
			i = pgn.find(c == '{' ? '}' : '\n', i);
			if (i == string::npos) break;
			line_start = c != '{';
			continue;
		}
		line_start = c == '\n' || (line_start && (c == '\r' || c == ' '));
		if (c == '(' || c == ')') {
			if (depth == 0) end_token();
			depth = std::max(0, depth + (c == '(' ? 1 : -1));
		}
		else if (depth > 0) continue;
		else if (std::isspace((unsigned char)c)) end_token();
		else token += c;
	}
	end_token();
	return g;
}

vector<GameReview::Drop> GameReview::drops() const {
	vector<Drop> result;
	const auto clamped = [](const Score& s) { return std::clamp(score_pawns(s), -REVIEW_CLAMP, REVIEW_CLAMP); };
	for (int ply = 0; ply + 1 < (int)points.size(); ply++) {
		const Point& before = points[ply], &after = points[ply + 1];
		if (!before.known || !after.known || before.best == game.sans[ply]) continue;
		const double loss = (clamped(before.score) - clamped(after.score)) * (white_to_move(game.fens[ply]) ? 1 : -1);
		if (loss > REVIEW_DROP - 0.001) result.push_back({ ply, game.sans[ply], before.best, before.score, after.score, loss });
	}
	return result;
}

string GameReview::move_number(const int ply) const {
	const vector<string> f = words(game.fens[ply]);
	return (f.size() > 5 ? f[5] : "") + (white_to_move(game.fens[ply]) ? "." : "...");
}

string GameReview::report() const {
	std::ostringstream s;
	s << "OptiChess, replay of " << game.white << " - " << game.black << " " << game.result << "\nValues: " << judge << ", White's view. Moves losing "
		<< std::fixed << std::setprecision(2) << REVIEW_DROP << " or more:\n";
	for (const Drop& d : drops())
		s << pad(move_number(d.ply) + d.move, 12) << "best " << pad(d.best, 8) << pad(score_label(d.before), 20) << "then " << pad(score_label(d.after), 20) << game.fens[d.ply] << "\n";
	return s.str();
}

int MatchRun::won() const { return (int)std::count_if(played.begin(), played.end(), [](const Game& g) { return g.result == (g.new_is_white ? "1-0" : "0-1"); }); }
int MatchRun::drawn() const { return (int)std::count_if(played.begin(), played.end(), [](const Game& g) { return g.result == "1/2-1/2"; }); }
int MatchRun::lost() const { return (int)played.size() - won() - drawn(); }
double MatchRun::score() const { return played.empty() ? 0.0 : (won() + 0.5 * drawn()) / played.size(); }

bool MatchRun::elo(double& difference, double& margin) const {
	const double n = (double)played.size(), s = score();
	if (n < 2 || s <= 0.0 || s >= 1.0) return false;
	const double variance = (won() * (1 - s) * (1 - s) + drawn() * (0.5 - s) * (0.5 - s) + lost() * s * s) / n;
	const auto to_elo = [](const double x) { return -400.0 * std::log10(1.0 / x - 1.0); };
	const double deviation = 1.96 * std::sqrt(variance / n);
	difference = to_elo(s);
	margin = (to_elo(std::min(0.999, s + deviation)) - to_elo(std::max(0.001, s - deviation))) / 2.0;
	return true;
}

string MatchRun::pgn(const Game& g) const {
	const string own = "GrogrosZero (current)";
	std::ostringstream s;
	s << "[White \"" << (g.new_is_white ? own : opponent) << "\"]\n[Black \"" << (g.new_is_white ? opponent : own) << "\"]\n[Result \"" << g.result
		<< "\"]\n[Termination \"" << g.reason << "\"]\n[TimeControl \"" << MATCH_BASE_MS / 1000 << "+" << MATCH_INCREMENT_MS / 1000.0 << "\"]\n";
	s << "\n";
	for (size_t i = 0; i < g.sans.size(); i++) {
		if (i % 2 == 0) s << i / 2 + 1 << ". ";
		s << g.sans[i] << " ";
	}
	s << g.result << "\n";
	return s.str();
}

string MatchRun::report() const {
	std::ostringstream s;
	s << "OptiChess (build " << __DATE__ << " " << __TIME__ << ") against " << opponent << ", " << MATCH_BASE_MS / 1000 << " s + " << MATCH_INCREMENT_MS / 1000.0
		<< " s\n" << played.size() << " games: " << won() << " won, " << drawn() << " drawn, " << lost() << " lost, " << std::fixed << std::setprecision(1) << 100.0 * score() << " %\n";
	double difference, margin;
	if (elo(difference, margin)) s << std::setprecision(0) << std::showpos << difference << std::noshowpos << " Elo, +/- " << margin << "\n";
	if (!error.empty()) s << "Interrupted: " << error << "\n";
	for (const Game& g : played) s << "\n" << pgn(g);
	return s.str();
}

// ---------- Jobs, GUI side ----------

string find_upwards(const string& relative) {
	string prefix;
	std::error_code error;
	for (int level = 0; level < 7; level++, prefix += "../")
		if (fs::exists(prefix + relative, error)) return prefix + relative;
	return "";
}

void TestBench::load() {
	if (_loaded) return;
	_loaded = true;
	positions = parse_positions(read_file(POSITIONS_FILE));
	for (TestPosition& p : parse_positions(read_file(ADDED_FILE))) {
		p.added = true;
		positions.push_back(p);
	}
	std::ifstream iterations(ITERATIONS_FILE);
	for (string line; std::getline(iterations, line);) {
		const vector<string> f = split(line, '|');
		for (TestPosition& p : positions)
			if (f.size() == 2 && p.fen == f[0] && std::atoi(f[1].c_str()) > 0) p.iterations = std::atoi(f[1].c_str());
	}
	refresh_engines();
}

void TestBench::refresh_engines() {
	const string selected_name = engine < (int)engines.size() ? engines[engine] : "";
	const char* folder_env = std::getenv("OPTI_ENGINES");
	const string folder = folder_env != nullptr ? folder_env : find_upwards("engines");
	engines.clear();
	_stockfish.clear();
	_stockfish_version.clear();
	std::error_code error;
	std::ifstream reference(REFERENCE_ENGINE_FILE);
	for (string line; std::getline(reference, line);) {
		const size_t at = line.find('=');
		if (at == string::npos || line[0] == '#') continue;
		const string key = trim(line.substr(0, at)), value = trim(line.substr(at + 1));
		if (key == "version") _stockfish_version = value;
		else if (key == "path" && fs::exists(value, error)) _stockfish = value;
	}
	if (!folder.empty())
		for (auto const& entry : fs::directory_iterator(folder, error)) {
			if (entry.path().extension() != ".exe") continue;
			string name = entry.path().filename().string();
			std::transform(name.begin(), name.end(), name.begin(), [](const unsigned char c) { return (char)std::tolower(c); });
			if (name.rfind("stockfish", 0) == 0) {
				// Another machine than the one of the path: the same version only, another one gives other values
				if (_stockfish.empty() && name.find(_stockfish_version) != string::npos) _stockfish = entry.path().string();
			}
			else engines.push_back(entry.path().string());
		}
	std::sort(engines.begin(), engines.end());
	const auto it = std::find(engines.begin(), engines.end(), selected_name);
	engine = it == engines.end() ? 0 : (int)(it - engines.begin());
}

bool TestBench::launch(const Job job, const vector<string>& args) {
	vector<string> command = { program, "--job" };
	command.insert(command.end(), args.begin(), args.end());
	if (!_process.start(command)) return false;
	_job = job;
	_started = std::chrono::steady_clock::now();
	return true;
}

void TestBench::next_in_queue() {
	while (_job == Job::none && !_queue.empty()) {
		const int index = _queue.front();
		_queue.pop_front();
		TestPosition& p = positions[index];
		p.clear_result();
		_position = index;
		// The Stockfish values of the list are deeper than what a check could wait for
		const bool ask_stockfish = p.added && !_stockfish.empty();
		if (ask_stockfish) p.stockfish.clear();
		launch(Job::position, { "position", std::to_string(p.iterations), ask_stockfish ? _stockfish : "-", p.fen });
	}
}

void TestBench::check(const int index) {
	if (_job != Job::none || index < 0 || index >= (int)positions.size()) return;
	_queue = { index };
	next_in_queue();
}

void TestBench::check_all() {
	if (_job != Job::none) return;
	for (int i = 0; i < (int)positions.size(); i++) {
		positions[i].clear_result(); // no result of an earlier run beside the new ones
		_queue.push_back(i);
	}
	next_in_queue();
}

bool TestBench::start_puzzles() {
	const string file = find_upwards(PUZZLES_FILE);
	if (_job != Job::none || file.empty()) return false;
	puzzles = PuzzleRun();
	puzzles.puzzles = load_puzzles(file);
	puzzles.results.assign(puzzles.puzzles.size(), '?');
	puzzles.chosen.assign(puzzles.puzzles.size(), "");
	std::ifstream reference(find_upwards(REFERENCE_FILE));
	std::getline(reference, puzzles.reference_name);
	std::getline(reference, puzzles.reference);
	puzzles.reference_name = trim(puzzles.reference_name);
	puzzles.reference = trim(puzzles.reference);
	if (puzzles.reference.size() != puzzles.puzzles.size()) puzzles.reference.clear(); // another list of puzzles
	puzzles.started = std::chrono::steady_clock::now();
	return launch(Job::puzzles, { "puzzles", file, std::to_string(PUZZLE_ITERATIONS) });
}

bool TestBench::start_review(const string& pgn) {
	if (_job != Job::none) return false;
	GameReview r;
	r.game = parse_pgn(pgn);
	if (r.game.moves.empty()) return false;
	r.points.resize(r.game.fens.size());
	std::error_code error;
	fs::create_directories("data", error);
	std::ofstream(REVIEW_FILE, std::ios::binary) << pgn;
	refresh_engines();
	review = r;
	return launch(Job::review, { "review", REVIEW_FILE, std::to_string(REVIEW_ITERATIONS), _stockfish.empty() ? "-" : _stockfish });
}

bool TestBench::start_match() {
	if (_job != Job::none || engine >= (int)engines.size()) return false;
	match = MatchRun();
	match.opponent = fs::path(engines[engine]).stem().string();
	match.games = games;
	return launch(Job::match, { "match", engines[engine], std::to_string(games), std::to_string(MATCH_BASE_MS), std::to_string(MATCH_INCREMENT_MS) });
}

void TestBench::stop() {
	_queue.clear();
	_process.kill();
	finish();
}

void TestBench::finish() {
	const Job ended = _job;
	_job = Job::none;
	if (ended == Job::position) {
		TestPosition& p = positions[_position];
		p.seconds = seconds_since(_started);
		p.verdict = p.crashed ? Verdict::fail : p.done >= p.iterations ? check_position(p) : Verdict::none; // stopped by the user: no verdict
		if (p.added && !p.stockfish.empty()) save_added();
	}
	else if (ended == Job::puzzles) puzzles.seconds = seconds_since(_started);
	else if (ended == Job::match && match.played.empty() && match.error.empty()) match = MatchRun();
}

void TestBench::poll() {
	if (_job == Job::none) return;
	const bool alive = _process.running(); // before reading: the last lines are not lost
	for (const string& line : _process.read_lines()) on_line(line);
	if (_job == Job::puzzles) puzzles.seconds = seconds_since(_started);
	if (alive) return;
	if (_job == Job::position) positions[_position].crashed = positions[_position].done < positions[_position].iterations;
	if (_job == Job::match && match.error.empty() && (int)match.played.size() < match.games) match.error = "the calculation ended before the last game";
	_process.kill();
	finish();
	next_in_queue();
}

void TestBench::on_line(const string& line) {
	const vector<string> w = words(line);
	if (w.empty() || w[0][0] != '@') return; // the engine prints other things
	const auto number = [&](const size_t i) { return i < w.size() ? std::atoi(w[i].c_str()) : 0; };
	const auto word = [&](const size_t i) { return i < w.size() ? w[i] : string(); };

	if (_job == Job::position) {
		TestPosition& p = positions[_position];
		if (w[0] == "@step") {
			p.curve.push_back({ number(1), parse_score(word(2)), word(3) });
			p.done = number(1);
			p.seconds = seconds_since(_started);
		}
		else if (w[0] == "@mate") p.mates.push_back({ number(1), parse_score(word(2)), word(3) });
		else if (w[0] == "@full") p.full = number(1);
		else if (w[0] == "@move") p.moves.push_back({ word(1), parse_score(word(2)), number(3) });
		else if (w[0] == "@sf") p.stockfish.push_back({ word(1), parse_score(word(2)) });
	}
	else if (_job == Job::puzzles && w[0] == "@puzzle") {
		const int i = number(1);
		if (i < 0 || i >= (int)puzzles.results.size() || puzzles.results[i] != '?') return;
		const bool ok = word(2) == "1";
		puzzles.results[i] = ok ? '1' : '0';
		puzzles.chosen[i] = word(3);
		puzzles.played++;
		puzzles.solved += ok;
		if (!ok) puzzles.missed.insert(puzzles.missed.begin(), i);
	}
	else if (_job == Job::review) {
		if (w[0] == "@judge") review.judge = trim(line.substr(6));
		else if (w[0] == "@pos") {
			const int i = number(1);
			if (i < 0 || i >= (int)review.points.size()) return;
			review.known += !review.points[i].known;
			review.points[i] = { true, parse_score(word(2)), word(3) };
		}
	}
	else if (_job == Job::match) {
		if (w[0] == "@ply") match.current_game = number(1), match.current_ply = number(2);
		else if (w[0] == "@error") match.error = trim(line.substr(6));
		else if (w[0] == "@game") {
			// @game <new version is White> <result> <reason> | <moves>
			const size_t bar = line.find('|');
			if (bar != string::npos) match.played.push_back({ word(1) == "1", word(2), word(3), words(line.substr(bar + 1)) });
		}
	}
}

void TestBench::set_iterations(const int index, const int iterations) {
	positions[index].iterations = iterations;
	save_iterations();
}

bool TestBench::add_position(const string& fen) {
	for (int i = 0; i < (int)positions.size(); i++)
		if (positions[i].fen == fen) {
			selected = i;
			return false;
		}
	TestPosition p;
	p.section = ADDED_SECTION;
	// A number not used yet, even after one was removed
	int number = 1;
	const auto name = [&] { return "Position " + std::to_string(number); };
	while (std::any_of(positions.begin(), positions.end(), [&](const TestPosition& q) { return q.added && q.name == name(); })) number++;
	p.name = p.title = name();
	p.fen = fen;
	p.expected = "stockfish";
	p.added = true;
	positions.push_back(p);
	selected = (int)positions.size() - 1;
	save_added();
	return true;
}

void TestBench::remove_added(const int index) {
	if (_job == Job::position || index < 0 || index >= (int)positions.size() || !positions[index].added) return;
	positions.erase(positions.begin() + index);
	selected = std::max(0, std::min(selected, (int)positions.size() - 1));
	save_added();
}

void TestBench::save_added() const {
	std::error_code error;
	fs::create_directories("data", error);
	std::ofstream out(ADDED_FILE);
	out << "# Positions added in the Tests tab, same format as resources/tests/positions.txt\n";
	for (const TestPosition& p : positions)
		if (p.added) out << position_line(p) << "\n";
}

void TestBench::save_iterations() const {
	std::error_code error;
	fs::create_directories("data", error);
	std::ofstream out(ITERATIONS_FILE);
	for (const TestPosition& p : positions)
		if (p.iterations != TestPosition().iterations) out << p.fen << "|" << p.iterations << "\n";
}
