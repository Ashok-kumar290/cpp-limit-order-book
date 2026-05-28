#include "lob/matching_engine.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

std::vector<std::string> split_csv_line(const std::string& line) {
    std::vector<std::string> fields;
    std::stringstream stream(line);
    std::string field;
    while (std::getline(stream, field, ',')) {
        fields.push_back(field);
    }
    return fields;
}

template <typename T>
std::optional<T> parse_number(std::string_view value) {
    T parsed{};
    const auto* begin = value.data();
    const auto* end = value.data() + value.size();
    const auto result = std::from_chars(begin, end, parsed);
    if (result.ec != std::errc{} || result.ptr != end) {
        return std::nullopt;
    }
    return parsed;
}

std::optional<lob::Side> parse_side(const std::string& value) {
    if (value == "BUY") {
        return lob::Side::Buy;
    }
    if (value == "SELL") {
        return lob::Side::Sell;
    }
    return std::nullopt;
}

std::optional<lob::OrderType> parse_type(const std::string& value) {
    if (value == "LIMIT") {
        return lob::OrderType::Limit;
    }
    if (value == "MARKET") {
        return lob::OrderType::Market;
    }
    return std::nullopt;
}

std::optional<lob::TimeInForce> parse_time_in_force(const std::string& value) {
    if (value.empty() || value == "GTC") {
        return lob::TimeInForce::Gtc;
    }
    if (value == "IOC") {
        return lob::TimeInForce::Ioc;
    }
    if (value == "FOK") {
        return lob::TimeInForce::Fok;
    }
    return std::nullopt;
}

bool parse_post_only(const std::string& value) {
    return value == "POST_ONLY" || value == "PO" || value == "1" || value == "TRUE";
}

void print_usage(const char* program) {
    std::cerr << "Usage:\n"
              << "  " << program << " replay <orders.csv>\n"
              << "  " << program << " replay-events <orders.csv>\n"
              << "  " << program << " risk-demo <orders.csv>\n"
              << "  " << program << " market-data <orders.csv>\n"
              << "  " << program << " event-journal <orders.csv> <journal.csv>\n"
              << "  " << program << " audit-log <orders.csv> <output.csv>\n"
              << "  " << program << " save-snapshot <orders.csv> <snapshot.csv>\n"
              << "  " << program << " load-snapshot <snapshot.csv> <symbol>\n"
              << "  " << program << " order-state <orders.csv> <order-id>\n"
              << "  " << program << " snapshot <orders.csv> <symbol>\n"
              << "  " << program << " book-summary <orders.csv>\n"
              << "  " << program << " kill-participant <orders.csv> <participant> <timestamp>\n"
              << "  " << program << " depth <orders.csv> <symbol> <levels>\n"
              << "  " << program << " bench <order-count>\n"
              << "  " << program << " bench-report <order-count> <runs> <output.csv>\n";
}

void print_trade_header() {
    std::cout << "timestamp,symbol,buy_order_id,sell_order_id,price,quantity\n";
}

void print_trade(const lob::Trade& trade) {
    std::cout << trade.timestamp << ','
              << trade.symbol << ','
              << trade.buy_order_id << ','
              << trade.sell_order_id << ','
              << trade.price << ','
              << trade.quantity << '\n';
}

bool apply_order_line(
    lob::MatchingEngine& engine,
    const std::string& line,
    std::uint64_t line_number,
    bool print_trades,
    bool stop_on_reject = true
) {
    if (line.empty()) {
        return true;
    }

    const auto fields = split_csv_line(line);
    if (fields.size() < 8 || fields.size() > 11) {
        std::cerr << "line " << line_number << ": expected 8 to 11 columns\n";
        return false;
    }

    const auto timestamp = parse_number<std::uint64_t>(fields[1]);
    const auto order_id = parse_number<std::uint64_t>(fields[2]);
    if (!timestamp || !order_id) {
        std::cerr << "line " << line_number << ": invalid timestamp or order id\n";
        return false;
    }

    const std::string& action = fields[0];
    const std::string& symbol = fields[3];

    if (action == "CANCEL") {
        const auto result = engine.cancel_checked(symbol, *order_id, *timestamp);
        if (!result.accepted) {
            if (stop_on_reject) {
                std::cerr << "line " << line_number << ": cancel rejected: " << lob::to_string(result.reason) << '\n';
                return false;
            }
            return true;
        }
        return true;
    }

    if (action == "REPLACE") {
        const auto price = parse_number<std::int64_t>(fields[6]);
        const auto quantity = parse_number<std::uint64_t>(fields[7]);
        if (!price || !quantity) {
            std::cerr << "line " << line_number << ": invalid replace fields\n";
            return false;
        }

        const auto result = engine.replace_checked(symbol, *order_id, *price, *quantity, *timestamp);
        if (!result.accepted) {
            if (stop_on_reject) {
                std::cerr << "line " << line_number << ": replace rejected: " << lob::to_string(result.reason) << '\n';
                return false;
            }
            return true;
        }

        for (const auto& trade : result.trades) {
            if (print_trades) {
                print_trade(trade);
            }
        }
        return true;
    }

    if (action != "ADD") {
        std::cerr << "line " << line_number << ": unknown action " << action << '\n';
        return false;
    }

    const auto side = parse_side(fields[4]);
    const auto type = parse_type(fields[5]);
    const auto price = parse_number<std::int64_t>(fields[6]);
    const auto quantity = parse_number<std::uint64_t>(fields[7]);
    const auto time_in_force = parse_time_in_force(fields.size() >= 9 ? fields[8] : "GTC");
    const std::string participant_id = fields.size() >= 10 ? fields[9] : "";
    const bool post_only = fields.size() >= 11 && parse_post_only(fields[10]);
    if (!side || !type || !price || !quantity || !time_in_force) {
        std::cerr << "line " << line_number << ": invalid order fields\n";
        return false;
    }

    lob::Order order{
        .id = *order_id,
        .symbol = symbol,
        .side = *side,
        .type = *type,
        .price = *price,
        .quantity = *quantity,
        .timestamp = *timestamp,
        .time_in_force = *time_in_force,
        .participant_id = participant_id,
        .post_only = post_only,
    };

    const auto result = engine.submit_checked(order);
    if (!result.accepted) {
        if (stop_on_reject) {
            std::cerr << "line " << line_number << ": add rejected: " << lob::to_string(result.reason) << '\n';
            return false;
        }
        return true;
    }

    for (const auto& trade : result.trades) {
        if (print_trades) {
            print_trade(trade);
        }
    }

    return true;
}


