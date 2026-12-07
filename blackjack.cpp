#include <algorithm>
#include <array>
#include <iomanip>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>
#include <random>

// Card ranks indexed 0..9:
// 0 = Ace, 1 = 2, 2 = 3, ..., 8 = 9, 9 = 10/J/Q/K
using Shoe = std::array<int, 10>;

std::string rank_name(int r) {
    if (r == 0) return "A";
    if (r == 9) return "10";
    return std::to_string(r + 1);
}

struct Rules {
    int num_decks = 6;
    double blackjack_payout = 1.5; // 3:2
    bool dealer_hits_soft_17 = false; // false = S17, true = H17
    bool late_surrender = true;
};

struct HandState {
    int total = 0;
    bool is_soft = false;
    int cards_count = 0;
    std::vector<int> cards;
};

// Update hand state when drawing card rank r (0=Ace, 1..8=2..9, 9=10-val)
HandState add_card(HandState h, int r) {
    int val = (r == 0) ? 11 : (r + 1);
    h.total += val;
    if (r == 0) h.is_soft = true;
    h.cards_count++;
    h.cards.push_back(r);

    if (h.total > 21 && h.is_soft) {
        h.total -= 10;
        h.is_soft = false;
    }
    return h;
}

// Custom hash for memoizing (Shoe + HandState)
struct StateKey {
    Shoe shoe;
    int total;
    bool is_soft;

    bool operator==(const StateKey& o) const {
        return total == o.total && is_soft == o.is_soft && shoe == o.shoe;
    }
};

struct KeyHash {
    std::size_t operator()(const StateKey& k) const {
        std::size_t h = (k.total << 1) | (k.is_soft ? 1 : 0);
        for (int c : k.shoe) {
            h ^= std::hash<int>{}(c) + 0x9e3779b9 + (h << 6) + (h >> 2);
        }
        return h;
    }
};

// Outcome distribution for Dealer final totals:
// Index 0: 17, 1: 18, 2: 19, 3: 20, 4: 21, 5: Bust (>21)
using DealerProbs = std::array<double, 6>;

class Calc {
public:
    explicit Calc(Rules rules) : rules_(rules) {}

    void evaluate(Shoe shoe, HandState player, int dealer_upcard) {
        
        std::cout << "====================================================\n";
        std::cout << "Player Hand: ";
        for (size_t i = 0; i < player.cards.size(); ++i) {
            std::cout << rank_name(player.cards[i]) << (i + 1 < player.cards.size() ? " + " : "");
        }
        std::cout << " (" << (player.is_soft ? "Soft " : "Hard ") << player.total << ")\n";
        std::cout << "Dealer Upcard: " << rank_name(dealer_upcard) << "\n";
        std::cout << "====================================================\n";

        int total_cards = 0;
        for (int c : shoe) total_cards += c;

        bool player_bj = (player.cards_count == 2 && player.total == 21);

        double p_dealer_bj = 0.0;
        if (dealer_upcard == 0) {
            p_dealer_bj = static_cast<double>(shoe[9]) / total_cards;
        } else if (dealer_upcard == 9) {
            p_dealer_bj = static_cast<double>(shoe[0]) / total_cards;
        }

        if (player_bj) {
            double ev = (1.0 - p_dealer_bj) * rules_.blackjack_payout;
            std::cout << "Player has Blackjack! Exact EV: " << std::fixed << std::setprecision(6) << ev << "\n";
            return;
        }

        HandState dealer_start = add_card(HandState{}, dealer_upcard);

        double ev_stand  = calc_stand_ev(shoe, player, dealer_start, true);
        double ev_hit    = calc_hit_ev(shoe, player, dealer_start);
        double ev_double = (player.cards_count == 2) ? calc_double_ev(shoe, player, dealer_start) : -999.0;
        double ev_surr   = (rules_.late_surrender && player.cards_count == 2) ? -0.5 : -999.0;

        auto adjust_peek = [&](double cond_ev) {
            return p_dealer_bj * (-1.0) + (1.0 - p_dealer_bj) * cond_ev;
        };

        // Determine best move
        std::string best_move = "Stand";
        double best_ev = ev_stand;
        if (ev_hit > best_ev) { best_ev = ev_hit; best_move = "Hit"; }
        if (player.cards_count == 2 && ev_double > best_ev) { best_ev = ev_double; best_move = "Double"; }
        if (rules_.late_surrender && player.cards_count == 2 && ev_surr > best_ev) { best_ev = ev_surr; best_move = "Surrender"; }

        std::cout << std::fixed << std::setprecision(6);
        std::cout << "EVs (conditioned on no dealer BJ | unconditional w/ peek):\n";
        std::cout << "  Stand:     " << ev_stand  << "  |  " << adjust_peek(ev_stand)  << "\n";
        std::cout << "  Hit:       " << ev_hit    << "  |  " << adjust_peek(ev_hit)    << "\n";
        if (player.cards_count == 2) {
            std::cout << "  Double:    " << ev_double << "  |  " << adjust_peek(ev_double) << "\n";
            if (rules_.late_surrender) {
                std::cout << "  Surrender: " << ev_surr   << "  |  " << adjust_peek(ev_surr)   << "\n";
            }
        }
        std::cout << "----------------------------------------------------\n";
        std::cout << "Best Move: " << best_move << " (EV: " << best_ev << ")\n";
    }

private:
    Rules rules_;
    std::unordered_map<StateKey, DealerProbs, KeyHash> dealer_memo_;
    std::unordered_map<StateKey, double, KeyHash> player_memo_;

