// Legal move generation: pins and check masks first, then direct legal moves per piece.
// Split from board.cpp (same code); the add_* helpers are only used by get_moves() here.
//
// Overview (Board member functions, declared in board.h):
//  - get_moves(): entry point. Fills _moves[] for the side to move and sets _got_moves and
//    _player_in_check. Moves are legal by construction (no make-and-test).
//  - get_pins(): pinned pieces with their pin direction. get_square_attacker(): attackers of the
//    king square. get_interpose_mask(): squares that block a single check.
//    get_attacked_squares(): enemy attacks around the king (king moves, castling).
//  - add_pawn_moves / add_knight_moves / add_ray_moves take the squares allowed by the pin and by
//    the check. en_passant_exposes_king() covers the en passant pin case.
//  - The moves come out in a fixed order: sort_moves is not stable, so the search depends on it.
//  - Attack tables (AttackTables in attacks.h) are constexpr; sliders use
//    classical rays, not magic bitboards. Square index = row * 8 + col, row 0 = rank 1.
//  - add_move() drops moves beyond max_moves = 100 (board.h).
// See also: board.h, board.cpp (make_move), board_fen.cpp, docs/ARCHITECTURE.md (Move generation).

#include "board.h"
#include "attacks.h"

#include <algorithm>
#include <bit>
#include <cstdlib>

namespace {

	using attacks::ATTACKS;
	using attacks::ray_attacks;
	using attacks::diag_attacks;
	using attacks::rect_attacks;

	// Enemy pieces attacking square sq, the side to move being player (true = white)
	inline uint64_t enemy_attackers(const uint64_t* bitboards, const uint64_t occ, const bool player, const int sq) noexcept {
		const uint64_t* enemy = bitboards + (player ? 6 : 0);	// enemy[1..6] = pawn..king
		return (ATTACKS.knight[sq] & enemy[2])
			| (ATTACKS.pawn[player ? 0 : 1][sq] & enemy[1])
			| (ATTACKS.king[sq] & enemy[6])
			| (diag_attacks(sq, occ) & (enemy[3] | enemy[5]))
			| (rect_attacks(sq, occ) & (enemy[4] | enemy[5]));
	}

	constexpr uint64_t FILE_A = 0x0101010101010101ULL;
	constexpr uint64_t FILE_H = 0x8080808080808080ULL;
}

// Adds a move to a move list
inline bool Board::add_move(const Move move, uint8_t &iterator, const uint8_t /*piece*/) noexcept
{
	// Overflow guard: silently drop instead of overflowing _moves[] into
	// adjacent Board members (no cout: this is a generation-hot path; the cap
	// is a deliberate memory optimization and almost never binds).
	if (iterator >= max_moves) {
		return false;
	}

	_moves[iterator] = move;

	// Increment the move count
	iterator++;

	return true;
}

// Adds every king move onto a square the enemy does not attack, then castling. Emission order:
// all_directions, kingside, queenside (the sort is unstable: the order out of get_moves matters)
inline void Board::add_king_moves(const bool player, const int king_sq, const uint64_t attacked, uint8_t& iterator, const bool kingside, const bool queenside) noexcept {
	constexpr int steps[8] = { -9, -7, 7, 9, -8, -1, 1, 8 };	// all_directions as square offsets
	const uint8_t row = static_cast<uint8_t>(king_sq >> 3);
	const uint8_t col = king_sq & 7;
	const uint8_t piece = static_cast<uint8_t>(player ? w_king : b_king);

	if (const uint64_t targets = ATTACKS.king[king_sq] & ~_occupancies[!player] & ~attacked) {
		for (const int step : steps) {
			const int to = (king_sq + step) & 63;
			if ((targets >> to) & 1)
				add_move(Move(row, col, static_cast<uint8_t>(to >> 3), to & 7), iterator, piece);
		}
	}

	// The king neither starts, crosses nor lands on an attacked square; the squares up to the rook are free
	if (kingside && !(attacked & (7ULL << king_sq)) && !(_occupancies[2] & (6ULL << king_sq)))
		add_move(Move(row, col, row, col + 2), iterator, piece);
	if (queenside && !(attacked & (7ULL << (king_sq - 2))) && !(_occupancies[2] & (7ULL << (king_sq - 3))))
		add_move(Move(row, col, row, col - 2), iterator, piece);
}

