// The renderer (third_party/ReGPU, texture upload) can paint other button signs over a game's own ones through these four functions.
// PES 2009 keeps the signs of its disc, so there is no picture to paint here.
#include <cstdint>

bool Mk9ButtonIconsPS()
{
    return false;
}

uint64_t Mk9ButtonIconsKey()
{
    return 0;
}

int Mk9ButtonAtlas(const uint8_t*, uint32_t, uint32_t, uint32_t)
{
    return -1;
}

void Mk9PaintButtons(int, uint8_t*, uint32_t) {}
