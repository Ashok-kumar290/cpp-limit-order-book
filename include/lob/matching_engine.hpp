#pragma once

#include "lob/order.hpp"
#include "lob/order_book.hpp"
#include "lob/trade.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lob {

enum class RejectReason {
    None,
    EmptySymbol,
    DuplicateOrderId,
    UnknownOrderId,
    InvalidPrice,
    InvalidQuantity,
    InvalidOrderType,
    SymbolNotAllowed,
    MaxOrderQuantityExceeded,
    MaxOrderNotionalExceeded,
    MaxOpenOrdersExceeded,
    MaxGrossExposureExceeded,
    InvalidTickSize,
    InvalidLotSize,
    PostOnlyWouldCross,
    SymbolHalted,
    ParticipantBlocked,
};

enum class OrderStatus {
    New,
    PartiallyFilled,
    Filled,
    Canceled,
    Replaced,
    Expired,
    Rejected,
};

struct CommandResult {
    bool accepted{};
    RejectReason reason{RejectReason::None};
    OrderStatus status{OrderStatus::Rejected};
    std::vector<Trade> trades;
};

struct RiskLimits {
    std::uint64_t max_order_quantity{};
    std::uint64_t max_order_notional{};
    std::uint64_t max_open_orders_per_participant{};
    std::uint64_t max_gross_exposure_per_participant{};
    std::int64_t tick_size{};
    std::uint64_t lot_size{};
    std::unordered_set<std::string> allowed_symbols;
    std::unordered_set<std::string> halted_symbols;
    std::unordered_set<std::string> blocked_participants;
};

struct OrderState {
    std::uint64_t order_id{};
    std::string symbol;
    Side side{};
    OrderType type{};
    std::int64_t price{};
    std::uint64_t original_quantity{};
    std::uint64_t filled_quantity{};
    std::uint64_t remaining_quantity{};
    std::uint64_t created_timestamp{};
    std::uint64_t updated_timestamp{};
    OrderStatus status{OrderStatus::New};
    std::string participant_id;
};

const char* to_string(RejectReason reason);
const char* to_string(OrderStatus status);

class MatchingEngine {
public:
    MatchingEngine() = default;
    explicit MatchingEngine(RiskLimits risk_limits);

    std::vector<Trade> submit(const Order& order);
    bool cancel(const std::string& symbol, std::uint64_t order_id);
    ReplaceResult replace(const std::string& symbol, std::uint64_t order_id, std::int64_t new_price, std::uint64_t new_quantity, std::uint64_t timestamp);

    CommandResult submit_checked(const Order& order);
    CommandResult cancel_checked(const std::string& symbol, std::uint64_t order_id, std::uint64_t timestamp = 0);
    CommandResult replace_checked(const std::string& symbol, std::uint64_t order_id, std::int64_t new_price, std::uint64_t new_quantity, std::uint64_t timestamp);
    std::uint64_t cancel_all_for_participant(const std::string& participant_id, std::uint64_t timestamp = 0);

    const OrderBook* book(const std::string& symbol) const;
    std::optional<OrderState> order_state(std::uint64_t order_id) const;
    std::vector<Order> resting_orders() const;
    std::vector<std::string> symbols() const;

private:
    bool known_order(std::uint64_t order_id) const;
    RejectReason validate_risk(const Order& order, std::optional<std::uint64_t> replacing_order_id = std::nullopt) const;
    std::uint64_t active_open_orders(const std::string& participant_id, std::optional<std::uint64_t> excluding_order_id = std::nullopt) const;
    std::uint64_t gross_exposure(const std::string& participant_id, std::optional<std::uint64_t> excluding_order_id = std::nullopt) const;
    static std::uint64_t capped_notional(std::int64_t price, std::uint64_t quantity);
    static bool is_active_resting_state(const OrderState& state);
    bool would_cross(const Order& order) const;
    static bool can_rest(const Order& order);
    void record_rejected_order(const Order& order);
    void record_new_order(const Order& order);
    void update_order_state(std::uint64_t order_id, OrderStatus status, std::uint64_t remaining_quantity, std::uint64_t timestamp);
    void apply_trade_to_states(const std::vector<Trade>& trades);
    void mark_order_known(const Order& order, const std::vector<Trade>& trades);
    void forget_order(std::uint64_t order_id);
    void forget_filled_orders(const std::vector<Trade>& trades);

    RiskLimits risk_limits_;
    std::unordered_map<std::string, OrderBook> books_;
    std::unordered_map<std::uint64_t, std::string> order_owner_;
    std::unordered_map<std::uint64_t, OrderState> order_states_;
};

}  // namespace lob
