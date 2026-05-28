#include "lob/matching_engine.hpp"
#include "lob/order_book.hpp"

#include <cassert>
#include <cstdint>
#include <vector>

namespace {

lob::Order limit_order(
    std::uint64_t id,
    lob::Side side,
    std::int64_t price,
    std::uint64_t quantity,
    std::uint64_t timestamp
) {
    return lob::Order{
        .id = id,
        .symbol = "AAPL",
        .side = side,
        .type = lob::OrderType::Limit,
        .price = price,
        .quantity = quantity,
        .timestamp = timestamp,
    };
}

lob::Order market_order(
    std::uint64_t id,
    lob::Side side,
    std::uint64_t quantity,
    std::uint64_t timestamp
) {
    return lob::Order{
        .id = id,
        .symbol = "AAPL",
        .side = side,
        .type = lob::OrderType::Market,
        .price = 0,
        .quantity = quantity,
        .timestamp = timestamp,
    };
}

lob::Order limit_order_tif(
    std::uint64_t id,
    lob::Side side,
    std::int64_t price,
    std::uint64_t quantity,
    std::uint64_t timestamp,
    lob::TimeInForce time_in_force
) {
    auto order = limit_order(id, side, price, quantity, timestamp);
    order.time_in_force = time_in_force;
    return order;
}

lob::Order participant_limit_order(
    std::uint64_t id,
    lob::Side side,
    std::int64_t price,
    std::uint64_t quantity,
    std::uint64_t timestamp,
    const std::string& participant_id
) {
    auto order = limit_order(id, side, price, quantity, timestamp);
    order.participant_id = participant_id;
    return order;
}

void test_empty_book() {
    lob::OrderBook book;

    assert(!book.best_bid().has_value());
    assert(!book.best_ask().has_value());
    assert(book.resting_order_count() == 0);
}

void test_add_resting_limit_orders() {
    lob::OrderBook book;

    auto trades1 = book.add_order(limit_order(1, lob::Side::Buy, 10000, 100, 1));
    auto trades2 = book.add_order(limit_order(2, lob::Side::Sell, 10100, 50, 2));

    assert(trades1.empty());
    assert(trades2.empty());
    assert(book.best_bid().value() == 10000);
    assert(book.best_ask().value() == 10100);
    assert(book.resting_order_count() == 2);
}

void test_resting_orders_export_live_book_state() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Buy, 10000, 100, 1));
    book.add_order(limit_order(2, lob::Side::Buy, 10100, 40, 2));
    book.add_order(limit_order(3, lob::Side::Sell, 10300, 75, 3));
    book.add_order(limit_order(4, lob::Side::Sell, 10200, 50, 4));
    book.cancel_order(1);

    const auto orders = book.resting_orders();

    assert(orders.size() == 3);
    assert(orders[0].id == 2);
    assert(orders[0].side == lob::Side::Buy);
    assert(orders[0].price == 10100);
    assert(orders[0].quantity == 40);
    assert(orders[1].id == 4);
    assert(orders[1].side == lob::Side::Sell);
    assert(orders[1].price == 10200);
    assert(orders[2].id == 3);
    assert(orders[2].side == lob::Side::Sell);
    assert(orders[2].price == 10300);
}

void test_limit_order_match() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10000, 100, 1));
    auto trades = book.add_order(limit_order(2, lob::Side::Buy, 10000, 40, 2));

    assert(trades.size() == 1);
    assert(trades[0].buy_order_id == 2);
    assert(trades[0].sell_order_id == 1);
    assert(trades[0].price == 10000);
    assert(trades[0].quantity == 40);

    assert(book.best_ask().value() == 10000);
    assert(book.resting_order_count() == 1);
}

void test_full_fill_removes_resting_order() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10000, 100, 1));
    auto trades = book.add_order(limit_order(2, lob::Side::Buy, 10000, 100, 2));

    assert(trades.size() == 1);
    assert(trades[0].quantity == 100);
    assert(!book.best_ask().has_value());
    assert(book.resting_order_count() == 0);
}