// Adds the moves of a pawn: pushes, capture to the left, capture to the right.
// pin_mask: squares the pin allows; check_mask: squares answering a check (all of them otherwise)
inline void Board::add_pawn_moves(const bool player, const int sq, uint8_t& iterator, const uint64_t pin_mask, const uint64_t check_mask) noexcept {
	const uint8_t piece = static_cast<uint8_t>(player ? w_pawn : b_pawn);
	const uint8_t row = static_cast<uint8_t>(sq >> 3);
	const uint8_t col = sq & 7;
	const int up = player ? 8 : -8;
	const int ahead = sq + up;
	if (ahead < 0 || ahead > 63)
		return;
	const uint8_t new_row = static_cast<uint8_t>(ahead >> 3);
	const bool promotion = new_row == (player ? 7 : 0);
	const uint64_t allowed = pin_mask & check_mask;

	auto add = [&](const int to) {
		Move m(row, col, static_cast<uint8_t>(to >> 3), to & 7);
		if (promotion) {
			// All 4 under/over promotions
			for (uint8_t pp = PROMO_QUEEN; pp <= PROMO_KNIGHT; pp++) {
				m.set_promo_piece(pp);
				add_move(m, iterator, piece);
			}
		}
		else
			add_move(m, iterator, piece);
	};

	if (!(_occupancies[2] & SQUARE_MASKS[ahead])) {
		if (allowed & SQUARE_MASKS[ahead])
			add(ahead);
		if (row == (player ? 1 : 6) && (~_occupancies[2] & allowed & SQUARE_MASKS[ahead + up]))
			add(ahead + up);
	}

	const uint64_t enemies = _occupancies[player];
	auto capture = [&](const int new_col) {
		const uint64_t to_bb = SQUARE_MASKS[new_row * 8 + new_col];
		if (enemies & to_bb) {
			if (allowed & to_bb)
				add(new_row * 8 + new_col);
		}
		else if (row == 3 + player && _en_passant_col == new_col && (pin_mask & to_bb) && !en_passant_exposes_king(player, row, col, new_col)) {
			// While in check, the move must interpose or capture the pawn that just advanced two
			// squares and gives the check.
			// Test: 8/8/n1p1kp2/PpP1p2p/2K1p1pP/4P3/2P2PP1/6B1 w - b6 0 39
			const Pos king_pos = player ? _white_king_pos : _black_king_pos;
			if ((check_mask & to_bb) || (king_pos.row == row - (player ? 1 : -1) && abs(king_pos.col - new_col) == 1))
				add(new_row * 8 + new_col);
		}
	};
	if (col > 0)
		capture(col - 1);
	if (col < 7)
		capture(col + 1);
}

// En passant removes two pawns from the same rank at once, which the pin detection cannot see.
// Walk the rank from the king towards the pawns, skipping both pawn squares: the first other
// piece met decides (enemy rook/queen = discovered check). Covers both king sides, both
// capture directions, and blockers between the king and the pawns.
// Tests: 4k3/8/8/K2pP2r/8/8/8/8 w - d6 0 1 (illegal), 4k3/8/8/r2pP1BK/8/8/8/8 w - d6 0 1 (legal)
bool Board::en_passant_exposes_king(const bool player, const uint8_t row, const uint8_t col, const int new_col) const noexcept {
	const Pos king_pos = player ? _white_king_pos : _black_king_pos;
	if (king_pos.row != row)
		return false;

	const int step = king_pos.col < col ? 1 : -1;
	for (int c = king_pos.col + step; c >= 0 && c < 8; c += step) {
		if (c == col || c == new_col)
			continue;
		const uint8_t p = _array[row][c];
		if (p != none)
			return !is_ally(p, player) && is_rectilinear(p);
	}

	return false;
}

// Adds the moves of a knight onto the allowed squares, in the order of knight_directions
inline void Board::add_knight_moves(const int sq, uint8_t& iterator, const uint64_t allowed) noexcept {
	constexpr int steps[8] = { 10, 6, -6, -10, 17, 15, -15, -17 };	// knight_directions as square offsets
	const uint64_t targets = ATTACKS.knight[sq] & allowed;
	if (!targets)
		return;
	for (const int step : steps) {
		const int to = (sq + step) & 63;
		if ((targets >> to) & 1)
			add_move(Move(static_cast<uint8_t>(sq >> 3), sq & 7, static_cast<uint8_t>(to >> 3), to & 7), iterator, w_knight);
	}
}