void print_event_header() {
    std::cout << "timestamp,event,order_id,symbol,status,reason,trade_price,trade_quantity,contra_order_id\n";
}

void print_command_event(
    std::uint64_t timestamp,
    const char* event,
    std::uint64_t order_id,
    const std::string& symbol,
    const char* status,
    lob::RejectReason reason
) {
    std::cout << timestamp << ','
              << event << ','
              << order_id << ','
              << symbol << ','
              << status << ','
              << lob::to_string(reason) << ",,,\n";
}

void print_command_event(
    std::uint64_t timestamp,
    const char* event,
    std::uint64_t order_id,
    const std::string& symbol,
    lob::OrderStatus status,
    lob::RejectReason reason
) {
    print_command_event(timestamp, event, order_id, symbol, lob::to_string(status), reason);
}

void print_fill_event(std::uint64_t timestamp, std::uint64_t order_id, const lob::Trade& trade) {
    const bool order_is_buy = trade.buy_order_id == order_id;
    const auto contra_order_id = order_is_buy ? trade.sell_order_id : trade.buy_order_id;
    std::cout << timestamp << ",FILL,"
              << order_id << ','
              << trade.symbol << ",FILLED,NONE,"
              << trade.price << ','
              << trade.quantity << ','
              << contra_order_id << '\n';
}

bool apply_event_line(
    lob::MatchingEngine& engine,
    const std::string& line,
    std::uint64_t line_number
) {
    if (line.empty()) {
        return true;
    }

    const auto fields = split_csv_line(line);
    if (fields.size() < 8 || fields.size() > 11) {
        std::cerr << "line " << line_number << ": expected 8 to 11 columns\n";
        return false;
    }

    const auto timestamp = parse_number<std::uint64_t>(fields[1]);
    const auto order_id = parse_number<std::uint64_t>(fields[2]);
    if (!timestamp || !order_id) {
        std::cerr << "line " << line_number << ": invalid timestamp or order id\n";
        return false;
    }

    const std::string& action = fields[0];
    const std::string& symbol = fields[3];

    if (action == "CANCEL") {
        const auto result = engine.cancel_checked(symbol, *order_id, *timestamp);
        print_command_event(*timestamp, "CANCEL", *order_id, symbol, result.status, result.reason);
        return true;
    }

    if (action == "REPLACE") {
        const auto price = parse_number<std::int64_t>(fields[6]);
        const auto quantity = parse_number<std::uint64_t>(fields[7]);
        if (!price || !quantity) {
            std::cerr << "line " << line_number << ": invalid replace fields\n";
            return false;
        }

        const auto result = engine.replace_checked(symbol, *order_id, *price, *quantity, *timestamp);
        print_command_event(*timestamp, "REPLACE", *order_id, symbol, result.status, result.reason);
        for (const auto& trade : result.trades) {
            print_fill_event(*timestamp, *order_id, trade);
        }
        return true;
    }

    if (action != "ADD") {
        std::cerr << "line " << line_number << ": unknown action " << action << '\n';
        return false;
    }

    const auto side = parse_side(fields[4]);
    const auto type = parse_type(fields[5]);
    const auto price = parse_number<std::int64_t>(fields[6]);
    const auto quantity = parse_number<std::uint64_t>(fields[7]);
    const auto time_in_force = parse_time_in_force(fields.size() >= 9 ? fields[8] : "GTC");
    const std::string participant_id = fields.size() >= 10 ? fields[9] : "";
    const bool post_only = fields.size() >= 11 && parse_post_only(fields[10]);
    if (!side || !type || !price || !quantity || !time_in_force) {
        std::cerr << "line " << line_number << ": invalid order fields\n";
        return false;
    }

    const lob::Order order{
        .id = *order_id,
        .symbol = symbol,
        .side = *side,
        .type = *type,
        .price = *price,
        .quantity = *quantity,
        .timestamp = *timestamp,
        .time_in_force = *time_in_force,
        .participant_id = participant_id,
        .post_only = post_only,
    };

    const auto result = engine.submit_checked(order);
    if (!result.accepted) {
        print_command_event(*timestamp, "ADD", *order_id, symbol, result.status, result.reason);
        return true;
    }

    print_command_event(*timestamp, "ADD", *order_id, symbol, lob::OrderStatus::New, result.reason);
    for (const auto& trade : result.trades) {
        print_fill_event(*timestamp, *order_id, trade);
    }

    if (result.status == lob::OrderStatus::Expired) {
        print_command_event(*timestamp, "EXPIRED", *order_id, symbol, result.status, lob::RejectReason::None);
    }

    return true;
}

