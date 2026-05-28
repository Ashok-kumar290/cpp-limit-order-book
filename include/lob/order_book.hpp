#pragma once

#include "lob/order.hpp"
#include "lob/trade.hpp"

#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace lob {

struct DepthLevel {
    std::int64_t price{};
    std::uint64_t quantity{};
    std::uint64_t order_count{};
};

struct ReplaceResult {
    bool accepted{};
    std::vector<Trade> trades;
};

class OrderBook {
public:
    std::vector<Trade> add_order(const Order& order);
    bool cancel_order(std::uint64_t order_id);
    ReplaceResult replace_order(std::uint64_t order_id, std::int64_t new_price, std::uint64_t new_quantity, std::uint64_t timestamp);

    std::optional<std::int64_t> best_bid() const;
    std::optional<std::int64_t> best_ask() const;
    std::optional<std::int64_t> spread() const;
    std::uint64_t resting_order_count() const;
    bool has_order(std::uint64_t order_id) const;
    std::vector<Order> resting_orders() const;

    std::vector<DepthLevel> bid_depth(std::uint64_t levels) const;
    std::vector<DepthLevel> ask_depth(std::uint64_t levels) const;

private:
    using OrderQueue = std::list<Order>;
    using BidBook = std::map<std::int64_t, OrderQueue, std::greater<>>;
    using AskBook = std::map<std::int64_t, OrderQueue>;

    struct OrderLocation {
        Side side;
        std::int64_t price;
        OrderQueue::iterator iterator;
    };

    std::vector<Trade> match_buy(Order incoming);
    std::vector<Trade> match_sell(Order incoming);
    bool can_fully_fill_buy(const Order& order) const;
    bool can_fully_fill_sell(const Order& order) const;
    static bool prevents_self_trade(const Order& incoming, const Order& resting);
    void rest_order(const Order& order);

    BidBook bids_;
    AskBook asks_;
    std::unordered_map<std::uint64_t, OrderLocation> order_index_;
};

}  // namespace lob