// Adds the moves of a slider along one ray (ATTACKS.ray index) onto the allowed squares, nearest first
template <int D>
inline void Board::add_ray_moves(const int sq, uint8_t& iterator, const uint64_t allowed) noexcept {
	uint64_t targets = ray_attacks(D, sq, _occupancies[2]) & allowed;
	while (targets) {
		int to;
		if constexpr ((D & 2) != 0)
			to = pop_lsb(targets);
		else {
			unsigned long highest;
			_BitScanReverse64(&highest, targets);
			to = static_cast<int>(highest);
			targets ^= 1ULL << to;
		}
		add_move(Move(static_cast<uint8_t>(sq >> 3), sq & 7, static_cast<uint8_t>(to >> 3), to & 7), iterator, w_queen);
	}
}

// Returns the list of legal moves
bool Board::get_moves() noexcept {

	// Logique
	// 1: evaluate the pins -> return the direction list for each pin (make it a struct?)
	// 2: build an array of the squares controlled around the king (and on the king)
	// 3: are we in check? (-> king square controls > 0)
	//	3a: not in check
	//		moves = every piece move, restricted to the pin direction for pinned pieces
	//	3b: in check
	//		moves = king moves at distance 1 onto empty AND uncontrolled squares
	//		2: single check (not double or more)
	//			moves += capture the attacking piece (how do we find it?)
	//			moves += interpose the check (unless it comes from a knight) -> quick to spot from the pins?

	// Still to optimise:
	// - move generation for every piece, worth revisiting
	// - use the Piece struct for faster access to piece types and colours
	// - fold get_square_attacker into get_attacked_squares?
	// - reuse data from the previous position? (pins, controls, attackers)
	// - precomputed control tables, stored per position for reuse

	// BITBOARDS:
	// - is _king_pos still needed now that it is stored elsewhere?
	// - Magic bitboards

	// MICRO-OPTIMIZATIONS:
	// - Const -> slower?
	// - most predictable branches first
	// - minimise the cycle count
	// - separate white/black functions

	// Cas tests:
	// r1bq1b1r/pp4pp/2p1k3/3np3/1nBP4/2N2Q2/PPP2PPP/R1B2RK1 b - - 0 10
	// 2Qr3k/pp2R1pr/2p2N2/4p3/4N3/1P2B3/P4PPP/6K1 b - - 2 31: queen on c8 pinned against the rook on d8
	// rnbqkbnr/pp1ppppp/8/8/2p5/3P4/PPPKPPPP/RNBQ1BNR w kq - 0 3: misses that capturing on c4 is possible

	// Side to move
	const bool player = _player;

	// King position
	Pos king_pos = player ? _white_king_pos : _black_king_pos;

	const int king_sq = king_pos.row * 8 + king_pos.col;

	// Pinned pieces of the side to move
	uint8_t pin_dirs[64];
	const uint64_t pinned = get_pins(player, king_sq, pin_dirs);

	// Look at the king's attackers, if any
	int n_attackers = 0;
	PieceSquare attacker = get_square_attacker(king_pos, &n_attackers);

	// We are in check iff there is at least one attacker
	bool in_check = n_attackers > 0;

	// While in check, castling is not considered
	bool check_kingside = !in_check && (player ? _castling_rights.k_w : _castling_rights.k_b);
	bool check_queenside = !in_check && (player ? _castling_rights.q_w : _castling_rights.q_b);

	// Squares attacked by the enemy around the king (and on the squares it crosses when castling)
	const uint64_t zone = ATTACKS.zone1[king_sq] | (check_kingside ? 4ULL << king_sq : 0) | (check_queenside ? 1ULL << (king_sq - 2) : 0);
	const uint64_t attacked = get_attacked_squares(player, zone);

	// Iterator
	uint8_t iterator = 0;

	// Add the king moves onto uncontrolled squares
	add_king_moves(player, king_sq, attacked, iterator, check_kingside, check_queenside);

	// Outside of a double check, the other pieces can be considered
	if (n_attackers < 2) {

		// With one attacker, a move must land between the king and the attacker, or capture it
		const uint64_t check_mask = in_check ? get_interpose_mask(king_pos, attacker) : ~0ULL;
		const uint64_t not_own = ~_occupancies[!player];

		// Iterate over the friendly pieces
		for (uint64_t bb = _occupancies[!player]; bb; ) {
			const int sq = pop_lsb(bb);

			// A pinned piece stays on the line between the king and the pinning piece
			const uint64_t pin_mask = (pinned >> sq) & 1 ? ATTACKS.ray[pin_dirs[sq]][king_sq] : ~0ULL;
			const uint64_t allowed = not_own & pin_mask & check_mask;

			const uint8_t type = piece_type(_array[sq >> 3][sq & 7]);
			if (type == 1)
				add_pawn_moves(player, sq, iterator, pin_mask, check_mask);
			else if (type == 2)
				add_knight_moves(sq, iterator, allowed);

			// Rays in the order of rect_directions, then diag_directions
			if (type == 4 || type == 5) {
				add_ray_moves<7>(sq, iterator, allowed);
				add_ray_moves<4>(sq, iterator, allowed);
				add_ray_moves<6>(sq, iterator, allowed);
				add_ray_moves<5>(sq, iterator, allowed);
			}
			if (type == 3 || type == 5) {
				add_ray_moves<3>(sq, iterator, allowed);
				add_ray_moves<2>(sq, iterator, allowed);
				add_ray_moves<1>(sq, iterator, allowed);
				add_ray_moves<0>(sq, iterator, allowed);
			}
		}
	}

	_got_moves = iterator;
	_player_in_check = in_check;

	return true;
}

