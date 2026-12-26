// Replaces src/network/transport/usb_ethernet_backend.cpp: an adapter on a USB
// port belongs to the operating system like any other network card.
#include "src/network/transport/usb_ethernet_backend.h"
UsbEthernetBackend usbEthernetBackend;
bool UsbEthernetBackend::begin() { return false; }
bool UsbEthernetBackend::isStarted() const { return false; }
UsbEthernetSnapshot UsbEthernetBackend::snapshot() const { return {}; }