void test_market_order_sweeps_best_price() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10000, 100, 1));
    book.add_order(limit_order(2, lob::Side::Sell, 10100, 100, 2));

    auto trades = book.add_order(market_order(3, lob::Side::Buy, 150, 3));

    assert(trades.size() == 2);
    assert(trades[0].price == 10000);
    assert(trades[0].quantity == 100);
    assert(trades[1].price == 10100);
    assert(trades[1].quantity == 50);

    assert(book.best_ask().value() == 10100);
    assert(book.resting_order_count() == 1);
}

void test_cancel_order() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Buy, 10000, 100, 1));

    assert(book.cancel_order(1));
    assert(!book.cancel_order(1));
    assert(!book.best_bid().has_value());
    assert(book.resting_order_count() == 0);
}

void test_price_time_priority() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10000, 100, 1));
    book.add_order(limit_order(2, lob::Side::Sell, 10000, 100, 2));

    auto trades = book.add_order(market_order(3, lob::Side::Buy, 150, 3));

    assert(trades.size() == 2);
    assert(trades[0].sell_order_id == 1);
    assert(trades[0].quantity == 100);
    assert(trades[1].sell_order_id == 2);
    assert(trades[1].quantity == 50);
}

void test_non_crossing_limit_order_rests() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10100, 100, 1));
    auto trades = book.add_order(limit_order(2, lob::Side::Buy, 10000, 100, 2));

    assert(trades.empty());
    assert(book.best_bid().value() == 10000);
    assert(book.best_ask().value() == 10100);
    assert(book.resting_order_count() == 2);
}

void test_ioc_does_not_rest_residual() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10100, 50, 1));
    auto trades = book.add_order(limit_order_tif(2, lob::Side::Buy, 10100, 70, 2, lob::TimeInForce::Ioc));

    assert(trades.size() == 1);
    assert(trades[0].quantity == 50);
    assert(!book.best_bid().has_value());
    assert(!book.best_ask().has_value());
    assert(book.resting_order_count() == 0);
}

void test_fok_does_not_trade_if_full_quantity_unavailable() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10100, 50, 1));
    auto trades = book.add_order(limit_order_tif(2, lob::Side::Buy, 10100, 70, 2, lob::TimeInForce::Fok));

    assert(trades.empty());
    assert(book.best_ask().value() == 10100);
    assert(book.resting_order_count() == 1);
}

void test_fok_fills_when_full_quantity_available() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10100, 50, 1));
    book.add_order(limit_order(2, lob::Side::Sell, 10200, 50, 2));
    auto trades = book.add_order(limit_order_tif(3, lob::Side::Buy, 10200, 100, 3, lob::TimeInForce::Fok));

    assert(trades.size() == 2);
    assert(trades[0].quantity == 50);
    assert(trades[1].quantity == 50);
    assert(!book.best_ask().has_value());
    assert(book.resting_order_count() == 0);
}

void test_self_trade_prevention_expires_incoming_order() {
    lob::OrderBook book;

    book.add_order(participant_limit_order(1, lob::Side::Sell, 10100, 100, 1, "MM1"));
    auto trades = book.add_order(participant_limit_order(2, lob::Side::Buy, 10100, 50, 2, "MM1"));

    assert(trades.empty());
    assert(book.best_ask().value() == 10100);
    assert(book.resting_order_count() == 1);
    assert(!book.best_bid().has_value());
}

void test_self_trade_prevention_allows_different_participants() {
    lob::OrderBook book;

    book.add_order(participant_limit_order(1, lob::Side::Sell, 10100, 100, 1, "MM1"));
    auto trades = book.add_order(participant_limit_order(2, lob::Side::Buy, 10100, 50, 2, "MM2"));

    assert(trades.size() == 1);
    assert(trades[0].quantity == 50);
    assert(book.best_ask().value() == 10100);
    assert(book.resting_order_count() == 1);
}

void test_fok_ignores_same_participant_liquidity() {
    lob::OrderBook book;

    book.add_order(participant_limit_order(1, lob::Side::Sell, 10100, 100, 1, "MM1"));
    auto order = participant_limit_order(2, lob::Side::Buy, 10100, 100, 2, "MM1");
    order.time_in_force = lob::TimeInForce::Fok;
    auto trades = book.add_order(order);

    assert(trades.empty());
    assert(book.best_ask().value() == 10100);
    assert(book.resting_order_count() == 1);
}