const char* to_string(lob::Side side);
const char* to_string(lob::OrderType type);
const char* to_string(lob::TimeInForce time_in_force);

void print_audit_header(std::ostream& output) {
    output << "seq,timestamp,event,order_id,symbol,participant,status,reason,side,type,price,original_quantity,filled_quantity,remaining_quantity,trade_price,trade_quantity,contra_order_id\n";
}

void print_audit_row(
    std::ostream& output,
    std::uint64_t sequence,
    std::uint64_t timestamp,
    const char* event,
    std::uint64_t order_id,
    const std::string& symbol,
    const std::optional<lob::OrderState>& state,
    lob::OrderStatus status,
    lob::RejectReason reason,
    std::optional<std::int64_t> trade_price = std::nullopt,
    std::optional<std::uint64_t> trade_quantity = std::nullopt,
    std::optional<std::uint64_t> contra_order_id = std::nullopt
) {
    output << sequence << ','
           << timestamp << ','
           << event << ','
           << order_id << ','
           << symbol << ',';

    if (state) {
        output << state->participant_id << ','
               << lob::to_string(status) << ','
               << lob::to_string(reason) << ','
               << to_string(state->side) << ','
               << to_string(state->type) << ','
               << state->price << ','
               << state->original_quantity << ','
               << state->filled_quantity << ','
               << state->remaining_quantity << ',';
    } else {
        output << ','
               << lob::to_string(status) << ','
               << lob::to_string(reason) << ",,,,,,";
    }

    if (trade_price) {
        output << *trade_price;
    }
    output << ',';
    if (trade_quantity) {
        output << *trade_quantity;
    }
    output << ',';
    if (contra_order_id) {
        output << *contra_order_id;
    }
    output << '\n';
}

void print_audit_fills(
    std::ostream& output,
    lob::MatchingEngine& engine,
    std::uint64_t& sequence,
    std::uint64_t timestamp,
    std::uint64_t order_id,
    const std::vector<lob::Trade>& trades
) {
    for (const auto& trade : trades) {
        const bool order_is_buy = trade.buy_order_id == order_id;
        const auto contra_order_id = order_is_buy ? trade.sell_order_id : trade.buy_order_id;
        print_audit_row(
            output,
            ++sequence,
            timestamp,
            "FILL",
            order_id,
            trade.symbol,
            engine.order_state(order_id),
            lob::OrderStatus::Filled,
            lob::RejectReason::None,
            trade.price,
            trade.quantity,
            contra_order_id
        );
    }
}

bool apply_audit_line(
    lob::MatchingEngine& engine,
    std::ostream& output,
    std::uint64_t& sequence,
    const std::string& line,
    std::uint64_t line_number
) {
    if (line.empty()) {
        return true;
    }

    const auto fields = split_csv_line(line);
    if (fields.size() < 8 || fields.size() > 11) {
        std::cerr << "line " << line_number << ": expected 8 to 11 columns\n";
        return false;
    }

    const auto timestamp = parse_number<std::uint64_t>(fields[1]);
    const auto order_id = parse_number<std::uint64_t>(fields[2]);
    if (!timestamp || !order_id) {
        std::cerr << "line " << line_number << ": invalid timestamp or order id\n";
        return false;
    }

    const std::string& action = fields[0];
    const std::string& symbol = fields[3];

    if (action == "CANCEL") {
        const auto result = engine.cancel_checked(symbol, *order_id, *timestamp);
        print_audit_row(output, ++sequence, *timestamp, "CANCEL", *order_id, symbol, engine.order_state(*order_id), result.status, result.reason);
        return true;
    }

    if (action == "REPLACE") {
        const auto price = parse_number<std::int64_t>(fields[6]);
        const auto quantity = parse_number<std::uint64_t>(fields[7]);
        if (!price || !quantity) {
            std::cerr << "line " << line_number << ": invalid replace fields\n";
            return false;
        }

        const auto result = engine.replace_checked(symbol, *order_id, *price, *quantity, *timestamp);
        print_audit_row(output, ++sequence, *timestamp, "REPLACE", *order_id, symbol, engine.order_state(*order_id), result.status, result.reason);
        print_audit_fills(output, engine, sequence, *timestamp, *order_id, result.trades);
        return true;
    }

    if (action != "ADD") {
        std::cerr << "line " << line_number << ": unknown action " << action << '\n';
        return false;
    }

    const auto side = parse_side(fields[4]);
    const auto type = parse_type(fields[5]);
    const auto price = parse_number<std::int64_t>(fields[6]);
    const auto quantity = parse_number<std::uint64_t>(fields[7]);
    const auto time_in_force = parse_time_in_force(fields.size() >= 9 ? fields[8] : "GTC");
    const std::string participant_id = fields.size() >= 10 ? fields[9] : "";
    const bool post_only = fields.size() >= 11 && parse_post_only(fields[10]);
    if (!side || !type || !price || !quantity || !time_in_force) {
        std::cerr << "line " << line_number << ": invalid order fields\n";
        return false;
    }

    const lob::Order order{
        .id = *order_id,
        .symbol = symbol,
        .side = *side,
        .type = *type,
        .price = *price,
        .quantity = *quantity,
        .timestamp = *timestamp,
        .time_in_force = *time_in_force,
        .participant_id = participant_id,
        .post_only = post_only,
    };

    const auto result = engine.submit_checked(order);
    print_audit_row(output, ++sequence, *timestamp, "ADD", *order_id, symbol, engine.order_state(*order_id), result.status, result.reason);
    print_audit_fills(output, engine, sequence, *timestamp, *order_id, result.trades);
    if (result.status == lob::OrderStatus::Expired) {
        print_audit_row(output, ++sequence, *timestamp, "EXPIRED", *order_id, symbol, engine.order_state(*order_id), result.status, lob::RejectReason::None);
    }
    return true;
}

