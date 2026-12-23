#pragma once
#include "ui.hpp"

struct Tools {
    // 0: byte inspector, 1: checksum, 2: text conversion
    void init(int tool, const Bytes& selected, const std::string& code = "UTF-8");
    bool draw(UI& u, R r);  // true requests closing the dialog after fillBytes

private:
    int mode = 0, encoding = 0, algorithm = 2;
    std::string raw, plain, first, last, error;
    Bytes parsed;
    std::vector<Bytes> sums;
    void parse();
    bool inspect(UI&, R);
    bool calculate(UI&, R);
    bool convert(UI&, R);
};