void test_engine_reports_self_trade_prevention_as_expired() {
    lob::MatchingEngine engine;

    auto resting = engine.submit_checked(participant_limit_order(1, lob::Side::Sell, 10100, 100, 1, "MM1"));
    auto prevented = engine.submit_checked(participant_limit_order(2, lob::Side::Buy, 10100, 50, 2, "MM1"));

    assert(resting.status == lob::OrderStatus::New);
    assert(prevented.accepted);
    assert(prevented.status == lob::OrderStatus::Expired);
    assert(prevented.trades.empty());
}

void test_depth_aggregates_price_levels() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Buy, 10000, 100, 1));
    book.add_order(limit_order(2, lob::Side::Buy, 10000, 50, 2));
    book.add_order(limit_order(3, lob::Side::Buy, 9900, 75, 3));
    book.add_order(limit_order(4, lob::Side::Sell, 10100, 20, 4));
    book.add_order(limit_order(5, lob::Side::Sell, 10200, 30, 5));

    const auto bids = book.bid_depth(2);
    const auto asks = book.ask_depth(2);

    assert(bids.size() == 2);
    assert(bids[0].price == 10000);
    assert(bids[0].quantity == 150);
    assert(bids[0].order_count == 2);
    assert(bids[1].price == 9900);
    assert(bids[1].quantity == 75);
    assert(bids[1].order_count == 1);

    assert(asks.size() == 2);
    assert(asks[0].price == 10100);
    assert(asks[0].quantity == 20);
    assert(asks[0].order_count == 1);
    assert(asks[1].price == 10200);
    assert(asks[1].quantity == 30);
    assert(asks[1].order_count == 1);

    assert(book.spread().value() == 100);
}

void test_replace_reduces_quantity_preserves_priority() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10000, 100, 1));
    book.add_order(limit_order(2, lob::Side::Sell, 10000, 100, 2));

    auto replace = book.replace_order(1, 10000, 40, 3);
    assert(replace.accepted);
    assert(replace.trades.empty());

    auto trades = book.add_order(market_order(3, lob::Side::Buy, 60, 4));
    assert(trades.size() == 2);
    assert(trades[0].sell_order_id == 1);
    assert(trades[0].quantity == 40);
    assert(trades[1].sell_order_id == 2);
    assert(trades[1].quantity == 20);
}

void test_replace_increases_quantity_loses_priority() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Sell, 10000, 100, 1));
    book.add_order(limit_order(2, lob::Side::Sell, 10000, 100, 2));

    auto replace = book.replace_order(1, 10000, 150, 3);
    assert(replace.accepted);
    assert(replace.trades.empty());

    auto trades = book.add_order(market_order(3, lob::Side::Buy, 120, 4));
    assert(trades.size() == 2);
    assert(trades[0].sell_order_id == 2);
    assert(trades[0].quantity == 100);
    assert(trades[1].sell_order_id == 1);
    assert(trades[1].quantity == 20);
}

void test_replace_price_can_cross_book() {
    lob::OrderBook book;

    book.add_order(limit_order(1, lob::Side::Buy, 10000, 100, 1));
    book.add_order(limit_order(2, lob::Side::Sell, 10100, 50, 2));

    auto replace = book.replace_order(1, 10100, 80, 3);
    assert(replace.accepted);
    assert(replace.trades.size() == 1);
    assert(replace.trades[0].buy_order_id == 1);
    assert(replace.trades[0].sell_order_id == 2);
    assert(replace.trades[0].price == 10100);
    assert(replace.trades[0].quantity == 50);
    assert(book.best_bid().value() == 10100);
    assert(book.resting_order_count() == 1);
}

std::uint64_t total_depth_orders(const std::vector<lob::DepthLevel>& levels) {
    std::uint64_t total = 0;
    for (const auto& level : levels) {
        total += level.order_count;
    }
    return total;
}