int write_audit_log(const std::string& input_path, const std::string& output_path) {
    std::ifstream input(input_path);
    if (!input) {
        std::cerr << "failed to open " << input_path << '\n';
        return 1;
    }

    const auto parent = std::filesystem::path(output_path).parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }

    std::ofstream output(output_path, std::ios::app);
    if (!output) {
        std::cerr << "failed to open " << output_path << " for writing\n";
        return 1;
    }

    if (std::filesystem::file_size(output_path) == 0) {
        print_audit_header(output);
    }

    std::string line;
    std::uint64_t line_number = 0;
    if (!std::getline(input, line)) {
        std::cerr << "empty order file\n";
        return 1;
    }
    ++line_number;

    lob::MatchingEngine engine;
    std::uint64_t sequence = 0;
    while (std::getline(input, line)) {
        ++line_number;
        if (!apply_audit_line(engine, output, sequence, line, line_number)) {
            return 1;
        }
    }

    std::cout << "wrote " << output_path << '\n'
              << "events=" << sequence << '\n';
    return 0;
}

int replay_events(const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        std::cerr << "failed to open " << path << '\n';
        return 1;
    }

    std::string line;
    std::uint64_t line_number = 0;
    if (!std::getline(input, line)) {
        std::cerr << "empty order file\n";
        return 1;
    }
    ++line_number;

    lob::MatchingEngine engine;
    print_event_header();

    while (std::getline(input, line)) {
        ++line_number;
        if (!apply_event_line(engine, line, line_number)) {
            return 1;
        }
    }

    return 0;
}


int replay_risk_demo(const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        std::cerr << "failed to open " << path << '\n';
        return 1;
    }

    std::string line;
    std::uint64_t line_number = 0;
    if (!std::getline(input, line)) {
        std::cerr << "empty order file\n";
        return 1;
    }
    ++line_number;

    lob::RiskLimits limits{
        .max_order_quantity = 500,
        .max_order_notional = 5'000'000,
        .max_open_orders_per_participant = 2,
        .max_gross_exposure_per_participant = 6'000'000,
        .tick_size = 5,
        .lot_size = 10,
        .allowed_symbols = {"AAPL", "MSFT", "NVDA", "SPY"},
    };
    lob::MatchingEngine engine(std::move(limits));
    print_event_header();

    while (std::getline(input, line)) {
        ++line_number;
        if (!apply_event_line(engine, line, line_number)) {
            return 1;
        }
    }

    return 0;
}

bool replay_file(const std::string& path, lob::MatchingEngine& engine, bool print_trades, bool stop_on_reject = true) {
    std::ifstream input(path);
    if (!input) {
        std::cerr << "failed to open " << path << '\n';
        return false;
    }

    std::string line;
    std::uint64_t line_number = 0;

    if (!std::getline(input, line)) {
        std::cerr << "empty order file\n";
        return false;
    }
    ++line_number;

    if (print_trades) {
        print_trade_header();
    }

    while (std::getline(input, line)) {
        ++line_number;
        if (!apply_order_line(engine, line, line_number, print_trades, stop_on_reject)) {
            return false;
        }
    }

    return true;
}

int replay_orders(const std::string& path) {
    lob::MatchingEngine engine;
    return replay_file(path, engine, true) ? 0 : 1;
}

std::string optional_price(std::optional<std::int64_t> price) {
    if (!price) {
        return "";
    }
    return std::to_string(*price);
}

const char* to_string(lob::Side side) {
    switch (side) {
        case lob::Side::Buy:
            return "BUY";
        case lob::Side::Sell:
            return "SELL";
    }
    return "UNKNOWN";
}

