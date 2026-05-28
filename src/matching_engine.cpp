#include "lob/matching_engine.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>

namespace lob {

const char* to_string(RejectReason reason) {
    switch (reason) {
        case RejectReason::None:
            return "NONE";
        case RejectReason::EmptySymbol:
            return "EMPTY_SYMBOL";
        case RejectReason::DuplicateOrderId:
            return "DUPLICATE_ORDER_ID";
        case RejectReason::UnknownOrderId:
            return "UNKNOWN_ORDER_ID";
        case RejectReason::InvalidPrice:
            return "INVALID_PRICE";
        case RejectReason::InvalidQuantity:
            return "INVALID_QUANTITY";
        case RejectReason::InvalidOrderType:
            return "INVALID_ORDER_TYPE";
        case RejectReason::SymbolNotAllowed:
            return "SYMBOL_NOT_ALLOWED";
        case RejectReason::MaxOrderQuantityExceeded:
            return "MAX_ORDER_QUANTITY_EXCEEDED";
        case RejectReason::MaxOrderNotionalExceeded:
            return "MAX_ORDER_NOTIONAL_EXCEEDED";
        case RejectReason::MaxOpenOrdersExceeded:
            return "MAX_OPEN_ORDERS_EXCEEDED";
        case RejectReason::MaxGrossExposureExceeded:
            return "MAX_GROSS_EXPOSURE_EXCEEDED";
        case RejectReason::InvalidTickSize:
            return "INVALID_TICK_SIZE";
        case RejectReason::InvalidLotSize:
            return "INVALID_LOT_SIZE";
        case RejectReason::PostOnlyWouldCross:
            return "POST_ONLY_WOULD_CROSS";
        case RejectReason::SymbolHalted:
            return "SYMBOL_HALTED";
        case RejectReason::ParticipantBlocked:
            return "PARTICIPANT_BLOCKED";
    }
    return "UNKNOWN";
}

const char* to_string(OrderStatus status) {
    switch (status) {
        case OrderStatus::New:
            return "NEW";
        case OrderStatus::PartiallyFilled:
            return "PARTIALLY_FILLED";
        case OrderStatus::Filled:
            return "FILLED";
        case OrderStatus::Canceled:
            return "CANCELED";
        case OrderStatus::Replaced:
            return "REPLACED";
        case OrderStatus::Expired:
            return "EXPIRED";
        case OrderStatus::Rejected:
            return "REJECTED";
    }
    return "UNKNOWN";
}

std::uint64_t total_filled_quantity(const std::vector<Trade>& trades) {
    std::uint64_t total = 0;
    for (const auto& trade : trades) {
        total += trade.quantity;
    }
    return total;
}

MatchingEngine::MatchingEngine(RiskLimits risk_limits) : risk_limits_(std::move(risk_limits)) {}

std::vector<Trade> MatchingEngine::submit(const Order& order) {
    return submit_checked(order).trades;
}

bool MatchingEngine::cancel(const std::string& symbol, std::uint64_t order_id) {
    return cancel_checked(symbol, order_id).accepted;
}

ReplaceResult MatchingEngine::replace(
    const std::string& symbol,
    std::uint64_t order_id,
    std::int64_t new_price,
    std::uint64_t new_quantity,
    std::uint64_t timestamp
) {
    const auto result = replace_checked(symbol, order_id, new_price, new_quantity, timestamp);
    return ReplaceResult{.accepted = result.accepted, .trades = result.trades};
}

CommandResult MatchingEngine::submit_checked(const Order& order) {
    auto reject = [&](RejectReason reason) {
        record_rejected_order(order);
        return CommandResult{.accepted = false, .reason = reason, .status = OrderStatus::Rejected, .trades = {}};
    };

    if (order.symbol.empty()) {
        return reject(RejectReason::EmptySymbol);
    }
    if (order.quantity == 0) {
        return reject(RejectReason::InvalidQuantity);
    }
    if (known_order(order.id)) {
        return CommandResult{.accepted = false, .reason = RejectReason::DuplicateOrderId, .status = OrderStatus::Rejected, .trades = {}};
    }
    if (order.type == OrderType::Limit && order.price <= 0) {
        return reject(RejectReason::InvalidPrice);
    }
    if (order.type == OrderType::Market && order.price != 0) {
        return reject(RejectReason::InvalidPrice);
    }
    if (const auto risk_reject = validate_risk(order); risk_reject != RejectReason::None) {
        return reject(risk_reject);
    }
    if (order.post_only && would_cross(order)) {
        return reject(RejectReason::PostOnlyWouldCross);
    }

    record_new_order(order);

    auto& book_ref = books_[order.symbol];
    const auto trades = book_ref.add_order(order);
    apply_trade_to_states(trades);
    mark_order_known(order, trades);
    forget_filled_orders(trades);

    const auto state = order_states_.find(order.id);
    const std::uint64_t filled_quantity = state == order_states_.end() ? 0 : state->second.filled_quantity;
    const std::uint64_t remaining_quantity = book_ref.has_order(order.id) ? order.quantity - filled_quantity : 0;

    OrderStatus status = OrderStatus::New;
    if (book_ref.has_order(order.id)) {
        status = filled_quantity > 0 ? OrderStatus::PartiallyFilled : OrderStatus::New;
    } else if (filled_quantity == order.quantity) {
        status = OrderStatus::Filled;
    } else {
        status = OrderStatus::Expired;
    }

    update_order_state(order.id, status, remaining_quantity, order.timestamp);
    return CommandResult{.accepted = true, .reason = RejectReason::None, .status = status, .trades = trades};
}

CommandResult MatchingEngine::cancel_checked(const std::string& symbol, std::uint64_t order_id, std::uint64_t timestamp) {
    auto owner = order_owner_.find(order_id);
    if (owner == order_owner_.end() || owner->second != symbol) {
        return CommandResult{.accepted = false, .reason = RejectReason::UnknownOrderId, .status = OrderStatus::Rejected, .trades = {}};
    }

    auto book_it = books_.find(symbol);
    if (book_it == books_.end() || !book_it->second.cancel_order(order_id)) {
        return CommandResult{.accepted = false, .reason = RejectReason::UnknownOrderId, .status = OrderStatus::Rejected, .trades = {}};
    }

    const auto state = order_states_.find(order_id);
    const std::uint64_t updated_at = timestamp == 0 && state != order_states_.end() ? state->second.updated_timestamp : timestamp;
    update_order_state(order_id, OrderStatus::Canceled, 0, updated_at);
    forget_order(order_id);
    return CommandResult{.accepted = true, .reason = RejectReason::None, .status = OrderStatus::Canceled, .trades = {}};
}

std::uint64_t MatchingEngine::cancel_all_for_participant(const std::string& participant_id, std::uint64_t timestamp) {
    std::vector<std::pair<std::string, std::uint64_t>> cancel_targets;
    for (const auto& [order_id, state] : order_states_) {
        if (state.participant_id == participant_id && is_active_resting_state(state)) {
            cancel_targets.push_back({state.symbol, order_id});
        }
    }

    std::uint64_t canceled = 0;
    for (const auto& [symbol, order_id] : cancel_targets) {
        const auto result = cancel_checked(symbol, order_id, timestamp);
        if (result.accepted) {
            ++canceled;
        }
    }
    return canceled;
}

CommandResult MatchingEngine::replace_checked(
    const std::string& symbol,
    std::uint64_t order_id,
    std::int64_t new_price,
    std::uint64_t new_quantity,
    std::uint64_t timestamp
) {
    if (new_quantity == 0) {
        return CommandResult{.accepted = false, .reason = RejectReason::InvalidQuantity, .status = OrderStatus::Rejected, .trades = {}};
    }
    if (new_price <= 0) {
        return CommandResult{.accepted = false, .reason = RejectReason::InvalidPrice, .status = OrderStatus::Rejected, .trades = {}};
    }

    auto owner = order_owner_.find(order_id);
    if (owner == order_owner_.end() || owner->second != symbol) {
        return CommandResult{.accepted = false, .reason = RejectReason::UnknownOrderId, .status = OrderStatus::Rejected, .trades = {}};
    }

    auto book_it = books_.find(symbol);
    if (book_it == books_.end()) {
        return CommandResult{.accepted = false, .reason = RejectReason::UnknownOrderId, .status = OrderStatus::Rejected, .trades = {}};
    }

    const auto existing_state = order_states_.find(order_id);
    const Order replacement_order{
        .id = order_id,
        .symbol = symbol,
        .side = existing_state == order_states_.end() ? Side::Buy : existing_state->second.side,
        .type = OrderType::Limit,
        .price = new_price,
        .quantity = new_quantity,
        .timestamp = timestamp,
        .time_in_force = TimeInForce::Gtc,
        .participant_id = existing_state == order_states_.end() ? "" : existing_state->second.participant_id,
    };
    if (const auto risk_reject = validate_risk(replacement_order, order_id); risk_reject != RejectReason::None) {
        return CommandResult{.accepted = false, .reason = risk_reject, .status = OrderStatus::Rejected, .trades = {}};
    }
    if (replacement_order.post_only && would_cross(replacement_order)) {
        return CommandResult{.accepted = false, .reason = RejectReason::PostOnlyWouldCross, .status = OrderStatus::Rejected, .trades = {}};
    }

    const auto result = book_it->second.replace_order(order_id, new_price, new_quantity, timestamp);
    if (!result.accepted) {
        return CommandResult{.accepted = false, .reason = RejectReason::UnknownOrderId, .status = OrderStatus::Rejected, .trades = {}};
    }

    apply_trade_to_states(result.trades);

    if (!book_it->second.has_order(order_id)) {
        forget_order(order_id);
    }
    forget_filled_orders(result.trades);
    if (book_it->second.has_order(order_id)) {
        order_owner_[order_id] = symbol;
    }

    const auto state = order_states_.find(order_id);
    const std::uint64_t total_filled = state == order_states_.end() ? 0 : state->second.filled_quantity;
    const std::uint64_t replace_filled = total_filled_quantity(result.trades);
    const std::uint64_t remaining_quantity = book_it->second.has_order(order_id) ? new_quantity - replace_filled : 0;

    OrderStatus status = OrderStatus::Replaced;
    if (book_it->second.has_order(order_id)) {
        status = replace_filled > 0 ? OrderStatus::PartiallyFilled : OrderStatus::Replaced;
    } else if (replace_filled == new_quantity) {
        status = OrderStatus::Filled;
    } else if (replace_filled > 0) {
        status = OrderStatus::PartiallyFilled;
    }

    auto state_it = order_states_.find(order_id);
    if (state_it != order_states_.end()) {
        state_it->second.price = new_price;
        state_it->second.original_quantity = total_filled + remaining_quantity;
    }
    update_order_state(order_id, status, remaining_quantity, timestamp);

    return CommandResult{.accepted = true, .reason = RejectReason::None, .status = status, .trades = result.trades};
}

const OrderBook* MatchingEngine::book(const std::string& symbol) const {
    auto it = books_.find(symbol);
    if (it == books_.end()) {
        return nullptr;
    }
    return &it->second;
}

std::optional<OrderState> MatchingEngine::order_state(std::uint64_t order_id) const {
    auto it = order_states_.find(order_id);
    if (it == order_states_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<Order> MatchingEngine::resting_orders() const {
    std::vector<Order> orders;

    for (const auto& [symbol, book_ref] : books_) {
        (void)symbol;
        const auto book_orders = book_ref.resting_orders();
        orders.insert(orders.end(), book_orders.begin(), book_orders.end());
    }

    return orders;
}

std::vector<std::string> MatchingEngine::symbols() const {
    std::vector<std::string> result;
    result.reserve(books_.size());
    for (const auto& [symbol, book_ref] : books_) {
        (void)book_ref;
        result.push_back(symbol);
    }
    std::sort(result.begin(), result.end());
    return result;
}


bool MatchingEngine::can_rest(const Order& order) {
    return order.type == OrderType::Limit && order.time_in_force == TimeInForce::Gtc;
}

bool MatchingEngine::would_cross(const Order& order) const {
    if (order.type != OrderType::Limit) {
        return false;
    }

    const auto* book_ptr = book(order.symbol);
    if (book_ptr == nullptr) {
        return false;
    }

    if (order.side == Side::Buy) {
        const auto ask = book_ptr->best_ask();
        return ask && order.price >= *ask;
    }

    const auto bid = book_ptr->best_bid();
    return bid && order.price <= *bid;
}

bool MatchingEngine::is_active_resting_state(const OrderState& state) {
    return state.remaining_quantity > 0 &&
           (state.status == OrderStatus::New ||
            state.status == OrderStatus::PartiallyFilled ||
            state.status == OrderStatus::Replaced);
}

std::uint64_t MatchingEngine::capped_notional(std::int64_t price, std::uint64_t quantity) {
    if (price <= 0 || quantity == 0) {
        return 0;
    }

    const auto unsigned_price = static_cast<std::uint64_t>(price);
    const auto max = std::numeric_limits<std::uint64_t>::max();
    if (unsigned_price > max / quantity) {
        return max;
    }
    return unsigned_price * quantity;
}

std::uint64_t MatchingEngine::active_open_orders(
    const std::string& participant_id,
    std::optional<std::uint64_t> excluding_order_id
) const {
    std::uint64_t count = 0;
    for (const auto& [order_id, state] : order_states_) {
        if (excluding_order_id && order_id == *excluding_order_id) {
            continue;
        }
        if (state.participant_id == participant_id && is_active_resting_state(state)) {
            ++count;
        }
    }
    return count;
}

std::uint64_t MatchingEngine::gross_exposure(
    const std::string& participant_id,
    std::optional<std::uint64_t> excluding_order_id
) const {
    std::uint64_t exposure = 0;
    const auto max = std::numeric_limits<std::uint64_t>::max();
    for (const auto& [order_id, state] : order_states_) {
        if (excluding_order_id && order_id == *excluding_order_id) {
            continue;
        }
        if (state.participant_id != participant_id || !is_active_resting_state(state) || state.price <= 0) {
            continue;
        }

        const auto notional = capped_notional(state.price, state.remaining_quantity);
        exposure = max - exposure < notional ? max : exposure + notional;
    }
    return exposure;
}

RejectReason MatchingEngine::validate_risk(const Order& order, std::optional<std::uint64_t> replacing_order_id) const {
    if (!risk_limits_.allowed_symbols.empty() && !risk_limits_.allowed_symbols.contains(order.symbol)) {
        return RejectReason::SymbolNotAllowed;
    }

    if (risk_limits_.halted_symbols.contains(order.symbol)) {
        return RejectReason::SymbolHalted;
    }

    if (!order.participant_id.empty() && risk_limits_.blocked_participants.contains(order.participant_id)) {
        return RejectReason::ParticipantBlocked;
    }

    if (risk_limits_.tick_size > 0 && order.type == OrderType::Limit && order.price % risk_limits_.tick_size != 0) {
        return RejectReason::InvalidTickSize;
    }

    if (risk_limits_.lot_size > 0 && order.quantity % risk_limits_.lot_size != 0) {
        return RejectReason::InvalidLotSize;
    }

    if (risk_limits_.max_order_quantity > 0 && order.quantity > risk_limits_.max_order_quantity) {
        return RejectReason::MaxOrderQuantityExceeded;
    }

    const auto incoming_notional = order.type == OrderType::Limit ? capped_notional(order.price, order.quantity) : 0;
    if (risk_limits_.max_order_notional > 0 && incoming_notional > risk_limits_.max_order_notional) {
        return RejectReason::MaxOrderNotionalExceeded;
    }

    if (!can_rest(order)) {
        return RejectReason::None;
    }

    if (risk_limits_.max_open_orders_per_participant > 0 &&
        active_open_orders(order.participant_id, replacing_order_id) + 1 > risk_limits_.max_open_orders_per_participant) {
        return RejectReason::MaxOpenOrdersExceeded;
    }

    if (risk_limits_.max_gross_exposure_per_participant > 0) {
        const auto current = gross_exposure(order.participant_id, replacing_order_id);
        const auto max = std::numeric_limits<std::uint64_t>::max();
        const auto after = max - current < incoming_notional ? max : current + incoming_notional;
        if (after > risk_limits_.max_gross_exposure_per_participant) {
            return RejectReason::MaxGrossExposureExceeded;
        }
    }

    return RejectReason::None;
}

bool MatchingEngine::known_order(std::uint64_t order_id) const {
    return order_states_.contains(order_id);
}

void MatchingEngine::record_rejected_order(const Order& order) {
    if (order_states_.contains(order.id)) {
        return;
    }

    order_states_[order.id] = OrderState{
        .order_id = order.id,
        .symbol = order.symbol,
        .side = order.side,
        .type = order.type,
        .price = order.price,
        .original_quantity = order.quantity,
        .filled_quantity = 0,
        .remaining_quantity = 0,
        .created_timestamp = order.timestamp,
        .updated_timestamp = order.timestamp,
        .status = OrderStatus::Rejected,
        .participant_id = order.participant_id,
    };
}

void MatchingEngine::record_new_order(const Order& order) {
    order_states_[order.id] = OrderState{
        .order_id = order.id,
        .symbol = order.symbol,
        .side = order.side,
        .type = order.type,
        .price = order.price,
        .original_quantity = order.quantity,
        .filled_quantity = 0,
        .remaining_quantity = order.quantity,
        .created_timestamp = order.timestamp,
        .updated_timestamp = order.timestamp,
        .status = OrderStatus::New,
        .participant_id = order.participant_id,
    };
}

void MatchingEngine::update_order_state(
    std::uint64_t order_id,
    OrderStatus status,
    std::uint64_t remaining_quantity,
    std::uint64_t timestamp
) {
    auto it = order_states_.find(order_id);
    if (it == order_states_.end()) {
        return;
    }

    it->second.status = status;
    it->second.remaining_quantity = remaining_quantity;
    it->second.updated_timestamp = timestamp;
}

void MatchingEngine::apply_trade_to_states(const std::vector<Trade>& trades) {
    for (const auto& trade : trades) {
        auto apply_fill = [&](std::uint64_t order_id) {
            auto it = order_states_.find(order_id);
            if (it == order_states_.end()) {
                return;
            }

            it->second.filled_quantity += trade.quantity;
            it->second.remaining_quantity = it->second.remaining_quantity > trade.quantity
                ? it->second.remaining_quantity - trade.quantity
                : 0;
            it->second.updated_timestamp = trade.timestamp;
            it->second.status = it->second.remaining_quantity == 0
                ? OrderStatus::Filled
                : OrderStatus::PartiallyFilled;
        };

        apply_fill(trade.buy_order_id);
        apply_fill(trade.sell_order_id);
    }
}

void MatchingEngine::mark_order_known(const Order& order, const std::vector<Trade>& /*trades*/) {
    const auto* book_ptr = book(order.symbol);
    if (book_ptr != nullptr && book_ptr->has_order(order.id)) {
        order_owner_[order.id] = order.symbol;
    }
}

void MatchingEngine::forget_order(std::uint64_t order_id) {
    order_owner_.erase(order_id);
}

void MatchingEngine::forget_filled_orders(const std::vector<Trade>& trades) {
    for (const auto& trade : trades) {
        auto buy_owner = order_owner_.find(trade.buy_order_id);
        if (buy_owner != order_owner_.end()) {
            const auto* buy_book = book(buy_owner->second);
            if (buy_book == nullptr || !buy_book->has_order(trade.buy_order_id)) {
                order_owner_.erase(buy_owner);
            }
        }

        auto sell_owner = order_owner_.find(trade.sell_order_id);
        if (sell_owner != order_owner_.end()) {
            const auto* sell_book = book(sell_owner->second);
            if (sell_book == nullptr || !sell_book->has_order(trade.sell_order_id)) {
                order_owner_.erase(sell_owner);
            }
        }
    }
}

}  // namespace lob