void assert_book_invariants(const lob::OrderBook& book) {
    const auto best_bid = book.best_bid();
    const auto best_ask = book.best_ask();
    if (best_bid && best_ask) {
        assert(*best_bid < *best_ask);
        assert(book.spread().value() > 0);
    }

    const auto bids = book.bid_depth(1000000);
    const auto asks = book.ask_depth(1000000);
    assert(total_depth_orders(bids) + total_depth_orders(asks) == book.resting_order_count());

    for (std::size_t i = 0; i < bids.size(); ++i) {
        assert(bids[i].quantity > 0);
        assert(bids[i].order_count > 0);
        if (i > 0) {
            assert(bids[i - 1].price > bids[i].price);
        }
    }

    for (std::size_t i = 0; i < asks.size(); ++i) {
        assert(asks[i].quantity > 0);
        assert(asks[i].order_count > 0);
        if (i > 0) {
            assert(asks[i - 1].price < asks[i].price);
        }
    }

    if (best_bid) {
        assert(!bids.empty());
        assert(bids.front().price == *best_bid);
    } else {
        assert(bids.empty());
    }

    if (best_ask) {
        assert(!asks.empty());
        assert(asks.front().price == *best_ask);
    } else {
        assert(asks.empty());
    }
}

void test_generated_order_book_invariants() {
    lob::OrderBook book;
    std::vector<std::uint64_t> seen_ids;

    for (std::uint64_t i = 1; i <= 2000; ++i) {
        const bool buy = (i % 2) == 0;
        const bool market = (i % 17) == 0;
        const auto price = static_cast<std::int64_t>(10000 + static_cast<std::int64_t>((i * 37) % 400) - 200);
        const auto quantity = static_cast<std::uint64_t>(1 + ((i * 19) % 250));

        auto order = lob::Order{
            .id = i,
            .symbol = "AAPL",
            .side = buy ? lob::Side::Buy : lob::Side::Sell,
            .type = market ? lob::OrderType::Market : lob::OrderType::Limit,
            .price = market ? 0 : price,
            .quantity = quantity,
            .timestamp = i,
        };
        if (i % 23 == 0) {
            order.time_in_force = lob::TimeInForce::Ioc;
        }

        auto trades = book.add_order(order);
        for (const auto& trade : trades) {
            assert(trade.quantity > 0);
            assert(trade.price > 0);
        }
        seen_ids.push_back(i);

        if (i % 29 == 0 && !seen_ids.empty()) {
            book.cancel_order(seen_ids[(i / 29) % seen_ids.size()]);
        }

        assert_book_invariants(book);
    }
}

void assert_order_state_invariants(const lob::OrderState& state) {
    assert(state.filled_quantity <= state.original_quantity);
    assert(state.remaining_quantity <= state.original_quantity);
    assert(state.filled_quantity + state.remaining_quantity <= state.original_quantity);
    assert(state.updated_timestamp >= state.created_timestamp);

    if (state.status == lob::OrderStatus::Filled ||
        state.status == lob::OrderStatus::Canceled ||
        state.status == lob::OrderStatus::Expired ||
        state.status == lob::OrderStatus::Rejected) {
        assert(state.remaining_quantity == 0);
    }
}

void test_generated_engine_state_invariants() {
    lob::MatchingEngine engine;
    std::vector<std::uint64_t> submitted_ids;

    for (std::uint64_t i = 1; i <= 2000; ++i) {
        const bool buy = (i % 2) == 0;
        const bool market = (i % 19) == 0;
        const auto price = static_cast<std::int64_t>(10000 + static_cast<std::int64_t>((i * 41) % 500) - 250);
        const auto quantity = static_cast<std::uint64_t>(1 + ((i * 23) % 300));
        auto order = lob::Order{
            .id = i,
            .symbol = "AAPL",
            .side = buy ? lob::Side::Buy : lob::Side::Sell,
            .type = market ? lob::OrderType::Market : lob::OrderType::Limit,
            .price = market ? 0 : price,
            .quantity = quantity,
            .timestamp = i,
            .participant_id = (i % 7 == 0) ? "MM1" : "MM2",
        };
        if (i % 31 == 0) {
            order.time_in_force = lob::TimeInForce::Ioc;
        }

        const auto result = engine.submit_checked(order);
        assert(result.reason == lob::RejectReason::None);
        submitted_ids.push_back(i);

        if (i % 37 == 0 && !submitted_ids.empty()) {
            const auto cancel_id = submitted_ids[(i / 37) % submitted_ids.size()];
            const auto state = engine.order_state(cancel_id);
            if (state && (state->status == lob::OrderStatus::New || state->status == lob::OrderStatus::PartiallyFilled)) {
                engine.cancel_checked("AAPL", cancel_id, i + 100000);
            }
        }

        for (const auto id : submitted_ids) {
            const auto state = engine.order_state(id);
            assert(state.has_value());
            assert_order_state_invariants(*state);
        }

        const auto* book = engine.book("AAPL");
        if (book != nullptr) {
            assert_book_invariants(*book);
        }
    }
}

