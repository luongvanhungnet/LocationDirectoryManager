#pragma once
#include <cstdint>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <vector>
namespace ldm {
using Json = nlohmann::json;
constexpr std::size_t max_frame = 4 * 1024 * 1024;
inline std::string frame(const Json &value) {
    auto s = value.dump();
    if (s.empty() || s.size() > max_frame)
        throw std::runtime_error("Invalid frame size");
    uint32_t n = static_cast<uint32_t>(s.size());
    std::string out;
    for (int shift : {24, 16, 8, 0})
        out.push_back(static_cast<char>(n >> shift));
    return out + s;
}
class Decoder {
    std::string buffer;

  public:
    std::vector<Json> feed(const char *data, std::size_t size) {
        buffer.append(data, size);
        std::vector<Json> messages;
        while (buffer.size() >= 4) {
            uint32_t n = 0;
            for (int i = 0; i < 4; ++i)
                n = (n << 8) | static_cast<unsigned char>(buffer[i]);
            if (n == 0 || n > max_frame)
                throw std::runtime_error("Invalid frame size");
            if (buffer.size() < n + 4)
                break;
            messages.push_back(Json::parse(buffer.substr(4, n)));
            buffer.erase(0, n + 4);
        }
        return messages;
    }
};
} // namespace ldm
