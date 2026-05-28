#pragma once

#include <cstdint>
#include <string>

namespace lob {

struct Trade {
    std::string symbol;
    std::uint64_t buy_order_id{};
    std::uint64_t sell_order_id{};
    std::int64_t price{};
    std::uint64_t quantity{};
    std::uint64_t timestamp{};
};

}  // namespace lob
