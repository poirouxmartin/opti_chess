#pragma once
// Exact game values for the DAG search (header-only, no engine dependency).
//  - GraphGame: finite two-player graph in CSR form (add_node, then add_child for that node);
//    per node: maximizer flag, terminal flag, optional stand-pat floor, integer payoff.
//  - solve_graph_game(): two passes (Max forces payoff > 0, then Min forces payoff < 0), using
//    GraphGameScratch buffers that are reused between calls. Infinite play is a draw (0), and
//    nodes that join neither pass keep 0, so repetition cycles carry no self-supporting values.
//  - Caller: refresh_graph_values in exploration_diag.cpp, in DAG mode (g_tt_node_dag).
//    maximizer[i] = 1 means the side to move at node i maximises (see the field comments below).
// See also: exploration_diag.cpp, opti_chess/ALGORITHMS.md s.8.6, docs/ARCHITECTURE.md.
#include <vector>
#include <cstdint>
#include <algorithm>
#include <utility>
// Finite two-player game graph with heuristic payoffs, infinite play = draw (0).
// Node i: maximizer[i] (1 = side to move maximises), terminal[i] (value = payoff[i], edges ignored),
// has_floor[i] (non-terminal: payoff[i] is one more option, the stand pat), children in CSR first/child.
// Nodes are added in order; the children of a node are appended right after its add_node call.
// Children may name nodes added later (forward references): indices are only checked in solve.
struct GraphGame {
	std::vector<uint8_t> maximizer, terminal, has_floor;
	std::vector<int> payoff;
	std::vector<int> first{ 0 }; // size n+1: children of node i are child[first[i]..first[i+1])
	std::vector<int> child;
	// Payoffs beyond mate_from (absolute value) are distances: each move of the winning side takes mate_step off
	int mate_from = 2147483647, mate_step = 0;
	int size() const { return (int)maximizer.size(); }
	void clear() { maximizer.clear(); terminal.clear(); has_floor.clear(); payoff.clear(); first.assign(1, 0); child.clear(); }
	// Opens the child range of the new node; returns its index
	int add_node(bool maximizer_node, bool is_terminal, bool floor, int value) {
		maximizer.push_back(maximizer_node);
		terminal.push_back(is_terminal);
		has_floor.push_back(floor);
		payoff.push_back(value);
		first.push_back((int)child.size());
		return size() - 1;
	}
	// Appends a child to the last added node (first.back() is that node's range end)
	void add_child(int c) {
		child.push_back(c);
		first.back() = (int)child.size();
	}
};

// Reusable buffers: capacity is kept between calls
struct GraphGameScratch {
	std::vector<int> pfirst, parent, pos; // reverse edges (CSR): parents of c are parent[pfirst[c]..pfirst[c+1])
	std::vector<int> deg, need, stack;    // valid out-degree, remaining options to hit, DFS stack
	std::vector<uint8_t> joined;
	std::vector<std::pair<int, int>> sources; // (payoff, node)
	std::vector<std::pair<int, int>> delayed; // (value, node) joined one move later, best first
};

// Game value with draw on infinite play. Positive pass: Max forces payoff >= p > 0 (sources
// by payoff descending); negative pass: Min forces payoff <= p < 0 (ascending). Unjoined
// non-terminal nodes keep 0. It equals the first-repetition-draw minimax value at the root,
// and unlike max/min backups on a cyclic graph it has no self-supporting (ghost) values.
// A mate loses mate_step at each move of the winning side: nodes join by increasing distance, the
// fastest mate first (Dijkstra), so following the best values always gets closer to the mate.
inline void solve_graph_game(const GraphGame& g, std::vector<int>& value, GraphGameScratch& s) {
	const int n = g.size();
	value.assign(n, 0);
	for (int i = 0; i < n; i++)
		if (g.terminal[i]) value[i] = g.payoff[i];

	// Reverse edges over the non-terminal nodes; out-of-range children ignored
	s.deg.assign(n, 0);
	s.pfirst.assign(n + 1, 0);
	for (int q = 0; q < n; q++) {
		if (g.terminal[q]) continue;
		for (int k = g.first[q]; k < g.first[q + 1]; k++) {
			const int c = g.child[k];
			if (c >= 0 && c < n) {
				s.deg[q]++;
				s.pfirst[c + 1]++;
			}
		}
	}
	for (int i = 0; i < n; i++) s.pfirst[i + 1] += s.pfirst[i];
	s.parent.resize(s.pfirst[n]);
	s.pos.assign(s.pfirst.begin(), s.pfirst.begin() + n);
	for (int q = 0; q < n; q++) {
		if (g.terminal[q]) continue;
		for (int k = g.first[q]; k < g.first[q + 1]; k++) {
			const int c = g.child[k];
			if (c >= 0 && c < n) s.parent[s.pos[c]++] = q;
		}
	}

	for (int pass = 0; pass < 2; pass++) {
		const bool positive = pass == 0;
		s.joined.assign(n, 0);
		s.need.resize(n);
		s.sources.clear();
		s.delayed.clear();
		for (int i = 0; i < n; i++) {
			if (!g.terminal[i]) {
				// The side that must reach the bound needs one option, the other needs all
				const bool one = positive ? g.maximizer[i] : !g.maximizer[i];
				s.need[i] = one ? 1 : s.deg[i] + g.has_floor[i];
			}
			if ((g.terminal[i] || g.has_floor[i]) && (positive ? g.payoff[i] > 0 : g.payoff[i] < 0))
				s.sources.push_back({ g.payoff[i], i });
		}
		if (positive)
			std::sort(s.sources.begin(), s.sources.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
		else
			std::sort(s.sources.begin(), s.sources.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

		// One option of q is hit at threshold p; q joins when its last needed option is hit
		auto hit = [&](int q, int p) {
			if (s.joined[q] || --s.need[q] != 0) return;
			s.joined[q] = 1;
			if (positive ? g.maximizer[q] && p > g.mate_from : !g.maximizer[q] && p < -g.mate_from) {
				s.delayed.push_back({ positive ? p - g.mate_step : p + g.mate_step, q });
				return;
			}
			if (!g.terminal[q] && value[q] <= 0) value[q] = p; // never overwrite the positive pass
			s.stack.push_back(q);
		};
		// Propagates the joins on the stack to their parents
		auto drain = [&](int p) {
			while (!s.stack.empty()) {
				const int c = s.stack.back();
				s.stack.pop_back();
				for (int k = s.pfirst[c]; k < s.pfirst[c + 1]; k++)
					hit(s.parent[k], p);
			}
		};

		// The delayed nodes down to `bound`, in the order they went in: already sorted, best first
		size_t next_delayed = 0;
		auto join_delayed = [&](const int bound) {
			while (next_delayed < s.delayed.size()) {
				const auto [p, q] = s.delayed[next_delayed];
				if (positive ? p < bound : p > bound) return;
				next_delayed++;
				if (value[q] <= 0) value[q] = p; // never overwrite the positive pass
				s.stack.push_back(q);
				drain(p);
			}
		};

		for (const auto& [p, src] : s.sources) {
			join_delayed(p);
			if (g.terminal[src]) {
				if (s.joined[src]) continue;
				s.joined[src] = 1;
				value[src] = g.payoff[src];
				s.stack.push_back(src);
			}
			else {
				hit(src, p);
			}
			drain(p);
		}
		join_delayed(0);
	}
}