const char* to_string(lob::OrderType type) {
    switch (type) {
        case lob::OrderType::Limit:
            return "LIMIT";
        case lob::OrderType::Market:
            return "MARKET";
    }
    return "UNKNOWN";
}


const char* to_string(lob::TimeInForce time_in_force) {
    switch (time_in_force) {
        case lob::TimeInForce::Gtc:
            return "GTC";
        case lob::TimeInForce::Ioc:
            return "IOC";
        case lob::TimeInForce::Fok:
            return "FOK";
    }
    return "UNKNOWN";
}

void print_snapshot_for_engine(const lob::MatchingEngine& engine, const std::string& symbol) {
    const auto* book = engine.book(symbol);
    std::cout << "symbol,best_bid,best_ask,spread,bid_levels,ask_levels,resting_orders\n";
    if (book == nullptr) {
        std::cout << symbol << ",,,,,,0\n";
        return;
    }

    std::cout << symbol << ','
              << optional_price(book->best_bid()) << ','
              << optional_price(book->best_ask()) << ','
              << optional_price(book->spread()) << ','
              << book->bid_depth(1000000).size() << ','
              << book->ask_depth(1000000).size() << ','
              << book->resting_order_count() << '\n';
}

void write_snapshot_header(std::ostream& output) {
    output << "order_id,symbol,side,type,price,quantity,timestamp,tif,participant\n";
}

void write_snapshot_order(std::ostream& output, const lob::Order& order) {
    output << order.id << ','
           << order.symbol << ','
           << to_string(order.side) << ','
           << to_string(order.type) << ','
           << order.price << ','
           << order.quantity << ','
           << order.timestamp << ','
           << to_string(order.time_in_force) << ','
           << order.participant_id << '\n';
}

int save_snapshot(const std::string& input_path, const std::string& output_path) {
    lob::MatchingEngine engine;
    if (!replay_file(input_path, engine, false, false)) {
        return 1;
    }

    const auto parent = std::filesystem::path(output_path).parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }

    std::ofstream output(output_path);
    if (!output) {
        std::cerr << "failed to open " << output_path << " for writing\n";
        return 1;
    }

    const auto orders = engine.resting_orders();
    write_snapshot_header(output);
    for (const auto& order : orders) {
        write_snapshot_order(output, order);
    }

    std::cout << "wrote " << output_path << '\n'
              << "resting_orders=" << orders.size() << '\n';
    return 0;
}

bool load_snapshot_file(const std::string& path, lob::MatchingEngine& engine) {
    std::ifstream input(path);
    if (!input) {
        std::cerr << "failed to open " << path << '\n';
        return false;
    }

    std::string line;
    std::uint64_t line_number = 0;
    if (!std::getline(input, line)) {
        std::cerr << "empty snapshot file\n";
        return false;
    }
    ++line_number;

    while (std::getline(input, line)) {
        ++line_number;
        if (line.empty()) {
            continue;
        }

        const auto fields = split_csv_line(line);
        if (fields.size() != 9) {
            std::cerr << "line " << line_number << ": expected 9 columns\n";
            return false;
        }

        const auto order_id = parse_number<std::uint64_t>(fields[0]);
        const auto side = parse_side(fields[2]);
        const auto type = parse_type(fields[3]);
        const auto price = parse_number<std::int64_t>(fields[4]);
        const auto quantity = parse_number<std::uint64_t>(fields[5]);
        const auto timestamp = parse_number<std::uint64_t>(fields[6]);
        const auto time_in_force = parse_time_in_force(fields[7]);
        if (!order_id || !side || !type || !price || !quantity || !timestamp || !time_in_force) {
            std::cerr << "line " << line_number << ": invalid snapshot fields\n";
            return false;
        }

        const lob::Order order{
            .id = *order_id,
            .symbol = fields[1],
            .side = *side,
            .type = *type,
            .price = *price,
            .quantity = *quantity,
            .timestamp = *timestamp,
            .time_in_force = *time_in_force,
            .participant_id = fields[8],
        };

        const auto result = engine.submit_checked(order);
        if (!result.accepted || result.status != lob::OrderStatus::New) {
            std::cerr << "line " << line_number << ": snapshot order rejected or crossed book\n";
            return false;
        }
    }

    return true;
}

int load_snapshot(const std::string& snapshot_path, const std::string& symbol) {
    lob::MatchingEngine engine;
    if (!load_snapshot_file(snapshot_path, engine)) {
        return 1;
    }

    print_snapshot_for_engine(engine, symbol);
    return 0;
}

int print_order_state(const std::string& path, std::uint64_t order_id) {
    lob::MatchingEngine engine;
    if (!replay_file(path, engine, false, false)) {
        return 1;
    }

    std::cout << "order_id,symbol,participant,status,side,type,price,original_quantity,filled_quantity,remaining_quantity,created_timestamp,updated_timestamp\n";
    const auto state = engine.order_state(order_id);
    if (!state) {
        return 0;
    }

    std::cout << state->order_id << ','
              << state->symbol << ','
              << state->participant_id << ','
              << lob::to_string(state->status) << ','
              << to_string(state->side) << ','
              << to_string(state->type) << ','
              << state->price << ','
              << state->original_quantity << ','
              << state->filled_quantity << ','
              << state->remaining_quantity << ','
              << state->created_timestamp << ','
              << state->updated_timestamp << '\n';
    return 0;
}

