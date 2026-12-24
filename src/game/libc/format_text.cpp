// The text formatting of the game's debug texts and driver messages: the conversions they use are d, u, x, X, c and s,
// with flags, width and precision.
#include "libc/format_text.h"

#include <cctype>
#include <cstdio>

#include "guest.h"

namespace vs2::game::libc {
namespace {

std::string guest_text(uint32_t address) {
    std::string text;
    while (const char c = static_cast<char>(load<uint8_t>(address++))) text += c;
    return text;
}

}  // namespace

std::string format_text(const PrintfWords& message) {
    const std::string format = guest_text(message.format);
    std::string out;
    size_t value = 0;
    for (size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') {
            out += format[i];
            continue;
        }
        std::string conversion = "%";
        while (++i < format.size() && !std::isalpha(static_cast<unsigned char>(format[i])) && format[i] != '%')
            conversion += format[i];
        if (i == format.size()) break;
        if (format[i] == '%') {
            out += '%';
            continue;
        }
        if (value == std::size(message.values)) break;
        const uint32_t word = message.values[value++];
        conversion += format[i];
        char piece[256];
        if (format[i] == 's')
            std::snprintf(piece, sizeof piece, conversion.c_str(), guest_text(word).c_str());
        else
            std::snprintf(piece, sizeof piece, conversion.c_str(), word);
        out += piece;
    }
    return out;
}

void store_text(uint32_t address, const std::string& text) {
    for (const char c : text) store<uint8_t>(address++, static_cast<uint8_t>(c));
    store<uint8_t>(address, 0);
}

}  // namespace vs2::game::libc
