#include "H264Paraser.h"

namespace
{
uint8_t const* findStartCode(uint8_t const* _begin, uint8_t const* _end)
{
    for (auto const* pos{_begin}; _end - pos >= 3; ++pos)
    {
        if (pos[0] == 0 && pos[1] == 0 && pos[2] == 1)
        {
            return pos > _begin && pos[-1] == 0 ? pos - 1 : pos;
        }
    }
    return _end;
}
}  // namespace

H264Paraser::H264Paraser()
{
}

H264Paraser::Nal H264Paraser::findNal(uint8_t const* _data, uint32_t _size)
{
    if (!_data || _size < 4)
    {
        return {};
    }

    auto const* end{_data + _size};
    for (auto const* start{findStartCode(_data, end)}; start != end;)
    {
        auto const* header{start + (start[2] == 1 ? 3 : 4)};
        auto const* next{findStartCode(header, end)};
        if (header != next)
        {
            return {header, next};
        }
        start = next;
    }
    return {};
}