int print_snapshot(const std::string& path, const std::string& symbol) {
    lob::MatchingEngine engine;
    if (!replay_file(path, engine, false)) {
        return 1;
    }

    print_snapshot_for_engine(engine, symbol);
    return 0;
}

int print_book_summary(const std::string& path) {
    lob::MatchingEngine engine;
    if (!replay_file(path, engine, false)) {
        return 1;
    }

    std::cout << "symbol,best_bid,best_ask,spread,bid_levels,ask_levels,resting_orders\n";
    for (const auto& symbol : engine.symbols()) {
        const auto* book = engine.book(symbol);
        if (book == nullptr) {
            continue;
        }
        std::cout << symbol << ','
                  << optional_price(book->best_bid()) << ','
                  << optional_price(book->best_ask()) << ','
                  << optional_price(book->spread()) << ','
                  << book->bid_depth(1000000).size() << ','
                  << book->ask_depth(1000000).size() << ','
                  << book->resting_order_count() << '\n';
    }
    return 0;
}


void print_all_book_summaries(const lob::MatchingEngine& engine) {
    std::cout << "symbol,best_bid,best_ask,spread,bid_levels,ask_levels,resting_orders\n";
    for (const auto& symbol : engine.symbols()) {
        const auto* book = engine.book(symbol);
        if (book == nullptr) {
            continue;
        }
        std::cout << symbol << ','
                  << optional_price(book->best_bid()) << ','
                  << optional_price(book->best_ask()) << ','
                  << optional_price(book->spread()) << ','
                  << book->bid_depth(1000000).size() << ','
                  << book->ask_depth(1000000).size() << ','
                  << book->resting_order_count() << '\n';
    }
}

int kill_participant(const std::string& path, const std::string& participant_id, std::uint64_t timestamp) {
    lob::MatchingEngine engine;
    if (!replay_file(path, engine, false, false)) {
        return 1;
    }

    const auto canceled = engine.cancel_all_for_participant(participant_id, timestamp);
    std::cout << "participant,canceled_orders\n"
              << participant_id << ',' << canceled << '\n';
    print_all_book_summaries(engine);
    return 0;
}

void print_depth_side(const char* side, const std::vector<lob::DepthLevel>& levels) {
    for (const auto& level : levels) {
        std::cout << side << ','
                  << level.price << ','
                  << level.quantity << ','
                  << level.order_count << '\n';
    }
}

int print_depth(const std::string& path, const std::string& symbol, std::uint64_t levels) {
    if (levels == 0) {
        std::cerr << "levels must be positive\n";
        return 1;
    }

    lob::MatchingEngine engine;
    if (!replay_file(path, engine, false)) {
        return 1;
    }

    const auto* book = engine.book(symbol);
    std::cout << "side,price,quantity,orders\n";
    if (book == nullptr) {
        return 0;
    }

    print_depth_side("BID", book->bid_depth(levels));
    print_depth_side("ASK", book->ask_depth(levels));
    return 0;
}



void print_market_data_row(
    const lob::MatchingEngine& engine,
    std::uint64_t timestamp,
    const std::string& symbol,
    const std::string& event,
    std::uint64_t order_id
) {
    const auto* book = engine.book(symbol);
    std::cout << timestamp << ',' << event << ',' << order_id << ',' << symbol << ',';
    if (book == nullptr) {
        std::cout << ",,,,,0\n";
        return;
    }

    std::cout << optional_price(book->best_bid()) << ','
              << optional_price(book->best_ask()) << ','
              << optional_price(book->spread()) << ','
              << book->bid_depth(1000000).size() << ','
              << book->ask_depth(1000000).size() << ','
              << book->resting_order_count() << '\n';
}

int replay_market_data(const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        std::cerr << "failed to open " << path << '\n';
        return 1;
    }

    std::string line;
    std::uint64_t line_number = 0;
    if (!std::getline(input, line)) {
        std::cerr << "empty order file\n";
        return 1;
    }
    ++line_number;

    lob::MatchingEngine engine;
    std::cout << "timestamp,event,order_id,symbol,best_bid,best_ask,spread,bid_levels,ask_levels,resting_orders\n";
    while (std::getline(input, line)) {
        ++line_number;
        if (line.empty()) {
            continue;
        }

        const auto fields = split_csv_line(line);
        if (fields.size() < 8 || fields.size() > 11) {
            std::cerr << "line " << line_number << ": expected 8 to 11 columns\n";
            return 1;
        }
        const auto timestamp = parse_number<std::uint64_t>(fields[1]);
        const auto order_id = parse_number<std::uint64_t>(fields[2]);
        if (!timestamp || !order_id) {
            std::cerr << "line " << line_number << ": invalid timestamp or order id\n";
            return 1;
        }

        const auto event = fields[0];
        const auto symbol = fields[3];
        if (!apply_order_line(engine, line, line_number, false, false)) {
            return 1;
        }
        print_market_data_row(engine, *timestamp, symbol, event, *order_id);
    }

    return 0;
}




