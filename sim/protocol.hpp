#pragma once

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <variant>
#include <vector>

enum class PacketKind { input_x, gate, up, z, down_partial };

using TileValues = std::variant<std::vector<std::int8_t>,
                                std::vector<std::int16_t>,
                                std::vector<std::int32_t>>;

struct TilePacket {
    unsigned id{};
    PacketKind kind{};
    std::size_t first_feature{};
    std::size_t first_row{};   // First output row for a Down partial.
    TileValues values;

    std::size_t payload_bytes() const {
        return std::visit([](const auto& elements) {
            return elements.size() * sizeof(elements[0]);
        }, values);
    }
};

inline std::ostream& operator<<(std::ostream& out, const TilePacket& p) {
    return out << "id=" << p.id << " first_feature=" << p.first_feature
               << " bytes=" << p.payload_bytes();
}