// Squares attacked by the enemy of player, exact inside zone only: an enemy piece that cannot reach
// the zone on an empty board is skipped. Sliders see through the king of player (it cannot hide
// behind itself).
uint64_t Board::get_attacked_squares(const bool player, const uint64_t zone) const noexcept {
	const uint64_t* enemy = _bitboards + (player ? 6 : 0);	// enemy[1..6] = pawn..king
	const uint64_t occ = _occupancies[2] & ~_bitboards[player ? w_king : b_king];

	// Pawns, all at once: black pawns capture downwards, white pawns upwards
	uint64_t attacked = player
		? ((enemy[1] >> 7) & ~FILE_A) | ((enemy[1] >> 9) & ~FILE_H)
		: ((enemy[1] << 7) & ~FILE_H) | ((enemy[1] << 9) & ~FILE_A);

	for (uint64_t bb = enemy[2]; bb;)
		attacked |= ATTACKS.knight[pop_lsb(bb)];

	for (uint64_t bb = enemy[3] | enemy[5]; bb;) {
		const int sq = pop_lsb(bb);
		if (ATTACKS.diag_lines[sq] & zone)
			attacked |= diag_attacks(sq, occ);
	}

	for (uint64_t bb = enemy[4] | enemy[5]; bb;) {
		const int sq = pop_lsb(bb);
		if (ATTACKS.rect_lines[sq] & zone)
			attacked |= rect_attacks(sq, occ);
	}

	if (enemy[6])
		attacked |= ATTACKS.king[std::countr_zero(enemy[6])];

	return attacked;
}

