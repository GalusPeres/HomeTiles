#pragma once

#include <sdkconfig.h>
#include <stdint.h>

// The DMA that sends an RGB panel its picture, as far as the sliding pages
// need it (rgb_page_slide.h): which channel it is, where in its list it is and
// whether it ever ran dry. ESP-IDF 6.1 tells none of it. The ESP32-S3 has it
// on the GDMA, the ESP32-S31 on the AXI GDMA; both take the same descriptors,
// the S31's lie on eight bytes (rgb_slide_lists.h).
#if defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32S31)

#include <hal/gdma_channel.h>
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#include <soc/gdma_struct.h>
#else
#include <soc/axi_dma_struct.h>
#endif

namespace rgb_panel_dma {

#if defined(CONFIG_IDF_TARGET_ESP32S3)

constexpr int kChannels = 5;
inline bool sends_to_panel(int channel) { return GDMA.channel[channel].out.peri_sel.sel == SOC_GDMA_TRIG_PERIPH_LCD0; }
inline bool writes_back(int channel) { return GDMA.channel[channel].out.conf0.out_auto_wrback; }
// The descriptor it works on.
inline uint32_t descriptor(int channel) { return GDMA.channel[channel].out.dscr; }
inline void forget_dry(int channel) { GDMA.channel[channel].out.int_clr.outfifo_udf_l3 = 1; }
inline bool ran_dry(int channel) { return GDMA.channel[channel].out.int_raw.outfifo_udf_l3; }
// Bytes in its three FIFOs, on the way to the panel (rgb_place.h).
inline uint32_t waiting(int channel) {
  const auto& fifo = GDMA.channel[channel].out.outfifo_status;
  return fifo.outfifo_cnt_l1 + fifo.outfifo_cnt_l2 + fifo.outfifo_cnt_l3;
}
// Everything the chip says about them, for the log.
inline uint32_t fifo_state(int channel) { return GDMA.channel[channel].out.outfifo_status.val; }

#else

static_assert(SOC_GDMA_TRIG_PERIPH_LCD0_BUS == SOC_GDMA_BUS_AXI, "the panel hangs on the AXI GDMA");
constexpr int kChannels = 3;
inline bool sends_to_panel(int channel) {
  return AXI_DMA.out[channel].conf.out_peri_sel.peri_out_sel_chn == SOC_GDMA_TRIG_PERIPH_LCD0;
}
inline bool writes_back(int channel) { return AXI_DMA.out[channel].conf.out_conf0.out_auto_wrback_chn; }
inline uint32_t descriptor(int channel) { return AXI_DMA.out[channel].conf.out_dscr.outlink_dscr_chn; }
inline void forget_dry(int channel) {
  axi_dma_out_int_clr_chn_reg_t clear{};
  clear.outfifo_l3_udf_chn_int_clr = 1;
  AXI_DMA.out[channel].intr.clr.val = clear.val;
}
inline bool ran_dry(int channel) { return AXI_DMA.out[channel].intr.raw.outfifo_l3_udf_chn_int_raw; }

#endif

}  // namespace rgb_panel_dma

#endif  // S3 or S31