void test_engine_reports_submit_lifecycle_statuses() {
    lob::MatchingEngine engine;

    auto resting = engine.submit_checked(limit_order(1, lob::Side::Buy, 10000, 100, 1));
    auto partial = engine.submit_checked(limit_order(2, lob::Side::Sell, 10000, 40, 2));
    auto filled = engine.submit_checked(limit_order(3, lob::Side::Sell, 10000, 60, 3));
    auto expired = engine.submit_checked(limit_order_tif(4, lob::Side::Buy, 9900, 10, 4, lob::TimeInForce::Ioc));

    lob::MatchingEngine partial_engine;
    partial_engine.submit_checked(limit_order(10, lob::Side::Sell, 10100, 40, 1));
    auto partially_filled = partial_engine.submit_checked(limit_order(11, lob::Side::Buy, 10100, 100, 2));

    lob::MatchingEngine market_engine;
    auto expired_market = market_engine.submit_checked(market_order(20, lob::Side::Buy, 100, 1));

    assert(resting.accepted);
    assert(resting.status == lob::OrderStatus::New);
    assert(partial.accepted);
    assert(partial.status == lob::OrderStatus::Filled);
    assert(filled.accepted);
    assert(filled.status == lob::OrderStatus::Filled);
    assert(expired.accepted);
    assert(expired.status == lob::OrderStatus::Expired);
    assert(partially_filled.accepted);
    assert(partially_filled.status == lob::OrderStatus::PartiallyFilled);
    assert(expired_market.accepted);
    assert(expired_market.status == lob::OrderStatus::Expired);
}

void test_engine_reports_cancel_and_replace_statuses() {
    lob::MatchingEngine engine;

    auto resting = engine.submit_checked(limit_order(1, lob::Side::Buy, 10000, 100, 1));
    auto replaced = engine.replace_checked("AAPL", 1, 9900, 80, 2);
    auto canceled = engine.cancel_checked("AAPL", 1);

    assert(resting.status == lob::OrderStatus::New);
    assert(replaced.accepted);
    assert(replaced.status == lob::OrderStatus::Replaced);
    assert(canceled.accepted);
    assert(canceled.status == lob::OrderStatus::Canceled);
}

void test_engine_tracks_order_state_store() {
    lob::MatchingEngine engine;

    engine.submit_checked(participant_limit_order(1, lob::Side::Sell, 10100, 100, 1, "MM1"));
    engine.submit_checked(participant_limit_order(2, lob::Side::Buy, 10100, 40, 2, "MM2"));
    engine.cancel_checked("AAPL", 1, 3);

    const auto resting = engine.order_state(1);
    const auto aggressor = engine.order_state(2);

    assert(resting.has_value());
    assert(resting->order_id == 1);
    assert(resting->symbol == "AAPL");
    assert(resting->participant_id == "MM1");
    assert(resting->original_quantity == 100);
    assert(resting->filled_quantity == 40);
    assert(resting->remaining_quantity == 0);
    assert(resting->status == lob::OrderStatus::Canceled);
    assert(resting->created_timestamp == 1);
    assert(resting->updated_timestamp == 3);

    assert(aggressor.has_value());
    assert(aggressor->filled_quantity == 40);
    assert(aggressor->remaining_quantity == 0);
    assert(aggressor->status == lob::OrderStatus::Filled);
}

