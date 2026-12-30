#pragma once

#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

inline std::string readFile(const std::string &name)
{
    std::ifstream file(name, std::ios::binary);
    if (!file)
        throw std::invalid_argument("cannot open " + name);
    std::stringstream content;
    content << file.rdbuf();
    return content.str();
}
