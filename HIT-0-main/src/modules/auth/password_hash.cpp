#include "modules/auth/password_hash.h"

#include <array>
#include <cctype>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <vector>

using namespace std;

namespace hospital::modules::auth {
namespace {

uint32_t LeftRotate(uint32_t value, uint32_t count) {
    return (value << count) | (value >> (32 - count));
}

uint32_t ReadLittleEndianWord(const vector<uint8_t>& bytes, size_t offset) {
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

void WriteLittleEndianWord(uint32_t value, ostringstream& out) {
    for (int i = 0; i < 4; ++i) {
        out << hex << setw(2) << setfill('0') << ((value >> (8 * i)) & 0xff);
    }
}

}  // 匿名命名空间

string Md5Hex(const string& input) {
    // 本地实现 MD5
    // 避免新增第三方依赖
    static constexpr array<uint32_t, 64> kShift = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
    static constexpr array<uint32_t, 64> kTable = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee,
        0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
        0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa,
        0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
        0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
        0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05,
        0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039,
        0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
        0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};

    vector<uint8_t> message(input.begin(), input.end());
    const uint64_t bit_length = static_cast<uint64_t>(message.size()) * 8;

    message.push_back(0x80);
    while (message.size() % 64 != 56) {
        message.push_back(0);
    }
    for (int i = 0; i < 8; ++i) {
        message.push_back(static_cast<uint8_t>((bit_length >> (8 * i)) & 0xff));
    }

    uint32_t a0 = 0x67452301;
    uint32_t b0 = 0xefcdab89;
    uint32_t c0 = 0x98badcfe;
    uint32_t d0 = 0x10325476;

    for (size_t chunk = 0; chunk < message.size(); chunk += 64) {
        array<uint32_t, 16> words{};
        for (size_t i = 0; i < words.size(); ++i) {
            words[i] = ReadLittleEndianWord(message, chunk + i * 4);
        }

        uint32_t a = a0;
        uint32_t b = b0;
        uint32_t c = c0;
        uint32_t d = d0;

        for (uint32_t i = 0; i < 64; ++i) {
            uint32_t f = 0;
            uint32_t g = 0;
            if (i < 16) {
                f = (b & c) | ((~b) & d);
                g = i;
            } else if (i < 32) {
                f = (d & b) | ((~d) & c);
                g = (5 * i + 1) % 16;
            } else if (i < 48) {
                f = b ^ c ^ d;
                g = (3 * i + 5) % 16;
            } else {
                f = c ^ (b | (~d));
                g = (7 * i) % 16;
            }

            const uint32_t rotated = b + LeftRotate(a + f + kTable[i] + words[g], kShift[i]);
            a = d;
            d = c;
            c = b;
            b = rotated;
        }

        a0 += a;
        b0 += b;
        c0 += c;
        d0 += d;
    }

    ostringstream out;
    out << nouppercase;
    WriteLittleEndianWord(a0, out);
    WriteLittleEndianWord(b0, out);
    WriteLittleEndianWord(c0, out);
    WriteLittleEndianWord(d0, out);
    return out.str();
}

bool IsMd5Hex(const string& text) {
    if (text.size() != 32) {
        return false;
    }
    for (const char ch : text) {
        if (!isxdigit(static_cast<unsigned char>(ch))) {
            return false;
        }
    }
    return true;
}

}  // namespace hospital::modules::auth