void test_engine_exports_only_resting_orders() {
    lob::MatchingEngine engine;

    engine.submit_checked(participant_limit_order(1, lob::Side::Buy, 10000, 100, 1, "BUYER"));
    engine.submit_checked(participant_limit_order(2, lob::Side::Sell, 10100, 50, 2, "SELLER"));
    engine.submit_checked(participant_limit_order(3, lob::Side::Sell, 10000, 40, 3, "SELLER"));
    engine.cancel_checked("AAPL", 2, 4);

    const auto orders = engine.resting_orders();

    assert(orders.size() == 1);
    assert(orders[0].id == 1);
    assert(orders[0].symbol == "AAPL");
    assert(orders[0].side == lob::Side::Buy);
    assert(orders[0].price == 10000);
    assert(orders[0].quantity == 60);
    assert(orders[0].participant_id == "BUYER");
}

void test_engine_lists_multiple_symbols() {
    lob::MatchingEngine engine;

    engine.submit_checked(lob::Order{.id = 1, .symbol = "MSFT", .side = lob::Side::Buy, .type = lob::OrderType::Limit, .price = 43000, .quantity = 100, .timestamp = 1});
    engine.submit_checked(lob::Order{.id = 2, .symbol = "AAPL", .side = lob::Side::Buy, .type = lob::OrderType::Limit, .price = 19000, .quantity = 100, .timestamp = 2});
    engine.submit_checked(lob::Order{.id = 3, .symbol = "NVDA", .side = lob::Side::Sell, .type = lob::OrderType::Limit, .price = 122000, .quantity = 100, .timestamp = 3});

    const auto symbols = engine.symbols();

    assert(symbols.size() == 3);
    assert(symbols[0] == "AAPL");
    assert(symbols[1] == "MSFT");
    assert(symbols[2] == "NVDA");
    assert(engine.book("AAPL") != nullptr);
    assert(engine.book("MSFT") != nullptr);
    assert(engine.book("NVDA") != nullptr);
}

void test_engine_keeps_rejected_order_state() {
    lob::MatchingEngine engine;

    auto rejected = engine.submit_checked(limit_order(1, lob::Side::Buy, 0, 100, 1));
    auto state = engine.order_state(1);

    assert(!rejected.accepted);
    assert(rejected.status == lob::OrderStatus::Rejected);
    assert(state.has_value());
    assert(state->status == lob::OrderStatus::Rejected);
    assert(state->remaining_quantity == 0);
}

void test_engine_rejects_duplicate_order_id() {
    lob::MatchingEngine engine;

    auto first = engine.submit_checked(limit_order(1, lob::Side::Buy, 10000, 100, 1));
    auto second = engine.submit_checked(limit_order(1, lob::Side::Sell, 10100, 100, 2));

    assert(first.accepted);
    assert(!second.accepted);
    assert(second.reason == lob::RejectReason::DuplicateOrderId);
    assert(second.status == lob::OrderStatus::Rejected);
}

void test_engine_rejects_unknown_cancel() {
    lob::MatchingEngine engine;

    auto result = engine.cancel_checked("AAPL", 404);

    assert(!result.accepted);
    assert(result.reason == lob::RejectReason::UnknownOrderId);
}

void test_engine_rejects_invalid_orders() {
    lob::MatchingEngine engine;

    auto zero_qty = engine.submit_checked(limit_order(1, lob::Side::Buy, 10000, 0, 1));
    auto bad_limit = engine.submit_checked(limit_order(2, lob::Side::Buy, 0, 100, 2));
    auto bad_market = engine.submit_checked(lob::Order{
        .id = 3,
        .symbol = "AAPL",
        .side = lob::Side::Buy,
        .type = lob::OrderType::Market,
        .price = 10000,
        .quantity = 100,
        .timestamp = 3,
    });

    assert(!zero_qty.accepted);
    assert(zero_qty.reason == lob::RejectReason::InvalidQuantity);
    assert(!bad_limit.accepted);
    assert(bad_limit.reason == lob::RejectReason::InvalidPrice);
    assert(!bad_market.accepted);
    assert(bad_market.reason == lob::RejectReason::InvalidPrice);
}