    DealerProbs get_dealer_probs(const Shoe& shoe, HandState dealer, bool forbid_bj) {
        if (dealer.total > 21) {
            return {0, 0, 0, 0, 0, 1.0};
        }
        bool must_stand = (dealer.total > 17) ||
                          (dealer.total == 17 && (!dealer.is_soft || !rules_.dealer_hits_soft_17));
        if (must_stand) {
            DealerProbs res{};
            res[dealer.total - 17] = 1.0;
            return res;
        }

        StateKey key{shoe, dealer.total, dealer.is_soft};
        if (!forbid_bj) {
            auto it = dealer_memo_.find(key);
            if (it != dealer_memo_.end()) return it->second;
        }

        int valid_cards = 0;
        for (int r = 0; r < 10; ++r) {
            if (shoe[r] == 0) continue;
            if (forbid_bj && dealer.cards_count == 1) {
                if ((dealer.total == 11 && r == 9) || (dealer.total == 10 && r == 0)) continue;
            }
            valid_cards += shoe[r];
        }

        DealerProbs total_probs{};
        Shoe next_shoe = shoe;

        for (int r = 0; r < 10; ++r) {
            if (shoe[r] == 0) continue;
            if (forbid_bj && dealer.cards_count == 1) {
                if ((dealer.total == 11 && r == 9) || (dealer.total == 10 && r == 0)) continue;
            }

            double prob = static_cast<double>(shoe[r]) / valid_cards;
            next_shoe[r]--;
            DealerProbs sub = get_dealer_probs(next_shoe, add_card(dealer, r), false);
            next_shoe[r]++;

            for (int i = 0; i < 6; ++i) total_probs[i] += prob * sub[i];
        }

        if (!forbid_bj) dealer_memo_[key] = total_probs;
        return total_probs;
    }

    double calc_stand_ev(const Shoe& shoe, HandState player, HandState dealer_start, bool forbid_bj) {
        if (player.total > 21) return -1.0;
        DealerProbs dp = get_dealer_probs(shoe, dealer_start, forbid_bj);

        double ev = dp[5] * 1.0;
        for (int d_tot = 17; d_tot <= 21; ++d_tot) {
            double p = dp[d_tot - 17];
            if (player.total > d_tot) ev += p * 1.0;
            else if (player.total < d_tot) ev -= p * 1.0;
        }
        return ev;
    }