struct BenchmarkResult {
    std::uint64_t orders{};
    std::uint64_t trades{};
    double elapsed_seconds{};
    std::uint64_t orders_per_second{};
    std::uint64_t latency_p50_ns{};
    std::uint64_t latency_p95_ns{};
    std::uint64_t latency_p99_ns{};
    std::uint64_t latency_max_ns{};
};

std::uint64_t percentile_latency(std::vector<std::uint64_t>& samples, double percentile) {
    if (samples.empty()) {
        return 0;
    }

    const auto index = static_cast<std::size_t>((static_cast<double>(samples.size() - 1)) * percentile);
    std::nth_element(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(index), samples.end());
    return samples[index];
}

BenchmarkResult execute_benchmark(std::uint64_t order_count) {
    lob::MatchingEngine engine;
    std::uint64_t trade_count = 0;
    std::uint64_t resting_order_seed = 1;
    const std::vector<std::string> symbols = {
        "AAPL", "MSFT", "GOOGL", "AMZN", "NVDA",
        "TSLA", "META", "JPM", "XOM", "SPY",
    };
    std::vector<std::uint64_t> latencies_ns;
    latencies_ns.reserve(static_cast<std::size_t>(order_count));

    // Seed both sides with liquidity across multiple symbols so the benchmark exercises per-symbol routing.
    for (std::uint64_t i = 0; i < 1000; ++i) {
        const auto& symbol = symbols[i % symbols.size()];
        const auto symbol_offset = static_cast<std::int64_t>((i % symbols.size()) * 1000);
        const auto buy_price = static_cast<std::int64_t>(9990 + symbol_offset - static_cast<std::int64_t>(i % 20));
        const auto sell_price = static_cast<std::int64_t>(10010 + symbol_offset + static_cast<std::int64_t>(i % 20));
        engine.submit(lob::Order{
            .id = resting_order_seed++,
            .symbol = symbol,
            .side = lob::Side::Buy,
            .type = lob::OrderType::Limit,
            .price = buy_price,
            .quantity = 100,
            .timestamp = i,
        });
        engine.submit(lob::Order{
            .id = resting_order_seed++,
            .symbol = symbol,
            .side = lob::Side::Sell,
            .type = lob::OrderType::Limit,
            .price = sell_price,
            .quantity = 100,
            .timestamp = i,
        });
    }

    const auto started = std::chrono::steady_clock::now();

    for (std::uint64_t i = 0; i < order_count; ++i) {
        const bool buy = (i % 2) == 0;
        const bool market = (i % 10) == 0;
        const auto symbol_index = (i / 2) % symbols.size();
        const auto& symbol = symbols[symbol_index];
        const auto symbol_offset = static_cast<std::int64_t>(symbol_index * 1000);
        const auto price_offset = static_cast<std::int64_t>((i * 17) % 50);
        const std::int64_t price = buy ? 10020 + symbol_offset - price_offset : 9980 + symbol_offset + price_offset;
        const std::uint64_t quantity = 1 + ((i * 13) % 250);

        const auto order_started = std::chrono::steady_clock::now();
        auto trades = engine.submit(lob::Order{
            .id = resting_order_seed++,
            .symbol = symbol,
            .side = buy ? lob::Side::Buy : lob::Side::Sell,
            .type = market ? lob::OrderType::Market : lob::OrderType::Limit,
            .price = market ? 0 : price,
            .quantity = quantity,
            .timestamp = i + 1000,
        });
        const auto order_finished = std::chrono::steady_clock::now();
        latencies_ns.push_back(static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(order_finished - order_started).count()
        ));
        trade_count += trades.size();
    }

    const auto finished = std::chrono::steady_clock::now();
    const std::chrono::duration<double> elapsed = finished - started;
    const double orders_per_second = static_cast<double>(order_count) / elapsed.count();

    auto p50_samples = latencies_ns;
    auto p95_samples = latencies_ns;
    auto p99_samples = latencies_ns;
    const auto max_latency = latencies_ns.empty() ? 0 : *std::max_element(latencies_ns.begin(), latencies_ns.end());

    return BenchmarkResult{
        .orders = order_count,
        .trades = trade_count,
        .elapsed_seconds = elapsed.count(),
        .orders_per_second = static_cast<std::uint64_t>(orders_per_second),
        .latency_p50_ns = percentile_latency(p50_samples, 0.50),
        .latency_p95_ns = percentile_latency(p95_samples, 0.95),
        .latency_p99_ns = percentile_latency(p99_samples, 0.99),
        .latency_max_ns = max_latency,
    };
}

int run_benchmark(std::uint64_t order_count) {
    if (order_count == 0) {
        std::cerr << "order-count must be positive\n";
        return 1;
    }

    const auto result = execute_benchmark(order_count);
    std::cout << "orders=" << result.orders << '\n'
              << "trades=" << result.trades << '\n'
              << "elapsed_seconds=" << result.elapsed_seconds << '\n'
              << "orders_per_second=" << result.orders_per_second << '\n'
              << "latency_p50_ns=" << result.latency_p50_ns << '\n'
              << "latency_p95_ns=" << result.latency_p95_ns << '\n'
              << "latency_p99_ns=" << result.latency_p99_ns << '\n'
              << "latency_max_ns=" << result.latency_max_ns << '\n';

    return 0;
}