void test_risk_rejects_disallowed_symbol_and_order_size() {
    lob::RiskLimits limits{
        .max_order_quantity = 100,
        .allowed_symbols = {"AAPL"},
    };
    lob::MatchingEngine engine(limits);

    auto bad_symbol = participant_limit_order(1, lob::Side::Buy, 10000, 50, 1, "PM1");
    bad_symbol.symbol = "MSFT";
    auto too_large = participant_limit_order(2, lob::Side::Buy, 10000, 101, 2, "PM1");

    const auto symbol_result = engine.submit_checked(bad_symbol);
    const auto size_result = engine.submit_checked(too_large);

    assert(!symbol_result.accepted);
    assert(symbol_result.reason == lob::RejectReason::SymbolNotAllowed);
    assert(!size_result.accepted);
    assert(size_result.reason == lob::RejectReason::MaxOrderQuantityExceeded);
    assert(engine.book("MSFT") == nullptr);
    assert(engine.book("AAPL") == nullptr);
}

void test_risk_rejects_order_notional_and_gross_exposure() {
    lob::RiskLimits limits{
        .max_order_notional = 1'000'000,
        .max_gross_exposure_per_participant = 1'500'000,
    };
    lob::MatchingEngine engine(limits);

    auto accepted = participant_limit_order(1, lob::Side::Buy, 10000, 100, 1, "PM1");
    auto too_much_gross = participant_limit_order(2, lob::Side::Buy, 10000, 60, 2, "PM1");
    auto too_much_single_order = participant_limit_order(3, lob::Side::Buy, 20000, 100, 3, "PM2");

    const auto first = engine.submit_checked(accepted);
    const auto gross = engine.submit_checked(too_much_gross);
    const auto single = engine.submit_checked(too_much_single_order);

    assert(first.accepted);
    assert(!gross.accepted);
    assert(gross.reason == lob::RejectReason::MaxGrossExposureExceeded);
    assert(!single.accepted);
    assert(single.reason == lob::RejectReason::MaxOrderNotionalExceeded);
}

void test_risk_rejects_open_order_limit_and_replace_risk() {
    lob::RiskLimits limits{
        .max_open_orders_per_participant = 2,
        .max_gross_exposure_per_participant = 2'500'000,
    };
    lob::MatchingEngine engine(limits);

    auto first = engine.submit_checked(participant_limit_order(1, lob::Side::Buy, 10000, 100, 1, "PM1"));
    auto second = engine.submit_checked(participant_limit_order(2, lob::Side::Buy, 10100, 100, 2, "PM1"));
    auto third = engine.submit_checked(participant_limit_order(3, lob::Side::Buy, 10200, 100, 3, "PM1"));
    auto risky_replace = engine.replace_checked("AAPL", 1, 20000, 100, 4);

    assert(first.accepted);
    assert(second.accepted);
    assert(!third.accepted);
    assert(third.reason == lob::RejectReason::MaxOpenOrdersExceeded);
    assert(!risky_replace.accepted);
    assert(risky_replace.reason == lob::RejectReason::MaxGrossExposureExceeded);
    assert(engine.book("AAPL")->best_bid().value() == 10100);
}

void test_risk_rejects_invalid_tick_and_lot_size() {
    lob::RiskLimits limits{
        .tick_size = 5,
        .lot_size = 10,
    };
    lob::MatchingEngine engine(limits);

    auto bad_tick = participant_limit_order(1, lob::Side::Buy, 10003, 100, 1, "PM1");
    auto bad_lot = participant_limit_order(2, lob::Side::Buy, 10005, 15, 2, "PM1");
    auto accepted = participant_limit_order(3, lob::Side::Buy, 10005, 20, 3, "PM1");

    const auto tick = engine.submit_checked(bad_tick);
    const auto lot = engine.submit_checked(bad_lot);
    const auto ok = engine.submit_checked(accepted);

    assert(!tick.accepted);
    assert(tick.reason == lob::RejectReason::InvalidTickSize);
    assert(!lot.accepted);
    assert(lot.reason == lob::RejectReason::InvalidLotSize);
    assert(ok.accepted);
}

void test_post_only_rejects_crossing_order_without_mutating_book() {
    lob::MatchingEngine engine;

    auto resting = engine.submit_checked(participant_limit_order(1, lob::Side::Sell, 10100, 100, 1, "PM1"));
    auto post_only = participant_limit_order(2, lob::Side::Buy, 10100, 50, 2, "PM2");
    post_only.post_only = true;

    const auto result = engine.submit_checked(post_only);

    assert(resting.accepted);
    assert(!result.accepted);
    assert(result.reason == lob::RejectReason::PostOnlyWouldCross);
    assert(engine.book("AAPL")->best_ask().value() == 10100);
    assert(engine.book("AAPL")->resting_order_count() == 1);
}

