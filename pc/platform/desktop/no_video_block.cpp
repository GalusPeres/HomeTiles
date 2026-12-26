// A PC has no Raspberry Pi video block: pictures are decoded by libjpeg-turbo
// (platform/src/jpeg.cpp) only.
#include "ht_jpeg_hardware.h"

bool ht_jpeg_hardware_wanted(int, int) { return false; }
bool ht_jpeg_hardware_decode(const HtJpegJob&, uint32_t) { return false; }
bool ht_jpeg_hardware_proven() { return false; }
