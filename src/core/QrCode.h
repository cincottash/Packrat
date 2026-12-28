// A QR code made from a short text (Add to Phone). Byte mode, medium error correction, versions 1 to 20: up to 666 bytes.
#pragma once

#include <QByteArray>
#include <vector>

namespace core::qr {

struct Code {
    int size = 0;                       // modules along one side; 0: the text was too long
    std::vector<bool> dark;             // row by row
    bool at(int x, int y) const { return dark[size_t(y) * size_t(size) + size_t(x)]; }
    bool isValid() const { return size > 0; }
};

Code encode(const QByteArray& text);

}  // namespace core::qr