void test_operational_controls_reject_halted_symbol_and_blocked_participant() {
    lob::RiskLimits limits{
        .halted_symbols = {"AAPL"},
        .blocked_participants = {"BADPM"},
    };
    lob::MatchingEngine engine(limits);

    auto halted = engine.submit_checked(participant_limit_order(1, lob::Side::Buy, 10000, 100, 1, "PM1"));
    auto blocked = participant_limit_order(2, lob::Side::Buy, 10000, 100, 2, "BADPM");
    blocked.symbol = "MSFT";
    auto blocked_result = engine.submit_checked(blocked);

    assert(!halted.accepted);
    assert(halted.reason == lob::RejectReason::SymbolHalted);
    assert(!blocked_result.accepted);
    assert(blocked_result.reason == lob::RejectReason::ParticipantBlocked);
    assert(engine.book("AAPL") == nullptr);
    assert(engine.book("MSFT") == nullptr);
}

void test_participant_kill_switch_cancels_all_live_orders() {
    lob::MatchingEngine engine;

    auto first = engine.submit_checked(participant_limit_order(1, lob::Side::Buy, 10000, 100, 1, "PM1"));
    auto second = participant_limit_order(2, lob::Side::Buy, 9900, 100, 2, "PM1");
    second.symbol = "MSFT";
    auto second_result = engine.submit_checked(second);
    auto other = engine.submit_checked(participant_limit_order(3, lob::Side::Sell, 10100, 100, 3, "PM2"));

    const auto canceled = engine.cancel_all_for_participant("PM1", 10);

    assert(first.accepted);
    assert(second_result.accepted);
    assert(other.accepted);
    assert(canceled == 2);
    assert(engine.order_state(1)->status == lob::OrderStatus::Canceled);
    assert(engine.order_state(2)->status == lob::OrderStatus::Canceled);
    assert(engine.order_state(3)->status == lob::OrderStatus::New);
    assert(engine.book("AAPL")->resting_order_count() == 1);
    assert(engine.book("MSFT")->resting_order_count() == 0);
}

}  // namespace

int main() {
    test_empty_book();
    test_add_resting_limit_orders();
    test_resting_orders_export_live_book_state();
    test_limit_order_match();
    test_full_fill_removes_resting_order();
    test_market_order_sweeps_best_price();
    test_cancel_order();
    test_price_time_priority();
    test_non_crossing_limit_order_rests();
    test_ioc_does_not_rest_residual();
    test_fok_does_not_trade_if_full_quantity_unavailable();
    test_fok_fills_when_full_quantity_available();
    test_self_trade_prevention_expires_incoming_order();
    test_self_trade_prevention_allows_different_participants();
    test_fok_ignores_same_participant_liquidity();
    test_engine_reports_self_trade_prevention_as_expired();
    test_depth_aggregates_price_levels();
    test_replace_reduces_quantity_preserves_priority();
    test_replace_increases_quantity_loses_priority();
    test_replace_price_can_cross_book();
    test_generated_order_book_invariants();
    test_generated_engine_state_invariants();
    test_engine_reports_submit_lifecycle_statuses();
    test_engine_reports_cancel_and_replace_statuses();
    test_engine_tracks_order_state_store();
    test_engine_exports_only_resting_orders();
    test_engine_lists_multiple_symbols();
    test_engine_keeps_rejected_order_state();
    test_engine_rejects_duplicate_order_id();
    test_engine_rejects_unknown_cancel();
    test_engine_rejects_invalid_orders();
    test_risk_rejects_disallowed_symbol_and_order_size();
    test_risk_rejects_order_notional_and_gross_exposure();
    test_risk_rejects_open_order_limit_and_replace_risk();
    test_risk_rejects_invalid_tick_and_lot_size();
    test_post_only_rejects_crossing_order_without_mutating_book();
    test_operational_controls_reject_halted_symbol_and_blocked_participant();
    test_participant_kill_switch_cancels_all_live_orders();

    return 0;
}