int run_benchmark_report(std::uint64_t order_count, std::uint64_t runs, const std::string& output_path) {
    if (order_count == 0 || runs == 0) {
        std::cerr << "order-count and runs must be positive\n";
        return 1;
    }

    const auto parent = std::filesystem::path(output_path).parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }

    std::ofstream output(output_path);
    if (!output) {
        std::cerr << "failed to open " << output_path << " for writing\n";
        return 1;
    }

    output << "run,orders,trades,elapsed_seconds,orders_per_second,latency_p50_ns,latency_p95_ns,latency_p99_ns,latency_max_ns\n";
    std::uint64_t best = 0;
    std::uint64_t worst = 0;
    std::uint64_t total = 0;
    std::uint64_t best_p99 = 0;
    std::uint64_t worst_p99 = 0;
    std::uint64_t total_p99 = 0;

    for (std::uint64_t run = 1; run <= runs; ++run) {
        const auto result = execute_benchmark(order_count);
        output << run << ','
               << result.orders << ','
               << result.trades << ','
               << result.elapsed_seconds << ','
               << result.orders_per_second << ','
               << result.latency_p50_ns << ','
               << result.latency_p95_ns << ','
               << result.latency_p99_ns << ','
               << result.latency_max_ns << '\n';

        best = std::max(best, result.orders_per_second);
        worst = (worst == 0) ? result.orders_per_second : std::min(worst, result.orders_per_second);
        total += result.orders_per_second;

        best_p99 = best_p99 == 0 ? result.latency_p99_ns : std::min(best_p99, result.latency_p99_ns);
        worst_p99 = std::max(worst_p99, result.latency_p99_ns);
        total_p99 += result.latency_p99_ns;
    }

    std::cout << "wrote " << output_path << '\n'
              << "runs=" << runs << '\n'
              << "orders_per_run=" << order_count << '\n'
              << "best_orders_per_second=" << best << '\n'
              << "avg_orders_per_second=" << (total / runs) << '\n'
              << "worst_orders_per_second=" << worst << '\n'
              << "best_latency_p99_ns=" << best_p99 << '\n'
              << "avg_latency_p99_ns=" << (total_p99 / runs) << '\n'
              << "worst_latency_p99_ns=" << worst_p99 << '\n';

    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "replay") {
        return replay_orders(argv[2]);
    }

    if (argc == 3 && std::string_view(argv[1]) == "replay-events") {
        return replay_events(argv[2]);
    }

    if (argc == 3 && std::string_view(argv[1]) == "risk-demo") {
        return replay_risk_demo(argv[2]);
    }

    if (argc == 3 && std::string_view(argv[1]) == "market-data") {
        return replay_market_data(argv[2]);
    }

    if (argc == 4 && std::string_view(argv[1]) == "event-journal") {
        return write_audit_log(argv[2], argv[3]);
    }

    if (argc == 4 && std::string_view(argv[1]) == "audit-log") {
        return write_audit_log(argv[2], argv[3]);
    }

    if (argc == 4 && std::string_view(argv[1]) == "save-snapshot") {
        return save_snapshot(argv[2], argv[3]);
    }

    if (argc == 4 && std::string_view(argv[1]) == "load-snapshot") {
        return load_snapshot(argv[2], argv[3]);
    }

    if (argc == 4 && std::string_view(argv[1]) == "order-state") {
        const auto order_id = parse_number<std::uint64_t>(argv[3]);
        if (!order_id) {
            std::cerr << "invalid order-id\n";
            return 1;
        }
        return print_order_state(argv[2], *order_id);
    }

    if (argc == 4 && std::string_view(argv[1]) == "snapshot") {
        return print_snapshot(argv[2], argv[3]);
    }

    if (argc == 3 && std::string_view(argv[1]) == "book-summary") {
        return print_book_summary(argv[2]);
    }

    if (argc == 5 && std::string_view(argv[1]) == "kill-participant") {
        const auto timestamp = parse_number<std::uint64_t>(argv[4]);
        if (!timestamp) {
            std::cerr << "invalid timestamp\n";
            return 1;
        }
        return kill_participant(argv[2], argv[3], *timestamp);
    }

    if (argc == 5 && std::string_view(argv[1]) == "depth") {
        const auto levels = parse_number<std::uint64_t>(argv[4]);
        if (!levels) {
            std::cerr << "invalid levels\n";
            return 1;
        }
        return print_depth(argv[2], argv[3], *levels);
    }

    if (argc == 3 && std::string_view(argv[1]) == "bench") {
        const auto order_count = parse_number<std::uint64_t>(argv[2]);
        if (!order_count) {
            std::cerr << "invalid order-count\n";
            return 1;
        }
        return run_benchmark(*order_count);
    }

    if (argc == 5 && std::string_view(argv[1]) == "bench-report") {
        const auto order_count = parse_number<std::uint64_t>(argv[2]);
        const auto runs = parse_number<std::uint64_t>(argv[3]);
        if (!order_count || !runs) {
            std::cerr << "invalid order-count or runs\n";
            return 1;
        }
        return run_benchmark_report(*order_count, *runs, argv[4]);
    }

    print_usage(argv[0]);
    return 1;
}
