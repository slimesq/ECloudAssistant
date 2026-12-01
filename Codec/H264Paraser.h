#ifndef H264PARASER_H
#define H264PARASER_H
#include <cstdint>
#include <utility>

class H264Paraser
{
public:
    using Nal = std::pair<uint8_t const*, uint8_t const*>;  // NAL 数据的左闭右开区间
    H264Paraser();
    static Nal findNal(uint8_t const* _data, uint32_t _size);
};

#endif  // H264PARASER_H
