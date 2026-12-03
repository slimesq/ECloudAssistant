#ifndef H264PARSER_H
#define H264PARSER_H
#include <cstdint>
#include <utility>

class H264Parser
{
public:
    using Nal = std::pair<uint8_t const*, uint8_t const*>;  // NAL 数据的左闭右开区间
    H264Parser();
    static Nal findNal(uint8_t const* _data, uint32_t _size);
};

#endif  // H264PARSER_H