    double calc_optimal_post_hit(const Shoe& shoe, HandState player, HandState dealer_start) {
        if (player.total > 21) return -1.0;
        if (player.total == 21) return calc_stand_ev(shoe, player, dealer_start, true);

        StateKey key{shoe, player.total, player.is_soft};
        auto it = player_memo_.find(key);
        if (it != player_memo_.end()) return it->second;

        double stand_ev = calc_stand_ev(shoe, player, dealer_start, true);
        double hit_ev   = calc_hit_ev(shoe, player, dealer_start);
        double best     = std::max(stand_ev, hit_ev);

        player_memo_[key] = best;
        return best;
    }

    double calc_hit_ev(const Shoe& shoe, HandState player, HandState dealer_start) {
        int valid_cards = 0;
        for (int r = 0; r < 10; ++r) valid_cards += shoe[r];

        double ev = 0.0;
        Shoe next_shoe = shoe;
        for (int r = 0; r < 10; ++r) {
            if (shoe[r] == 0) continue;
            double prob = static_cast<double>(shoe[r]) / valid_cards;
            next_shoe[r]--;
            ev += prob * calc_optimal_post_hit(next_shoe, add_card(player, r), dealer_start);
            next_shoe[r]++;
        }
        return ev;
    }

    double calc_double_ev(const Shoe& shoe, HandState player, HandState dealer_start) {
        int valid_cards = 0;
        for (int c : shoe) valid_cards += c;

        double ev = 0.0;
        Shoe next_shoe = shoe;
        for (int r = 0; r < 10; ++r) {
            if (shoe[r] == 0) continue;
            double prob = static_cast<double>(shoe[r]) / valid_cards;
            next_shoe[r]--;
            ev += prob * (2.0 * calc_stand_ev(next_shoe, add_card(player, r), dealer_start, true));
            next_shoe[r]++;
        }
        return ev;
    }
};

// Draws a random card rank (0..9) weighted by remaining counts in the shoe
int draw_random_card(Shoe& shoe, std::mt19937& rng) 
{
    int total_cards = 0;
    for (int count : shoe) total_cards += count;

    std::uniform_int_distribution<int> dist(0, total_cards - 1);
    int pick = dist(rng);

    int cumulative = 0;
    for (int r = 0; r < 10; ++r) {
        cumulative += shoe[r];
        if (pick < cumulative) {
            shoe[r]--; // Remove the drawn card from the shoe
            return r;
        }
    }
    return 0;
}


void reset_shoe(Shoe& shoe, int num_decks) {
    for (int r = 0; r < 9; ++r) shoe[r] = 4 * num_decks;
    shoe[9] = 16 * num_decks; // 10, J, Q, K
}


int remaining_cards(const Shoe& shoe) {
    int total = 0;
    for (int count : shoe) total += count;
    return total;
}


int main() {
    Rules rules; // 6 decks, 3:2, S17, Late Surrender
    Shoe shoe;
    reset_shoe(shoe, rules.num_decks);

    int total_shoe_size = 52 * rules.num_decks;
    int cut_card = total_shoe_size / 4; // Reshuffle when 25% of shoe remains (75% penetration)

    std::random_device rd;
    std::mt19937 rng(rd());
    Calc calc(rules);

    int hand_num = 1;
    std::string input;

    while (true) {
        if (remaining_cards(shoe) <= cut_card) {
            std::cout << "\n*** Cut card reached! Reshuffling " << rules.num_decks << "-deck shoe... ***\n";
            reset_shoe(shoe, rules.num_decks);
        }

        std::cout << "\n[Hand #" << hand_num++ << " | Cards left in shoe: " << remaining_cards(shoe) << "]\n";

        int p1   = draw_random_card(shoe, rng);
        int p2   = draw_random_card(shoe, rng);
        int d_up = draw_random_card(shoe, rng);

        HandState player;
        player = add_card(player, p1);
        player = add_card(player, p2);

        calc.evaluate(shoe, player, d_up);

        std::cout << "\n[enter] next hand, 'r' reshuffle, 'q' quit: ";
        std::getline(std::cin, input);

        if (input == "q" || input == "Q") {
            break;
        } else if (input == "r" || input == "R") {
            std::cout << "\nReshuffling shoe\n";
            reset_shoe(shoe, rules.num_decks);
        }
    }

    return 0;
}