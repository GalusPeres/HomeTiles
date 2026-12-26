#include "src/core/firmware/usb_restart.h"

#include <sdkconfig.h>

// The ESP32-S3 has no such switch for the port's own restart line.
#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S31)
#include <esp_private/periph_ctrl.h>
#include <hal/usb_serial_jtag_ll.h>
#include <soc/soc.h>
#include <soc/usb_serial_jtag_reg.h>

namespace {

void set(bool forbidden) {
  // Without its clock the port's registers do not answer.
  bool on = false;
  PERIPH_RCC_ATOMIC() { on = usb_serial_jtag_ll_module_is_enabled(); }
  if (!on) return;
  if (forbidden) REG_SET_BIT(USB_SERIAL_JTAG_CHIP_RST_REG, USB_SERIAL_JTAG_USB_UART_CHIP_RST_DIS);
  else REG_CLR_BIT(USB_SERIAL_JTAG_CHIP_RST_REG, USB_SERIAL_JTAG_USB_UART_CHIP_RST_DIS);
}

}  // namespace

namespace usb_restart {
void forbid() { set(true); }
void allow() { set(false); }
}  // namespace usb_restart

#else

namespace usb_restart {
void forbid() {}
void allow() {}
}  // namespace usb_restart

#endif
