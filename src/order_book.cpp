#include "lob/order_book.hpp"

#include <algorithm>

namespace lob {

std::vector<Trade> OrderBook::add_order(const Order& order) {
    if (order.quantity == 0) {
        return {};
    }

    if (order.time_in_force == TimeInForce::Fok) {
        const bool fillable = order.side == Side::Buy ? can_fully_fill_buy(order) : can_fully_fill_sell(order);
        if (!fillable) {
            return {};
        }
    }

    if (order.side == Side::Buy) {
        return match_buy(order);
    }

    return match_sell(order);
}

std::vector<Trade> OrderBook::match_buy(Order incoming) {
    std::vector<Trade> trades;

    while (incoming.quantity > 0 && !asks_.empty()) {
        auto best_ask = asks_.begin();

        if (incoming.type == OrderType::Limit && best_ask->first > incoming.price) {
            break;
        }

        auto& queue = best_ask->second;

        while (incoming.quantity > 0 && !queue.empty()) {
            auto resting = queue.begin();
            if (prevents_self_trade(incoming, *resting)) {
                return trades;
            }

            const std::uint64_t quantity = std::min(incoming.quantity, resting->quantity);

            trades.push_back(Trade{
                .symbol = incoming.symbol,
                .buy_order_id = incoming.id,
                .sell_order_id = resting->id,
                .price = resting->price,
                .quantity = quantity,
                .timestamp = incoming.timestamp,
            });

            incoming.quantity -= quantity;
            resting->quantity -= quantity;

            if (resting->quantity == 0) {
                order_index_.erase(resting->id);
                queue.erase(resting);
            }
        }

        if (queue.empty()) {
            asks_.erase(best_ask);
        }
    }

    if (incoming.quantity > 0 && incoming.type == OrderType::Limit && incoming.time_in_force == TimeInForce::Gtc) {
        rest_order(incoming);
    }

    return trades;
}

std::vector<Trade> OrderBook::match_sell(Order incoming) {
    std::vector<Trade> trades;

    while (incoming.quantity > 0 && !bids_.empty()) {
        auto best_bid = bids_.begin();

        if (incoming.type == OrderType::Limit && best_bid->first < incoming.price) {
            break;
        }

        auto& queue = best_bid->second;

        while (incoming.quantity > 0 && !queue.empty()) {
            auto resting = queue.begin();
            if (prevents_self_trade(incoming, *resting)) {
                return trades;
            }

            const std::uint64_t quantity = std::min(incoming.quantity, resting->quantity);

            trades.push_back(Trade{
                .symbol = incoming.symbol,
                .buy_order_id = resting->id,
                .sell_order_id = incoming.id,
                .price = resting->price,
                .quantity = quantity,
                .timestamp = incoming.timestamp,
            });

            incoming.quantity -= quantity;
            resting->quantity -= quantity;

            if (resting->quantity == 0) {
                order_index_.erase(resting->id);
                queue.erase(resting);
            }
        }

        if (queue.empty()) {
            bids_.erase(best_bid);
        }
    }

    if (incoming.quantity > 0 && incoming.type == OrderType::Limit && incoming.time_in_force == TimeInForce::Gtc) {
        rest_order(incoming);
    }

    return trades;
}

bool OrderBook::can_fully_fill_buy(const Order& order) const {
    std::uint64_t available = 0;

    for (const auto& [price, queue] : asks_) {
        if (order.type == OrderType::Limit && price > order.price) {
            break;
        }

        for (const auto& resting : queue) {
            if (prevents_self_trade(order, resting)) {
                continue;
            }
            available += resting.quantity;
            if (available >= order.quantity) {
                return true;
            }
        }
    }

    return false;
}

bool OrderBook::can_fully_fill_sell(const Order& order) const {
    std::uint64_t available = 0;

    for (const auto& [price, queue] : bids_) {
        if (order.type == OrderType::Limit && price < order.price) {
            break;
        }

        for (const auto& resting : queue) {
            if (prevents_self_trade(order, resting)) {
                continue;
            }
            available += resting.quantity;
            if (available >= order.quantity) {
                return true;
            }
        }
    }

    return false;
}

bool OrderBook::prevents_self_trade(const Order& incoming, const Order& resting) {
    return incoming.self_trade_prevention == SelfTradePrevention::CancelNewest &&
           !incoming.participant_id.empty() &&
           incoming.participant_id == resting.participant_id;
}

void OrderBook::rest_order(const Order& order) {
    if (order.side == Side::Buy) {
        auto& queue = bids_[order.price];
        queue.push_back(order);
        auto iterator = std::prev(queue.end());
        order_index_[order.id] = OrderLocation{
            .side = order.side,
            .price = order.price,
            .iterator = iterator,
        };
        return;
    }

    auto& queue = asks_[order.price];
    queue.push_back(order);
    auto iterator = std::prev(queue.end());
    order_index_[order.id] = OrderLocation{
        .side = order.side,
        .price = order.price,
        .iterator = iterator,
    };
}

bool OrderBook::cancel_order(std::uint64_t order_id) {
    auto found = order_index_.find(order_id);
    if (found == order_index_.end()) {
        return false;
    }

    const OrderLocation location = found->second;

    if (location.side == Side::Buy) {
        auto level = bids_.find(location.price);
        if (level != bids_.end()) {
            level->second.erase(location.iterator);
            if (level->second.empty()) {
                bids_.erase(level);
            }
        }
    } else {
        auto level = asks_.find(location.price);
        if (level != asks_.end()) {
            level->second.erase(location.iterator);
            if (level->second.empty()) {
                asks_.erase(level);
            }
        }
    }

    order_index_.erase(found);
    return true;
}


ReplaceResult OrderBook::replace_order(
    std::uint64_t order_id,
    std::int64_t new_price,
    std::uint64_t new_quantity,
    std::uint64_t timestamp
) {
    auto found = order_index_.find(order_id);
    if (found == order_index_.end() || new_quantity == 0) {
        return ReplaceResult{.accepted = false, .trades = {}};
    }

    const OrderLocation location = found->second;
    Order existing = *location.iterator;

    const bool preserves_priority = existing.price == new_price && new_quantity <= existing.quantity;
    if (preserves_priority) {
        location.iterator->quantity = new_quantity;
        location.iterator->timestamp = timestamp;
        return ReplaceResult{.accepted = true, .trades = {}};
    }

    if (!cancel_order(order_id)) {
        return ReplaceResult{.accepted = false, .trades = {}};
    }

    existing.price = new_price;
    existing.quantity = new_quantity;
    existing.timestamp = timestamp;
    existing.type = OrderType::Limit;

    return ReplaceResult{.accepted = true, .trades = add_order(existing)};
}

std::optional<std::int64_t> OrderBook::best_bid() const {
    if (bids_.empty()) {
        return std::nullopt;
    }

    return bids_.begin()->first;
}

std::optional<std::int64_t> OrderBook::best_ask() const {
    if (asks_.empty()) {
        return std::nullopt;
    }

    return asks_.begin()->first;
}

std::uint64_t OrderBook::resting_order_count() const {
    return order_index_.size();
}

bool OrderBook::has_order(std::uint64_t order_id) const {
    return order_index_.contains(order_id);
}

std::vector<Order> OrderBook::resting_orders() const {
    std::vector<Order> orders;
    orders.reserve(order_index_.size());

    for (const auto& [price, queue] : bids_) {
        (void)price;
        for (const auto& order : queue) {
            orders.push_back(order);
        }
    }

    for (const auto& [price, queue] : asks_) {
        (void)price;
        for (const auto& order : queue) {
            orders.push_back(order);
        }
    }

    return orders;
}

std::optional<std::int64_t> OrderBook::spread() const {
    const auto bid = best_bid();
    const auto ask = best_ask();
    if (!bid || !ask) {
        return std::nullopt;
    }
    return *ask - *bid;
}

std::vector<DepthLevel> OrderBook::bid_depth(std::uint64_t levels) const {
    std::vector<DepthLevel> depth;
    depth.reserve(static_cast<std::size_t>(levels));

    for (const auto& [price, queue] : bids_) {
        if (depth.size() >= levels) {
            break;
        }

        std::uint64_t quantity = 0;
        for (const auto& order : queue) {
            quantity += order.quantity;
        }

        depth.push_back(DepthLevel{
            .price = price,
            .quantity = quantity,
            .order_count = queue.size(),
        });
    }

    return depth;
}

std::vector<DepthLevel> OrderBook::ask_depth(std::uint64_t levels) const {
    std::vector<DepthLevel> depth;
    depth.reserve(static_cast<std::size_t>(levels));

    for (const auto& [price, queue] : asks_) {
        if (depth.size() >= levels) {
            break;
        }

        std::uint64_t quantity = 0;
        for (const auto& order : queue) {
            quantity += order.quantity;
        }

        depth.push_back(DepthLevel{
            .price = price,
            .quantity = quantity,
            .order_count = queue.size(),
        });
    }

    return depth;
}

}  // namespace lob