// Returns one of the pieces attacking the square, when there are several
PieceSquare Board::get_square_attacker(Pos square, int* n_attackers) const noexcept {
	const uint8_t square_row = square.row;
	const uint8_t square_col = square.col;

	PieceSquare attacker = PieceSquare(none, { -1, -1 });

	// Bitboard pre-check: with no attacker at all (by far the common case) answer at once;
	// otherwise the walk below finds the attacker(s) in its usual order
	if (!enemy_attackers(_bitboards, _occupancies[2], _player, square_row * 8 + square_col))
		return attacker;

	// Pawn direction by side, for captures
	const int pawn_dir = _player ? 1 : -1;
	const uint8_t knight = 2 + _player * 6;

	// Knight check
	for (int k = 0; k < 8; k++) {
		const uint8_t row_knight = square_row + knight_directions[k][0];
		const uint8_t col_knight = square_col + knight_directions[k][1];

		// Make sure we are still on the board
		if (!on_board_unsigned_short(row_knight, col_knight))
			continue;

		if (_array[row_knight][col_knight] == knight) {
			(*n_attackers)++;
			if (*n_attackers == 2) return attacker;
			attacker = PieceSquare(knight, { row_knight, col_knight });
		}
	}

	// Straight and diagonal slider check
	for (int d = 0; d < 8; d++) {
		const int8_t drow = all_directions[d][0];
		const int8_t dcol = all_directions[d][1];

		uint8_t row = square_row + drow;
		uint8_t col = square_col + dcol;

		while (row >= 0 && row < 8 && col >= 0 && col < 8) {
			const uint8_t piece = _array[row][col];

			if (piece != none) {
				if (!is_ally(piece, _player)) {
					bool valid_attack = false;

					// King at distance 1
					if (is_king(piece) && abs(row - square_row) <= 1 && abs(col - square_col) <= 1)
						valid_attack = true;

					// Enemy pawn capturing onto the square
					if ((piece == w_pawn && !_player && row - square_row == pawn_dir && abs(col - square_col) == 1)
						|| (piece == b_pawn && _player && row - square_row == pawn_dir && abs(col - square_col) == 1))
						valid_attack = true;

					// Slider matching the direction
					if ((abs(drow) + abs(dcol) == 1) && is_rectilinear(piece)) valid_attack = true;
					if ((abs(drow) == 1 && abs(dcol) == 1) && is_diagonal(piece)) valid_attack = true;

					if (valid_attack) {
						(*n_attackers)++;
						if (*n_attackers == 2) return attacker;
						attacker = PieceSquare(piece, { row, col });
					}
				}

				break; // Stop as soon as a piece is met
			}

			row += drow;
			col += dcol;
		}
	}

	return attacker;
}

// Returns a bitboard of the interposition squares between king and attacker, attacker included
uint64_t Board::get_interpose_mask(Pos king_pos, const PieceSquare &attacker) const noexcept {
	uint64_t mask = 0ULL;
	const uint8_t attacker_piece = attacker.piece;
	const uint8_t row = attacker.square.row;
	const uint8_t col = attacker.square.col;

	// For a knight attacker, only its own square counts
	if (is_knight(attacker_piece)) {
		mask |= 1ULL << (row * 8 + col);
		return mask;
	}

	// Determine the slider direction
	int d_row = (row == king_pos.row) ? 0 : (row > king_pos.row ? 1 : -1);
	int d_col = (col == king_pos.col) ? 0 : (col > king_pos.col ? 1 : -1);

	int r = king_pos.row + d_row;
	int c = king_pos.col + d_col;

	// Add every square up to the attacker
	while (r != row || c != col) {
		mask |= 1ULL << (r * 8 + c);
		r += d_row;
		c += d_col;
	}

	// Add the attacker square
	mask |= 1ULL << (row * 8 + col);

	return mask;
}

// Pinned pieces of player: a friendly piece alone between the king and an enemy slider of the line
// type. dirs[sq] = direction (ATTACKS.ray index) from the king, set for the pinned squares only.
uint64_t Board::get_pins(const bool player, const int king_sq, uint8_t* dirs) const noexcept {
	const uint64_t* enemy = _bitboards + (player ? 6 : 0);
	const uint64_t diag_pinners = enemy[3] | enemy[5];
	const uint64_t rect_pinners = enemy[4] | enemy[5];
	const uint64_t own = _occupancies[!player];
	const uint64_t occ = _occupancies[2];

	uint64_t pinned = 0;
	for (int d = 0; d < 8; d++) {
		const uint64_t pinners = ATTACKS.ray[d][king_sq] & (d < 4 ? diag_pinners : rect_pinners);

		// No matching enemy slider anywhere on this ray: no pin possible
		if (!pinners)
			continue;

		// First piece on the ray, then the second one seen through it
		const uint64_t first = ray_attacks(d, king_sq, occ) & own;
		if (first && (ray_attacks(d, king_sq, occ & ~first) & pinners)) {
			pinned |= first;
			dirs[_tzcnt_u64(first)] = static_cast<uint8_t>(d);
		}
	}
	return pinned;
}

// Tells whether the side to move is in check
bool Board::in_check(bool update_king_pos) noexcept
{
	if (update_king_pos)
		update_kings_pos();

	// Attack-table test from the king square: same answer as walking the lines around the king
	const int king_sq = _player ? _white_king_pos.row * 8 + _white_king_pos.col : _black_king_pos.row * 8 + _black_king_pos.col;

	return enemy_attackers(_bitboards, _occupancies[2], _player, king_sq) != 0;
}

