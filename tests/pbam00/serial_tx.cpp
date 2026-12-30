#include "PbamSerialTx.h"
#include <cassert>
#include <string>
#include <thread>

int main() {
    PbamSerialTx tx = {};
    char buf[PbamSerialTx::size];
    tx.head = tx.tail = UINT32_MAX - 1;
    tx.write("a\n", false);
    assert(tx.pop(buf, 2) == 2 && std::string(buf, 2) == "a\r");
    assert(tx.pop(buf, 2) == 1 && buf[0] == '\n');
    tx.write("\0", true);
    assert(tx.pop(buf, 1) == 1 && !buf[0]);
    tx.busy = 1;
    tx.write("interrupted", false);
    tx.busy = 0;
    tx.write(std::string(tx.size - 2, 'x').c_str(), false);
    tx.write("y\n", false);
    assert(tx.dropped == 2 && tx.pop(buf, tx.size) == tx.size - 2);
    tx.dropped = 0;
    std::thread threads[4];
    for (int i = 0; i < 4; ++i) {
        threads[i] = std::thread([&, i] {
            const auto line = std::string(8, 'A' + i) + "\n";
            for (int j = 0; j < 4000; ++j) tx.write(line.c_str(), false);
        });
    }
    for (auto &t : threads) t.join();
    unsigned n = tx.pop(buf, tx.size);
    assert(n && n % 10 == 0 && n / 10 + tx.dropped == 16000);
    for (unsigned i = 0; i < n; i += 10)
        assert(std::string(buf + i, 10) == std::string(8, buf[i]) + "\r\n");
}
