#pragma once

#include <cstdint>
#include <string>

namespace lob {

enum class Side { Buy, Sell };
enum class OrderType { Limit, Market };
enum class TimeInForce { Gtc, Ioc, Fok };
enum class SelfTradePrevention { None, CancelNewest };

struct Order {
    std::uint64_t id{};
    std::string symbol;
    Side side{};
    OrderType type{};
    std::int64_t price{};
    std::uint64_t quantity{};
    std::uint64_t timestamp{};
    TimeInForce time_in_force{TimeInForce::Gtc};
    std::string participant_id;
    SelfTradePrevention self_trade_prevention{SelfTradePrevention::CancelNewest};
    bool post_only{};
};

}  // namespace lob