// Every square a piece standing on sq could attack on some board: queen lines plus knight jumps
uint64_t square_reach_mask(const int sq) noexcept
{
	return ATTACKS.lines[sq] | ATTACKS.knight[sq];
}

// Conservative filter: false only when the move certainly cannot check the king on king_sq.
// Castling, en passant and promotions answer true (left to the caller's trial move); any other
// move is tested exactly: the mover's pieces after the move, seen from the king square with the
// occupancy after the move (direct and discovered checks alike), as in_check would see them
bool Board::move_may_give_check(const Move& move, const int king_sq) const noexcept
{
	const uint8_t piece = _array[move.start_row][move.start_col];

	if (is_king(piece) && abs(move.end_col - move.start_col) == 2)
		return true;
	if (is_pawn(piece) && (move.end_row == 0 || move.end_row == 7 || (move.end_col != move.start_col && _array[move.end_row][move.end_col] == none)))
		return true;

	const uint64_t from_bb = SQUARE_MASKS[move.start_row * 8 + move.start_col];
	const uint64_t to_bb = SQUARE_MASKS[move.end_row * 8 + move.end_col];
	const uint64_t occ = (_occupancies[2] & ~from_bb) | to_bb;

	// Mover's pieces of each type (1..6 = pawn..king) after the move
	const bool white = piece <= w_king;
	const uint64_t* own = _bitboards + (white ? 0 : 6);
	const int moved_type = white ? piece : piece - 6;
	auto after = [&](const int type) {
		return (own[type] & ~from_bb) | (type == moved_type ? to_bb : 0);
	};

	return ((ATTACKS.knight[king_sq] & after(2))
		| (ATTACKS.pawn[white ? 1 : 0][king_sq] & after(1))
		| (diag_attacks(king_sq, occ) & (after(3) | after(5)))
		| (rect_attacks(king_sq, occ) & (after(4) | after(5)))) != 0;
}

CheckTargets Board::check_targets(const bool white_mover, const int king_sq) const noexcept
{
	const uint64_t* own = _bitboards + (white_mover ? 0 : 6);	// own[1..6] = pawn..king
	const uint64_t occ = _occupancies[2];
	const uint64_t diag = diag_attacks(king_sq, occ);
	const uint64_t rect = rect_attacks(king_sq, occ);

	CheckTargets t;
	t.king_sq = king_sq;
	t.direct[1] = ATTACKS.pawn[white_mover ? 1 : 0][king_sq];
	t.direct[2] = ATTACKS.knight[king_sq];
	t.direct[3] = diag;
	t.direct[4] = rect;
	t.direct[5] = diag | rect;
	for (int type = 1; type <= 5; type++)
		t.already_attacked |= (t.direct[type] & own[type]) != 0;

	// Only the first piece met on a line from the king can uncover something, and only when a
	// slider of that line type stands behind it
	const uint64_t mover = _occupancies[white_mover ? 0 : 1];
	if (const uint64_t first = diag & mover; first && (diag_attacks(king_sq, occ & ~first) & (own[3] | own[5])))
		t.discoverers |= first;
	if (const uint64_t first = rect & mover; first && (rect_attacks(king_sq, occ & ~first) & (own[4] | own[5])))
		t.discoverers |= first;
	return t;
}

CheckTargets Board::own_check_targets() const noexcept
{
	const uint64_t enemy_king = _bitboards[_player ? b_king : w_king];
	return enemy_king ? check_targets(_player, static_cast<int>(_tzcnt_u64(enemy_king))) : CheckTargets();
}

bool Board::move_may_give_check(const Move& move, const CheckTargets& targets) const noexcept
{
	const int from = move.start_row * 8 + move.start_col;
	if (targets.already_attacked || (targets.discoverers & SQUARE_MASKS[from]))
		return move_may_give_check(move, targets.king_sq);

	// Castling, en passant and promotions answer true, as in the full test
	const uint8_t type = piece_type(_array[move.start_row][move.start_col]);
	if (type == 6)
		return abs(move.end_col - move.start_col) == 2;
	if (type == 1 && (move.end_row == 0 || move.end_row == 7 || (move.end_col != move.start_col && _array[move.end_row][move.end_col] == none)))
		return true;

	return (targets.direct[type] & SQUARE_MASKS[move.end_row * 8 + move.end_col]) != 0;
}
